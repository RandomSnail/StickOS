#include "wasm_cartridge.h"

#include "psram_arenas.h"
#include "stickos_abi.h"
#include "kernel/ar_audio.h"
#include "kernel/ar_bench.h"
#include "kernel/ar_chameleon.h"
#include "kernel/ar_exp_drivers.h"
#include "kernel/ar_ir.h"
#include "kernel/ar_net.h"
#include "kernel/ar_sticklink.h"
#include "kernel/ar_usb.h"
#include "vfs/ar_vfs.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <pthread.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_pthread.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

namespace stickos {

static const char* TAG = "stickos_runtime";

constexpr uint32_t WASM_STACK_BYTES = 16 * 1024;
constexpr uint32_t WASM_HEAP_BYTES  = 128 * 1024;

enum class rt_cmd_type_t : uint8_t {
    NONE = 0,
    LAUNCH_MEM,
    LAUNCH_VFS,
    HOTSWAP,
    PAUSE,
    UNLOAD_ID,
    BENCHMARK
};

struct rt_cmd_t {
    rt_cmd_type_t  type;
    char           app_id[32];
    char           name[32];
    char           wasm_path[96];
    const uint8_t* wasm_bytes;
    size_t         wasm_len;
    int            bench_swaps;
    bool           result;
};

static wasm_slot_ctx_t       s_slots[WASM_SLOT_COUNT]{};
static int                   s_fg_slot = 0;
static std::atomic<bool>     s_running{false};
static std::atomic<bool>     s_kill_requested{false};
static std::atomic<bool>     s_kill_event_flag{false};
static std::atomic<uint32_t> s_last_swap_us{0};
static std::atomic<uint32_t> s_last_load_ms{0};

static SemaphoreHandle_t     s_cmd_mutex = nullptr;
static SemaphoreHandle_t     s_cmd_req   = nullptr;
static SemaphoreHandle_t     s_cmd_done  = nullptr;
static rt_cmd_t              s_cmd{};
static pthread_t             s_core1_thread{};

static void close_slot_files(wasm_slot_ctx_t& s) {
    for (int i = 0; i < WASM_MAX_OPEN_FILES; ++i) {
        if (s.open_fds[i]) {
            std::fclose(s.open_fds[i]);
            s.open_fds[i] = nullptr;
        }
    }
}

static void release_app_hardware_locks() {
    if (ar_ir_get_status().rx_active) ar_ir_rx_release();
    if (ar_audio_is_mic_active())     ar_audio_mic_stop();
    if (ar_chameleon_is_active())     ar_chameleon_stop();
    if (ar_sticklink_is_active())     ar_sticklink_stop();
    if (ar_net_is_active())           ar_net_stop();
    ar_bench_release_all();
    ar_exp_release_all();
    if (ar_usb_get_mode() == usb_mode_t::HID) {
        ar_usb_set_mode(usb_mode_t::STUDIO);
    }
}

static void unload_slot(int idx) {
    auto& s = s_slots[idx];
    if (!s.occupied) return;

    ESP_LOGI(TAG, "Unloading Slot %c (%s)", idx == 0 ? 'A' : 'B', s.name);
    close_slot_files(s);
    if (idx == s_fg_slot) {
        release_app_hardware_locks();
    }

    if (s.exec_env) {
        wasm_runtime_destroy_exec_env(s.exec_env);
        s.exec_env = nullptr;
    }
    if (s.inst) {
        wasm_runtime_deinstantiate(s.inst);
        s.inst = nullptr;
    }
    if (s.module) {
        wasm_runtime_unload(s.module);
        s.module = nullptr;
    }
    if (s.wasm_copy) {
        heap_caps_free(s.wasm_copy);
        s.wasm_copy = nullptr;
    }
    s.occupied        = false;
    s.app_str_id[0]   = '\0';
    s.name[0]         = '\0';
    s.wasm_size       = 0;
    s.fn_init         = nullptr;
    s.fn_tick         = nullptr;
    s.fb_wasm_addr    = 0;
    s.fb_native       = nullptr;
    s.yield_stop_flag = false;
}

static bool load_slot_from_psram_buf(int idx, const char* app_id, const char* name,
                                     uint8_t* psram_buf, size_t wasm_len) {
    unload_slot(idx);

    int64_t t0 = esp_timer_get_time();
    size_t dram_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    auto& s = s_slots[idx];
    s.wasm_copy = psram_buf;
    s.wasm_size = static_cast<uint32_t>(wasm_len);
    std::snprintf(s.app_str_id, sizeof(s.app_str_id), "%s", app_id);
    std::snprintf(s.name,       sizeof(s.name),       "%s", name);

    char err_buf[128]{};
    s.module = wasm_runtime_load(s.wasm_copy, s.wasm_size, err_buf, sizeof(err_buf));
    if (!s.module) {
        ESP_LOGE(TAG, "wasm_runtime_load(%s) failed: %s", name, err_buf);
        unload_slot(idx);
        return false;
    }

    s.inst = wasm_runtime_instantiate(s.module, WASM_STACK_BYTES, WASM_HEAP_BYTES,
                                      err_buf, sizeof(err_buf));
    if (!s.inst) {
        ESP_LOGE(TAG, "wasm_runtime_instantiate(%s) failed: %s", name, err_buf);
        unload_slot(idx);
        return false;
    }

    s.exec_env = wasm_runtime_create_exec_env(s.inst, WASM_STACK_BYTES);
    if (!s.exec_env) {
        ESP_LOGE(TAG, "wasm_runtime_create_exec_env(%s) failed", name);
        unload_slot(idx);
        return false;
    }

    wasm_runtime_set_user_data(s.exec_env, &s);

    s.fn_init = wasm_runtime_lookup_function(s.inst, "app_init");
    s.fn_tick = wasm_runtime_lookup_function(s.inst, "app_tick");
    if (!s.fn_tick) {
        ESP_LOGE(TAG, "Cartridge %s missing required export app_tick()", name);
        unload_slot(idx);
        return false;
    }

    s.occupied        = true;
    s.frames          = 0;
    s.yield_stop_flag = false;

    if (s.fn_init) {
        if (!wasm_runtime_call_wasm(s.exec_env, s.fn_init, 0, nullptr)) {
            const char* ex = wasm_runtime_get_exception(s.inst);
            ESP_LOGE(TAG, "app_init() trapped in %s: %s", name, ex ? ex : "unknown");
            unload_slot(idx);
            return false;
        }
    }

    uint32_t elapsed_ms = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000);
    s.load_ms = elapsed_ms;
    s_last_load_ms.store(elapsed_ms, std::memory_order_relaxed);

    size_t dram_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t psram_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    ESP_LOGI(TAG, "Loaded '%s' (%s) into Slot %c in %u ms | DRAM: %u -> %u B (delta=%d B) | PSRAM: %u KB",
             name, app_id, idx == 0 ? 'A' : 'B',
             static_cast<unsigned>(elapsed_ms),
             static_cast<unsigned>(dram_before),
             static_cast<unsigned>(dram_after),
             static_cast<int>(dram_after) - static_cast<int>(dram_before),
             static_cast<unsigned>(psram_free / 1024));

    return true;
}

static bool do_hotswap_on_core1() {
    int bg = 1 - s_fg_slot;
    if (!s_slots[bg].occupied) {
        return false;
    }

    int64_t t0 = esp_timer_get_time();
    size_t dram_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    s_fg_slot = bg;
    stickos_abi_clear_latched_input();
    s_running.store(true, std::memory_order_release);

    if (s_slots[s_fg_slot].fn_tick) {
        wasm_runtime_call_wasm(s_slots[s_fg_slot].exec_env, s_slots[s_fg_slot].fn_tick, 0, nullptr);
    }

    uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0);
    size_t dram_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_last_swap_us.store(us, std::memory_order_relaxed);

    ESP_LOGI(TAG, "[HOT-SWAP] Slot %c -> Slot %c ('%s') in %.2f ms | DRAM free: %u B (delta=%d B)",
             (1 - s_fg_slot) == 0 ? 'A' : 'B',
             s_fg_slot == 0 ? 'A' : 'B',
             s_slots[s_fg_slot].name,
             us / 1000.0f,
             static_cast<unsigned>(dram_after),
             static_cast<int>(dram_after) - static_cast<int>(dram_before));
    return true;
}

static bool do_launch_common(const char* app_id, const char* name,
                             const char* vfs_path,
                             const uint8_t* mem_bytes, size_t mem_len) {
    s_kill_requested.store(false, std::memory_order_relaxed);
    stickos_abi_clear_latched_input();

    if (s_slots[s_fg_slot].occupied && std::strcmp(s_slots[s_fg_slot].app_str_id, app_id) == 0) {
        int64_t t0 = esp_timer_get_time();
        s_running.store(true, std::memory_order_release);
        uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0);
        s_last_swap_us.store(us, std::memory_order_relaxed);
        ESP_LOGI(TAG, "[HOT-SWAP] Resumed '%s' from Slot %c in %u us",
                 name, s_fg_slot == 0 ? 'A' : 'B', static_cast<unsigned>(us));
        return true;
    }

    int bg = 1 - s_fg_slot;
    if (s_slots[bg].occupied && std::strcmp(s_slots[bg].app_str_id, app_id) == 0) {
        return do_hotswap_on_core1();
    }

    uint8_t* psram_buf = nullptr;
    size_t   wasm_len  = 0;

    if (vfs_path && vfs_path[0]) {
        if (!ar_vfs_load_file_psram(vfs_path, &psram_buf, &wasm_len)) {
            return false;
        }
    } else if (mem_bytes && mem_len > 0) {
        psram_buf = static_cast<uint8_t*>(
            heap_caps_malloc(mem_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        );
        if (!psram_buf) return false;
        std::memcpy(psram_buf, mem_bytes, mem_len);
        wasm_len = mem_len;
    } else {
        return false;
    }

    int target = s_slots[s_fg_slot].occupied ? bg : s_fg_slot;
    bool ok = load_slot_from_psram_buf(target, app_id, name, psram_buf, wasm_len);
    if (ok) {
        s_fg_slot = target;
        s_running.store(true, std::memory_order_release);
    }
    return ok;
}

static void process_pending_cmd_on_core1() {
    if (xSemaphoreTake(s_cmd_req, 0) != pdTRUE) return;

    switch (s_cmd.type) {
        case rt_cmd_type_t::LAUNCH_MEM:
            s_cmd.result = do_launch_common(s_cmd.app_id, s_cmd.name, nullptr,
                                            s_cmd.wasm_bytes, s_cmd.wasm_len);
            break;
        case rt_cmd_type_t::LAUNCH_VFS:
            s_cmd.result = do_launch_common(s_cmd.app_id, s_cmd.name, s_cmd.wasm_path,
                                            nullptr, 0);
            break;
        case rt_cmd_type_t::HOTSWAP:
            s_cmd.result = do_hotswap_on_core1();
            break;
        case rt_cmd_type_t::PAUSE:
            s_running.store(false, std::memory_order_release);
            release_app_hardware_locks();
            s_cmd.result = true;
            break;
        case rt_cmd_type_t::UNLOAD_ID:
            for (int i = 0; i < WASM_SLOT_COUNT; ++i) {
                if (s_slots[i].occupied && std::strcmp(s_slots[i].app_str_id, s_cmd.app_id) == 0) {
                    if (i == s_fg_slot) s_running.store(false, std::memory_order_release);
                    unload_slot(i);
                }
            }
            s_cmd.result = true;
            break;
        case rt_cmd_type_t::BENCHMARK: {
            if (!s_slots[0].occupied || !s_slots[1].occupied) {
                ESP_LOGW(TAG, "[BENCH] Need both Slot A and Slot B loaded");
                s_cmd.result = false;
                break;
            }
            size_t dram_start = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            uint64_t total_us = 0;
            for (int i = 0; i < s_cmd.bench_swaps; ++i) {
                do_hotswap_on_core1();
                total_us += s_last_swap_us.load(std::memory_order_relaxed);
            }
            size_t dram_end = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            ESP_LOGI(TAG, "[BENCH] %d consecutive Slot A<->B swaps | avg=%.2f ms | DRAM before=%u B after=%u B (delta=%d B)",
                     s_cmd.bench_swaps,
                     (total_us / static_cast<double>(s_cmd.bench_swaps)) / 1000.0,
                     static_cast<unsigned>(dram_start),
                     static_cast<unsigned>(dram_end),
                     static_cast<int>(dram_end) - static_cast<int>(dram_start));
            s_cmd.result = true;
            break;
        }
        default:
            s_cmd.result = false;
            break;
    }

    s_cmd.type = rt_cmd_type_t::NONE;
    xSemaphoreGive(s_cmd_done);
}

static void* core1_wasm_pthread(void* arg) {
    (void)arg;
    ESP_LOGI(TAG, "Core %d WAMR pthread started", xPortGetCoreID());

    while (true) {
        process_pending_cmd_on_core1();

        if (!s_running.load(std::memory_order_acquire)) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        auto& slot = s_slots[s_fg_slot];
        if (!slot.occupied || !slot.fn_tick) {
            s_running.store(false, std::memory_order_release);
            continue;
        }

        bool ok = wasm_runtime_call_wasm(slot.exec_env, slot.fn_tick, 0, nullptr);
        if (!ok) {
            const char* ex = wasm_runtime_get_exception(slot.inst);
            bool killed = s_kill_requested.exchange(false, std::memory_order_acq_rel);
            size_t dram_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

            if (killed) {
                ESP_LOGW(TAG, "[RUNTIME] App '%s' terminated by Kill-Chord (%s)",
                         slot.name, ex ? ex : "terminated");
                s_kill_event_flag.store(true, std::memory_order_release);
            } else {
                ESP_LOGE(TAG, "[RUNTIME] App '%s' trapped: %s",
                         slot.name, ex ? ex : "unknown");
            }

            unload_slot(s_fg_slot);
            s_running.store(false, std::memory_order_release);

            size_t dram_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            ESP_LOGI(TAG, "[RUNTIME] Slot %c freed | Internal DRAM: %u -> %u B (delta=%d B)",
                     s_fg_slot == 0 ? 'A' : 'B',
                     static_cast<unsigned>(dram_before),
                     static_cast<unsigned>(dram_after),
                     static_cast<int>(dram_after) - static_cast<int>(dram_before));
        } else {
            slot.frames++;
        }

        vTaskDelay(pdMS_TO_TICKS(16));
    }
    return nullptr;
}

static bool send_cmd_to_core1(const rt_cmd_t& req, uint32_t timeout_ms = 5000) {
    if (!s_cmd_mutex) return false;
    xSemaphoreTake(s_cmd_mutex, portMAX_DELAY);
    s_cmd = req;
    xSemaphoreGive(s_cmd_req);
    bool waited = (xSemaphoreTake(s_cmd_done, pdMS_TO_TICKS(timeout_ms)) == pdTRUE);
    bool res = waited ? s_cmd.result : false;
    xSemaphoreGive(s_cmd_mutex);
    return res;
}

bool wasm_cartridge_system_init() {
    s_cmd_mutex = xSemaphoreCreateMutex();
    s_cmd_req   = xSemaphoreCreateBinary();
    s_cmd_done  = xSemaphoreCreateBinary();

    for (int i = 0; i < WASM_SLOT_COUNT; ++i) {
        s_slots[i] = {};
    }

    RuntimeInitArgs init_args{};
    std::memset(&init_args, 0, sizeof(init_args));
    init_args.mem_alloc_type = Alloc_With_Allocator;
    init_args.mem_alloc_option.allocator.malloc_func  = reinterpret_cast<void*>(wamr_psram_malloc);
    init_args.mem_alloc_option.allocator.realloc_func = reinterpret_cast<void*>(wamr_psram_realloc);
    init_args.mem_alloc_option.allocator.free_func    = reinterpret_cast<void*>(wamr_psram_free);

    size_t dram_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

    if (!wasm_runtime_full_init(&init_args)) {
        ESP_LOGE(TAG, "wasm_runtime_full_init() FAILED!");
        return false;
    }

    if (!stickos_abi_register()) {
        return false;
    }

    size_t dram_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    ESP_LOGI(TAG, "WAMR Fast Interpreter ready in PSRAM | DRAM delta: %d B",
             static_cast<int>(dram_after) - static_cast<int>(dram_before));

    esp_pthread_cfg_t pcfg = esp_pthread_get_default_config();
    pcfg.stack_size  = 16384;
    pcfg.prio        = 5;
    pcfg.pin_to_core = 1;
    pcfg.thread_name = "wasm_core1";
    esp_pthread_set_cfg(&pcfg);

    if (pthread_create(&s_core1_thread, nullptr, core1_wasm_pthread, nullptr) != 0) {
        ESP_LOGE(TAG, "pthread_create(wasm_core1) FAILED!");
        return false;
    }
    return true;
}

bool wasm_cartridge_launch_vfs(const char* app_id, const char* name, const char* wasm_path) {
    rt_cmd_t req{};
    req.type = rt_cmd_type_t::LAUNCH_VFS;
    std::snprintf(req.app_id,    sizeof(req.app_id),    "%s", app_id);
    std::snprintf(req.name,      sizeof(req.name),      "%s", name);
    std::snprintf(req.wasm_path, sizeof(req.wasm_path), "%s", wasm_path);
    return send_cmd_to_core1(req);
}

bool wasm_cartridge_launch(const char* app_id, const char* name,
                           const uint8_t* wasm_bytes, size_t wasm_len) {
    rt_cmd_t req{};
    req.type       = rt_cmd_type_t::LAUNCH_MEM;
    req.wasm_bytes = wasm_bytes;
    req.wasm_len   = wasm_len;
    std::snprintf(req.app_id, sizeof(req.app_id), "%s", app_id);
    std::snprintf(req.name,   sizeof(req.name),   "%s", name);
    return send_cmd_to_core1(req);
}

bool wasm_cartridge_hotswap() {
    rt_cmd_t req{};
    req.type = rt_cmd_type_t::HOTSWAP;
    return send_cmd_to_core1(req, 500);
}

void wasm_cartridge_run_swap_benchmark(int swaps) {
    rt_cmd_t req{};
    req.type        = rt_cmd_type_t::BENCHMARK;
    req.bench_swaps = swaps;
    send_cmd_to_core1(req, 10000);
}

void wasm_cartridge_pause_to_launcher() {
    rt_cmd_t req{};
    req.type = rt_cmd_type_t::PAUSE;
    send_cmd_to_core1(req, 500);
}

void wasm_cartridge_unload_if_loaded(const char* app_id) {
    if (!app_id) return;
    rt_cmd_t req{};
    req.type = rt_cmd_type_t::UNLOAD_ID;
    std::snprintf(req.app_id, sizeof(req.app_id), "%s", app_id);
    send_cmd_to_core1(req, 1000);
}

void wasm_cartridge_kill_active() {
    if (!s_running.load(std::memory_order_acquire)) return;

    int idx = s_fg_slot;
    wasm_module_inst_t inst = s_slots[idx].inst;
    s_slots[idx].yield_stop_flag = true;
    s_kill_requested.store(true, std::memory_order_release);

    if (inst) {
        ESP_LOGW(TAG, "[KILL-CHORD] Calling wasm_runtime_terminate() on Slot %c (%s) from Core %d",
                 idx == 0 ? 'A' : 'B', s_slots[idx].name, xPortGetCoreID());
        wasm_runtime_terminate(inst);
    }
}

bool wasm_cartridge_snapshot_fb(uint16_t* dst_rgb565) {
    if (!dst_rgb565 || !s_running.load(std::memory_order_acquire)) return false;
    auto& s = s_slots[s_fg_slot];
    if (!s.occupied || !s.fb_native) return false;
    std::memcpy(dst_rgb565, s.fb_native, STICKOS_FB_BYTES);
    return true;
}

runtime_status_t wasm_cartridge_get_status() {
    runtime_status_t st{};
    st.app_running         = s_running.load(std::memory_order_acquire);
    st.fg_slot             = s_fg_slot;
    st.last_swap_us        = s_last_swap_us.load(std::memory_order_relaxed);
    st.last_load_ms        = s_last_load_ms.load(std::memory_order_relaxed);
    st.was_killed_by_chord = s_kill_event_flag.load(std::memory_order_relaxed);
    for (int i = 0; i < WASM_SLOT_COUNT; ++i) {
        std::snprintf(st.slot_id[i],   sizeof(st.slot_id[i]),   "%s",
                      s_slots[i].occupied ? s_slots[i].app_str_id : "");
        std::snprintf(st.slot_name[i], sizeof(st.slot_name[i]), "%s",
                      s_slots[i].occupied ? s_slots[i].name : "Empty");
    }
    return st;
}

bool wasm_cartridge_is_app_running() {
    return s_running.load(std::memory_order_acquire);
}

bool wasm_cartridge_consume_kill_event() {
    return s_kill_event_flag.exchange(false, std::memory_order_acq_rel);
}

} // namespace stickos
