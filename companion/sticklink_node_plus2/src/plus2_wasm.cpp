#include "plus2_wasm.h"
#include "plus2_hw.h"
#include "plus2_link.h"
#include "plus2_vfs.h"

#include <arpa/inet.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <netdb.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_pthread.h>
#include <esp_random.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <mbedtls/md.h>
#include <wasm_export.h>

namespace plus2 {

static const char* TAG = "plus2_wasm";

constexpr uint32_t WASM_STACK_BYTES    = 16 * 1024;
constexpr uint32_t WASM_HEAP_BYTES     = 128 * 1024;
constexpr int      WASM_MAX_OPEN_FILES = 4;

// --- 16-byte aligned PSRAM Arena Allocator (with SRAM fallback) ---
struct alignas(16) psram_hdr_t {
    uint32_t magic;
    uint32_t size;
    uint64_t reserved;
};
constexpr uint32_t PSRAM_HDR_MAGIC = 0x57A31602u;

static void* wamr_psram_malloc(unsigned int size) {
    if (size == 0) size = 1;
    size_t total = sizeof(psram_hdr_t) + static_cast<size_t>(size);
    auto* hdr = static_cast<psram_hdr_t*>(
        heap_caps_aligned_alloc(16, total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!hdr) {
        hdr = static_cast<psram_hdr_t*>(
            heap_caps_aligned_alloc(16, total, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
        );
    }
    if (!hdr) return nullptr;
    hdr->magic = PSRAM_HDR_MAGIC;
    hdr->size  = size;
    return reinterpret_cast<uint8_t*>(hdr) + sizeof(psram_hdr_t);
}

static void wamr_psram_free(void* ptr) {
    if (!ptr) return;
    auto* hdr = reinterpret_cast<psram_hdr_t*>(
        reinterpret_cast<uint8_t*>(ptr) - sizeof(psram_hdr_t)
    );
    hdr->magic = 0;
    heap_caps_free(hdr);
}

static void* wamr_psram_realloc(void* ptr, unsigned int size) {
    if (!ptr) return wamr_psram_malloc(size);
    if (size == 0) { wamr_psram_free(ptr); return nullptr; }
    auto* old_hdr = reinterpret_cast<psram_hdr_t*>(
        reinterpret_cast<uint8_t*>(ptr) - sizeof(psram_hdr_t)
    );
    uint32_t old_size = (old_hdr->magic == PSRAM_HDR_MAGIC) ? old_hdr->size : 0;
    void* next = wamr_psram_malloc(size);
    if (!next) return nullptr;
    uint32_t copy_len = (old_size < size) ? old_size : size;
    if (copy_len > 0) std::memcpy(next, ptr, copy_len);
    wamr_psram_free(ptr);
    return next;
}

// --- Active Slot Context ---
struct wasm_slot_ctx_t {
    bool                 occupied;
    char                 app_str_id[32];
    char                 name[32];
    uint8_t*             wasm_copy;
    uint32_t             wasm_size;
    wasm_module_t        module;
    wasm_module_inst_t   inst;
    wasm_exec_env_t      exec_env;
    wasm_function_inst_t fn_init;
    wasm_function_inst_t fn_tick;
    uint32_t             fb_wasm_addr;
    uint16_t*            fb_native;
    FILE*                open_fds[WASM_MAX_OPEN_FILES];
    uint32_t             load_ms;
    volatile bool        yield_stop_flag;
};

enum class rt_cmd_t : uint8_t { NONE = 0, LAUNCH_VFS, STOP, UNLOAD_ID };

struct rt_req_t {
    rt_cmd_t type;
    char     app_id[32];
    char     name[32];
    char     wasm_path[96];
    bool     result;
};

static wasm_slot_ctx_t       s_slot{};
static std::atomic<bool>     s_running{false};
static std::atomic<bool>     s_kill_req{false};
static std::atomic<bool>     s_kill_ev{false};
static std::atomic<uint32_t> s_key_down{0};
static std::atomic<uint32_t> s_key_events{0};

static portMUX_TYPE s_imu_mux = portMUX_INITIALIZER_UNLOCKED;
static float        s_imu[6]{0, 0, 1, 0, 0, 0};

static SemaphoreHandle_t s_cmd_mtx  = nullptr;
static SemaphoreHandle_t s_cmd_req  = nullptr;
static SemaphoreHandle_t s_cmd_done = nullptr;
static rt_req_t          s_req{};
static pthread_t         s_core1_tid{};

// Lazy Wi-Fi STA state for .wasm apps
static bool              s_wasm_wifi_busy = false;
static wifi_ap_record_t  s_scan_aps[16]{};
static uint16_t          s_scan_cnt = 0;
static uint8_t           s_i2c_cache[8]{};
static int               s_i2c_cache_cnt = 0;

// Compact 5x7 ASCII font (0x20..0x7E), identical to StickOS S3
static const uint8_t FONT5X7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},
    {0x14,0x7F,0x14,0x7F,0x14},{0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},{0x00,0x1C,0x22,0x41,0x00},
    {0x00,0x41,0x22,0x1C,0x00},{0x14,0x08,0x3E,0x08,0x14},{0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},
    {0x20,0x10,0x08,0x04,0x02},{0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},
    {0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},
    {0x00,0x56,0x36,0x00,0x00},{0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},
    {0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},{0x32,0x49,0x79,0x41,0x3E},
    {0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},
    {0x40,0x40,0x40,0x40,0x40},{0x00,0x01,0x02,0x04,0x00},{0x20,0x54,0x54,0x54,0x78},
    {0x7F,0x48,0x44,0x44,0x38},{0x38,0x44,0x44,0x44,0x20},{0x38,0x44,0x44,0x48,0x7F},
    {0x38,0x54,0x54,0x54,0x18},{0x08,0x7E,0x09,0x01,0x02},{0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78},{0x00,0x44,0x7D,0x40,0x00},{0x20,0x40,0x44,0x3D,0x00},
    {0x7F,0x10,0x28,0x44,0x00},{0x00,0x41,0x7F,0x40,0x00},{0x7C,0x04,0x18,0x04,0x78},
    {0x7C,0x08,0x04,0x04,0x78},{0x38,0x44,0x44,0x44,0x38},{0x7C,0x14,0x14,0x14,0x08},
    {0x08,0x14,0x14,0x18,0x7C},{0x7C,0x08,0x04,0x04,0x08},{0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20},{0x3C,0x40,0x40,0x20,0x7C},{0x1C,0x20,0x40,0x20,0x1C},
    {0x3C,0x40,0x30,0x40,0x3C},{0x44,0x28,0x10,0x28,0x44},{0x0C,0x50,0x50,0x50,0x3C},
    {0x44,0x64,0x54,0x4C,0x44},{0x00,0x08,0x36,0x41,0x00},{0x00,0x00,0x7F,0x00,0x00},
    {0x00,0x41,0x36,0x08,0x00},{0x10,0x08,0x08,0x10,0x08}
};

// --- Helper memory writers ---
static inline void write_u32(wasm_module_inst_t inst, uint32_t off, uint32_t val) {
    if (!off || !wasm_runtime_validate_app_addr(inst, off, 4)) return;
    *static_cast<uint32_t*>(wasm_runtime_addr_app_to_native(inst, off)) = val;
}
static inline void write_f32(wasm_module_inst_t inst, uint32_t off, float val) {
    if (!off || !wasm_runtime_validate_app_addr(inst, off, 4)) return;
    *static_cast<float*>(wasm_runtime_addr_app_to_native(inst, off)) = val;
}

static uint16_t* ensure_fb(wasm_exec_env_t env, uint32_t* out_addr = nullptr) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(env));
    if (!slot) return nullptr;
    if (!slot->fb_native) {
        wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
        void* native = nullptr;
        uint64_t wa = wasm_runtime_module_malloc(inst, STICKOS_FB_BYTES, &native);
        if (!wa || !native) return nullptr;
        std::memset(native, 0, STICKOS_FB_BYTES);
        slot->fb_wasm_addr = static_cast<uint32_t>(wa);
        slot->fb_native    = static_cast<uint16_t*>(native);
    }
    if (out_addr) *out_addr = slot->fb_wasm_addr;
    return slot->fb_native;
}

// ============================================================================
// stickos_v1 Host ABI Implementations (Plus2 Hardware)
// ============================================================================

static uint32_t h_gfx_fb_ptr(wasm_exec_env_t env) {
    uint32_t a = 0; ensure_fb(env, &a); return a;
}

static void h_gfx_present(wasm_exec_env_t env) {
    uint16_t* fb = ensure_fb(env);
    if (!fb) return;
    M5.Display.startWrite();
    M5.Display.setSwapBytes(true);
    M5.Display.pushImage(0, 0, STICKOS_FB_W, STICKOS_FB_H, fb);
    M5.Display.endWrite();
}

static void h_gfx_rect(wasm_exec_env_t env, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t col565) {
    uint16_t* fb = ensure_fb(env);
    if (!fb || w <= 0 || h <= 0) return;
    int32_t x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int32_t x1 = (x + w) > STICKOS_FB_W ? STICKOS_FB_W : (x + w);
    int32_t y1 = (y + h) > STICKOS_FB_H ? STICKOS_FB_H : (y + h);
    uint16_t col = static_cast<uint16_t>(col565 & 0xFFFFu);
    for (int32_t r = y0; r < y1; ++r) {
        uint16_t* dst = fb + r * STICKOS_FB_W + x0;
        for (int32_t c = x0; c < x1; ++c) *dst++ = col;
    }
}

static void h_gfx_text(wasm_exec_env_t env, int32_t x, int32_t y, uint32_t str_o,
                       uint32_t fg565, uint32_t bg565) {
    uint16_t* fb = ensure_fb(env);
    if (!fb) return;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_str_addr(inst, str_o)) return;
    const char* s = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, str_o));
    if (!s) return;
    uint16_t fg = static_cast<uint16_t>(fg565 & 0xFFFFu);
    uint16_t bg = static_cast<uint16_t>(bg565 & 0xFFFFu);
    bool transp = (bg565 > 0xFFFFu);
    int32_t cx = x;
    while (*s && cx < STICKOS_FB_W) {
        unsigned char ch = static_cast<unsigned char>(*s++);
        if (ch < 0x20 || ch > 0x7E) ch = '?';
        const uint8_t* g = FONT5X7[ch - 0x20];
        for (int col = 0; col < 6; ++col) {
            int32_t px = cx + col;
            if (px < 0 || px >= STICKOS_FB_W) continue;
            uint8_t bits = (col < 5) ? g[col] : 0;
            for (int row = 0; row < 8; ++row) {
                int32_t py = y + row;
                if (py < 0 || py >= STICKOS_FB_H) continue;
                bool on = (row < 7) && ((bits >> row) & 1u);
                if (!on && transp) continue;
                fb[py * STICKOS_FB_W + px] = on ? fg : bg;
            }
        }
        cx += 6;
    }
}

static void h_gfx_text_scaled(wasm_exec_env_t env, int32_t x, int32_t y, uint32_t str_o,
                              uint32_t fg565, uint32_t bg565, int32_t scale) {
    uint16_t* fb = ensure_fb(env);
    if (!fb) return;
    if (scale < 1) scale = 1;
    if (scale > 4) scale = 4;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_str_addr(inst, str_o)) return;
    const char* s = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, str_o));
    if (!s) return;
    uint16_t fg = static_cast<uint16_t>(fg565 & 0xFFFFu);
    uint16_t bg = static_cast<uint16_t>(bg565 & 0xFFFFu);
    bool transp = (bg565 > 0xFFFFu);
    int32_t cx = x;
    while (*s && cx < STICKOS_FB_W) {
        unsigned char ch = static_cast<unsigned char>(*s++);
        if (ch < 0x20 || ch > 0x7E) ch = '?';
        const uint8_t* g = FONT5X7[ch - 0x20];
        for (int col = 0; col < 6; ++col) {
            uint8_t bits = (col < 5) ? g[col] : 0;
            for (int row = 0; row < 8; ++row) {
                bool on = (row < 7) && ((bits >> row) & 1u);
                if (!on && transp) continue;
                uint16_t c = on ? fg : bg;
                int32_t bx = cx + col * scale, by = y + row * scale;
                for (int dy = 0; dy < scale; ++dy) {
                    int32_t py = by + dy;
                    if (py < 0 || py >= STICKOS_FB_H) continue;
                    for (int dx = 0; dx < scale; ++dx) {
                        int32_t px = bx + dx;
                        if (px < 0 || px >= STICKOS_FB_W) continue;
                        fb[py * STICKOS_FB_W + px] = c;
                    }
                }
            }
        }
        cx += 6 * scale;
    }
}

static void h_gfx_round_rect(wasm_exec_env_t env, int32_t x, int32_t y, int32_t w, int32_t h,
                             int32_t r, uint32_t col565) {
    uint16_t* fb = ensure_fb(env);
    if (!fb || w <= 0 || h <= 0) return;
    if (r < 0) r = 0;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    uint16_t col = static_cast<uint16_t>(col565 & 0xFFFFu);
    for (int32_t dy = 0; dy < h; ++dy) {
        int32_t py = y + dy;
        if (py < 0 || py >= STICKOS_FB_H) continue;
        int32_t inset = 0;
        if (r > 0 && (dy < r || dy >= h - r)) {
            int32_t cy = (dy < r) ? (r - 1 - dy) : (dy - (h - r));
            int32_t rem = r * r - cy * cy, dx_ok = 0;
            while ((dx_ok + 1) * (dx_ok + 1) <= rem) dx_ok++;
            inset = r - dx_ok;
            if (inset < 0) inset = 0;
        }
        int32_t x0 = x + inset, x1 = x + w - inset;
        if (x0 < 0) x0 = 0;
        if (x1 > STICKOS_FB_W) x1 = STICKOS_FB_W;
        uint16_t* row = &fb[py * STICKOS_FB_W];
        for (int32_t px = x0; px < x1; ++px) row[px] = col;
    }
}

static void h_gfx_line(wasm_exec_env_t env, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t col565) {
    uint16_t* fb = ensure_fb(env);
    if (!fb) return;
    uint16_t col = static_cast<uint16_t>(col565 & 0xFFFFu);
    int32_t dx = x1 > x0 ? (x1 - x0) : (x0 - x1), sx = x0 < x1 ? 1 : -1;
    int32_t dy = -(y1 > y0 ? (y1 - y0) : (y0 - y1)), sy = y0 < y1 ? 1 : -1;
    int32_t err = dx + dy, guard = 512;
    while (guard-- > 0) {
        if (x0 >= 0 && x0 < STICKOS_FB_W && y0 >= 0 && y0 < STICKOS_FB_H) {
            fb[y0 * STICKOS_FB_W + x0] = col;
        }
        if (x0 == x1 && y0 == y1) break;
        int32_t e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

// --- Input, IMU & System ---
static uint32_t h_input_poll(wasm_exec_env_t) {
    return s_key_down.load(std::memory_order_relaxed) |
           s_key_events.exchange(0, std::memory_order_relaxed);
}

static void h_input_imu_read(wasm_exec_env_t env, uint32_t ax_o, uint32_t ay_o, uint32_t az_o,
                             uint32_t gx_o, uint32_t gy_o, uint32_t gz_o) {
    float snap[6];
    portENTER_CRITICAL(&s_imu_mux);
    std::memcpy(snap, s_imu, sizeof(snap));
    portEXIT_CRITICAL(&s_imu_mux);
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    float sign = (hw_prefs().rotation == 3) ? -1.0f : 1.0f;
    write_f32(inst, ax_o, snap[0] * sign);
    write_f32(inst, ay_o, snap[1] * sign);
    write_f32(inst, az_o, snap[2]);
    write_f32(inst, gx_o, snap[3] * sign);
    write_f32(inst, gy_o, snap[4] * sign);
    write_f32(inst, gz_o, snap[5]);
}

static uint32_t h_sys_millis(wasm_exec_env_t) { return hw_millis(); }
static int32_t  h_sys_battery_pct(wasm_exec_env_t) { return hw_battery_pct(); }
static uint32_t h_sys_trng(wasm_exec_env_t) { return esp_random(); }

static uint32_t h_sys_yield(wasm_exec_env_t env) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(env));
    vTaskDelay(1);
    return (slot && slot->yield_stop_flag) ? 1u : 0u;
}

static void h_sys_log(wasm_exec_env_t env, uint32_t str_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_str_addr(inst, str_o)) return;
    const char* s = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, str_o));
    if (s) ESP_LOGI("wasm_app", "%s", s);
}

// --- Sandboxed VFS (/flash/data/<app_id>/) ---
static int32_t h_vfs_open(wasm_exec_env_t env, uint32_t path_o, int32_t mode) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(env));
    if (!slot) return -1;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_str_addr(inst, path_o)) return -1;
    const char* rel = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, path_o));
    int fd = -1;
    for (int i = 0; i < WASM_MAX_OPEN_FILES; ++i) if (!slot->open_fds[i]) { fd = i; break; }
    if (fd < 0) return -1;
    char full[160]{};
    if (!vfs_resolve_sandbox_path(slot->app_str_id, rel, full, sizeof(full), mode != 0)) return -1;
    const char* fm = (mode == 1) ? "wb" : ((mode == 2) ? "ab" : "rb");
    FILE* f = std::fopen(full, fm);
    if (!f) return -1;
    slot->open_fds[fd] = f;
    return fd;
}

static int32_t h_vfs_read(wasm_exec_env_t env, int32_t fd, uint32_t buf_o, uint32_t max_len) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(env));
    if (!slot || fd < 0 || fd >= WASM_MAX_OPEN_FILES || !slot->open_fds[fd]) return -1;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_addr(inst, buf_o, max_len)) return -1;
    void* dst = wasm_runtime_addr_app_to_native(inst, buf_o);
    return static_cast<int32_t>(std::fread(dst, 1, max_len, slot->open_fds[fd]));
}

static int32_t h_vfs_write(wasm_exec_env_t env, int32_t fd, uint32_t buf_o, uint32_t len) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(env));
    if (!slot || fd < 0 || fd >= WASM_MAX_OPEN_FILES || !slot->open_fds[fd]) return -1;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_addr(inst, buf_o, len)) return -1;
    const void* src = wasm_runtime_addr_app_to_native(inst, buf_o);
    return static_cast<int32_t>(std::fwrite(src, 1, len, slot->open_fds[fd]));
}

static int32_t h_vfs_close(wasm_exec_env_t env, int32_t fd) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(env));
    if (!slot || fd < 0 || fd >= WASM_MAX_OPEN_FILES || !slot->open_fds[fd]) return -1;
    std::fclose(slot->open_fds[fd]);
    slot->open_fds[fd] = nullptr;
    return 0;
}

static int32_t h_vfs_list(wasm_exec_env_t env, uint32_t buf_o, uint32_t max_len) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(env));
    if (!slot || max_len < 2) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_addr(inst, buf_o, max_len)) return 0;
    char* dst = static_cast<char*>(wasm_runtime_addr_app_to_native(inst, buf_o));
    return vfs_list_sandbox_dir(slot->app_str_id, dst, max_len) ? static_cast<int32_t>(std::strlen(dst)) : 0;
}

static int32_t h_vfs_has_sd(wasm_exec_env_t) { return 0; }

// --- IR TX (G19) & Audio (G2 Buzzer + SPM1423 Mic) ---
static int32_t h_ir_tx_nec(wasm_exec_env_t, uint32_t addr, uint32_t cmd) {
    hw_ir_send_nec(static_cast<uint8_t>(addr & 0xFFu), static_cast<uint8_t>(cmd & 0xFFu));
    return 1;
}

static int32_t h_ir_tx_raw(wasm_exec_env_t env, uint32_t buf_o, uint32_t cnt) {
    if (cnt == 0 || cnt > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_addr(inst, buf_o, cnt * 2)) return 0;
    const auto* src = static_cast<const uint16_t*>(wasm_runtime_addr_app_to_native(inst, buf_o));
    hw_ir_send_raw(src, cnt);
    return 1;
}

static void h_audio_tone(wasm_exec_env_t, uint32_t hz, uint32_t ms) { hw_tone(hz, ms); }
static int32_t h_audio_mic_start(wasm_exec_env_t) { M5.Mic.begin(); return 1; }
static void h_audio_mic_stop(wasm_exec_env_t) { hw_mic_stop(); }

static int32_t h_audio_fft_read(wasm_exec_env_t env, uint32_t bins_o, uint32_t pk_o, uint32_t db_o) {
    uint8_t bins[32]{};
    uint32_t pk = 0, db10 = 250;
    if (!hw_mic_read_fft(bins, &pk, &db10)) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (bins_o && wasm_runtime_validate_app_addr(inst, bins_o, 32)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, bins_o), bins, 32);
    }
    write_u32(inst, pk_o, pk);
    write_u32(inst, db_o, db10);
    return 1;
}

static int32_t h_audio_pitch_read(wasm_exec_env_t env, uint32_t f_o, uint32_t c_o, uint32_t m_o, uint32_t r_o) {
    uint8_t bins[32]{};
    uint32_t pk = 0, db10 = 250;
    if (!hw_mic_read_fft(bins, &pk, &db10)) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    float hz = static_cast<float>(pk);
    int32_t midi = (hz > 40.0f) ? static_cast<int32_t>(std::roundf(69.0f + 12.0f * std::log2f(hz / 440.0f))) : 0;
    write_f32(inst, f_o, hz);
    write_u32(inst, c_o, 0);
    write_u32(inst, m_o, static_cast<uint32_t>(midi));
    write_u32(inst, r_o, db10 * 10);
    return 1;
}

static int32_t h_audio_cadence_poll(wasm_exec_env_t env, uint32_t thresh, uint32_t rms_o, uint32_t wave_o) {
    int db = hw_mic_sample_db();
    uint32_t rms = static_cast<uint32_t>((db > 25) ? (db - 25) * 40 : 0);
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    write_u32(inst, rms_o, rms);
    if (wave_o && wasm_runtime_validate_app_addr(inst, wave_o, 64)) {
        std::memset(wasm_runtime_addr_app_to_native(inst, wave_o), 0, 64);
    }
    return (rms > thresh) ? 1 : 0;
}

// --- RFC 6238 TOTP (uses BM8563 RTC if epoch == 0!) ---
static int32_t h_crypto_totp(wasm_exec_env_t env, uint32_t b32_o, uint32_t epoch_sec) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_str_addr(inst, b32_o)) return -1;
    const char* s = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, b32_o));
    if (!s || !s[0]) return -1;

    uint8_t key[64]{};
    size_t klen = 0;
    uint32_t buf = 0; int bits = 0;
    for (const char* p = s; *p && klen < sizeof(key); ++p) {
        char c = *p; int v = -1;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a';
        else if (c >= '2' && c <= '7') v = c - '2' + 26;
        if (v < 0) continue;
        buf = (buf << 5) | static_cast<uint32_t>(v);
        bits += 5;
        if (bits >= 8) { bits -= 8; key[klen++] = static_cast<uint8_t>((buf >> bits) & 0xFFu); }
    }
    if (klen == 0) return -1;
    if (epoch_sec == 0) epoch_sec = hw_rtc_get_epoch();

    uint64_t ctr = static_cast<uint64_t>(epoch_sec) / 30ULL;
    uint8_t msg[8];
    for (int i = 7; i >= 0; --i) { msg[i] = static_cast<uint8_t>(ctr & 0xFFu); ctr >>= 8; }

    uint8_t hash[20]{};
    const mbedtls_md_info_t* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA1);
    if (mbedtls_md_hmac(md, key, klen, msg, 8, hash) != 0) return -1;

    int off = hash[19] & 0x0F;
    uint32_t code = ((static_cast<uint32_t>(hash[off] & 0x7F) << 24) |
                     (static_cast<uint32_t>(hash[off + 1]) << 16) |
                     (static_cast<uint32_t>(hash[off + 2]) << 8) |
                     static_cast<uint32_t>(hash[off + 3])) % 1000000u;
    return static_cast<int32_t>(code);
}

// --- StickLink v2 (live background daemon) ---
static int32_t h_sl_start(wasm_exec_env_t, uint32_t) {
    if (link_is_paused()) link_resume_espnow();
    return 1;
}
static void h_sl_stop(wasm_exec_env_t) {}
static int32_t h_sl_toggle_swap(wasm_exec_env_t) { return 0; }

static int32_t h_sl_poll_peers(wasm_exec_env_t env, uint32_t idx, uint32_t nm_o, uint32_t msg_o, uint32_t meta_o) {
    int cnt = link_get_peer_count();
    link_peer_t p{};
    if (link_get_peer(static_cast<int>(idx), &p)) {
        wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
        if (nm_o && wasm_runtime_validate_app_addr(inst, nm_o, 16)) {
            std::snprintf(static_cast<char*>(wasm_runtime_addr_app_to_native(inst, nm_o)), 16, "%s", p.name);
        }
        if (msg_o && wasm_runtime_validate_app_addr(inst, msg_o, 32)) {
            std::snprintf(static_cast<char*>(wasm_runtime_addr_app_to_native(inst, msg_o)), 32, "%s", p.last_msg);
        }
        uint32_t meta = static_cast<uint32_t>(p.battery_pct) |
                        (static_cast<uint32_t>(static_cast<uint8_t>(p.rssi)) << 8) |
                        (p.via_wire ? (1u << 16) : 0u);
        write_u32(inst, meta_o, meta);
    }
    return cnt;
}

static int32_t h_sl_send(wasm_exec_env_t env, int32_t, uint32_t cmd, uint32_t a1, uint32_t a2, uint32_t txt_o) {
    const char* txt = "";
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (txt_o && wasm_runtime_validate_app_str_addr(inst, txt_o)) {
        txt = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, txt_o));
    }
    link_send(static_cast<uint8_t>(cmd), a1, a2, txt);
    return 1;
}

// --- Grove I2C & Hat Bench ---
static int32_t h_bus_scan_all(wasm_exec_env_t env, uint32_t flags_o, uint32_t bp_o, uint32_t bm_o, uint32_t hat_o) {
    s_i2c_cache_cnt = hw_grove_i2c_scan(s_i2c_cache, 8);
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    write_u32(inst, flags_o, (1u << 3)); // BUS_FLAG_I2C_READY
    write_u32(inst, bp_o, static_cast<uint32_t>(hw_battery_pct()));
    write_u32(inst, bm_o, static_cast<uint32_t>(hw_battery_mv()));
    if (hat_o && wasm_runtime_validate_app_addr(inst, hat_o, 24)) {
        std::snprintf(static_cast<char*>(wasm_runtime_addr_app_to_native(inst, hat_o)), 24, "Plus2 Hat/Grove");
    }
    return s_i2c_cache_cnt;
}

static int32_t h_bus_i2c_get(wasm_exec_env_t env, uint32_t idx, uint32_t addr_o, uint32_t who_o, uint32_t nm_o) {
    if (static_cast<int>(idx) >= s_i2c_cache_cnt) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    write_u32(inst, addr_o, s_i2c_cache[idx]);
    write_u32(inst, who_o, 0);
    if (nm_o && wasm_runtime_validate_app_addr(inst, nm_o, 28)) {
        std::snprintf(static_cast<char*>(wasm_runtime_addr_app_to_native(inst, nm_o)), 28,
                      "I2C 0x%02X", s_i2c_cache[idx]);
    }
    return 1;
}

static int32_t h_bus_i2c_read(wasm_exec_env_t env, uint32_t addr, uint32_t reg, uint32_t rx_o, uint32_t len) {
    if (len == 0 || len > 128) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_addr(inst, rx_o, len)) return 0;
    uint8_t r = static_cast<uint8_t>(reg & 0xFFu);
    auto* rx = static_cast<uint8_t*>(wasm_runtime_addr_app_to_native(inst, rx_o));
    return hw_grove_i2c_xfer(static_cast<uint8_t>(addr), &r, 1, rx, len) ? static_cast<int32_t>(len) : -1;
}

static int32_t h_bus_i2c_xfer(wasm_exec_env_t env, uint32_t addr, uint32_t tx_o, uint32_t tx_l,
                              uint32_t rx_o, uint32_t rx_l) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    const uint8_t* tx = nullptr;
    uint8_t* rx = nullptr;
    if (tx_l > 0) {
        if (tx_l > 128 || !wasm_runtime_validate_app_addr(inst, tx_o, tx_l)) return -1;
        tx = static_cast<const uint8_t*>(wasm_runtime_addr_app_to_native(inst, tx_o));
    }
    if (rx_l > 0) {
        if (rx_l > 128 || !wasm_runtime_validate_app_addr(inst, rx_o, rx_l)) return -1;
        rx = static_cast<uint8_t*>(wasm_runtime_addr_app_to_native(inst, rx_o));
    }
    return hw_grove_i2c_xfer(static_cast<uint8_t>(addr), tx, tx_l, rx, rx_l) ? 0 : -1;
}

static int32_t h_hw_adc_mv(wasm_exec_env_t, uint32_t) { return hw_hat_adc_mv(); }

static int32_t h_hw_adc_burst(wasm_exec_env_t env, uint32_t, uint32_t out_o, uint32_t cnt, uint32_t delay_us) {
    if (cnt == 0 || cnt > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_addr(inst, out_o, cnt * 2)) return 0;
    auto* dst = static_cast<uint16_t*>(wasm_runtime_addr_app_to_native(inst, out_o));
    for (uint32_t i = 0; i < cnt; ++i) {
        dst[i] = static_cast<uint16_t>(hw_hat_adc_mv());
        if (delay_us > 0) esp_rom_delay_us(delay_us > 2000 ? 2000 : delay_us);
    }
    return static_cast<int32_t>(cnt);
}

static int32_t h_hw_pwm_set(wasm_exec_env_t, uint32_t gpio, uint32_t hz, uint32_t permille) {
    return hw_pwm_set(static_cast<int>(gpio), hz, permille) ? 1 : 0;
}

// --- Lazy Wi-Fi STA / Scan / HTTP / TCP / WoL ---
static void h_net_stop(wasm_exec_env_t) {
    if (s_wasm_wifi_busy) {
        esp_wifi_disconnect();
        s_wasm_wifi_busy = false;
        link_resume_espnow();
    }
}

static int32_t h_net_wifi_scan(wasm_exec_env_t, uint32_t max_aps) {
    link_pause_for_wifi();
    s_wasm_wifi_busy = true;
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    wifi_scan_config_t sc{};
    sc.show_hidden = false;
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) return 0;
    uint16_t n = (max_aps > 16) ? 16 : static_cast<uint16_t>(max_aps);
    if (esp_wifi_scan_get_ap_records(&n, s_scan_aps) != ESP_OK) return 0;
    s_scan_cnt = n;
    return static_cast<int32_t>(n);
}

static int32_t h_net_wifi_get_ap(wasm_exec_env_t env, uint32_t idx, uint32_t ssid_o, uint32_t meta_o) {
    if (idx >= s_scan_cnt) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (ssid_o && wasm_runtime_validate_app_addr(inst, ssid_o, 24)) {
        std::snprintf(static_cast<char*>(wasm_runtime_addr_app_to_native(inst, ssid_o)), 24,
                      "%s", reinterpret_cast<const char*>(s_scan_aps[idx].ssid));
    }
    uint32_t meta = static_cast<uint32_t>(static_cast<uint8_t>(s_scan_aps[idx].rssi)) |
                    (static_cast<uint32_t>(s_scan_aps[idx].primary) << 8) |
                    (static_cast<uint32_t>(s_scan_aps[idx].authmode) << 16);
    write_u32(inst, meta_o, meta);
    return 1;
}

static int32_t h_net_wifi_connect(wasm_exec_env_t env, uint32_t ssid_o, uint32_t pass_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_str_addr(inst, ssid_o) ||
        !wasm_runtime_validate_app_str_addr(inst, pass_o)) return 0;
    const char* ssid = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, ssid_o));
    const char* pass = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, pass_o));
    if (!ssid || !ssid[0]) return 0;

    link_pause_for_wifi();
    s_wasm_wifi_busy = true;
    esp_wifi_set_mode(WIFI_MODE_STA);
    wifi_config_t wcfg{};
    std::snprintf(reinterpret_cast<char*>(wcfg.sta.ssid), sizeof(wcfg.sta.ssid), "%s", ssid);
    std::snprintf(reinterpret_cast<char*>(wcfg.sta.password), sizeof(wcfg.sta.password), "%s", pass ? pass : "");
    esp_wifi_set_config(WIFI_IF_STA, &wcfg);
    esp_wifi_start();
    esp_wifi_connect();
    for (int i = 0; i < 40; ++i) {
        esp_netif_ip_info_t ip{};
        esp_netif_t* netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (netif && esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.ip.addr != 0) return 1;
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    return 0;
}

static int32_t h_net_wifi_status(wasm_exec_env_t env, uint32_t ip_o) {
    esp_netif_ip_info_t ip{};
    esp_netif_t* netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!netif || esp_netif_get_ip_info(netif, &ip) != ESP_OK || ip.ip.addr == 0) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (ip_o && wasm_runtime_validate_app_addr(inst, ip_o, 16)) {
        std::snprintf(static_cast<char*>(wasm_runtime_addr_app_to_native(inst, ip_o)), 16,
                      IPSTR, IP2STR(&ip.ip));
    }
    return 1;
}

static int32_t h_net_http_req(wasm_exec_env_t env, uint32_t is_post, uint32_t url_o, uint32_t body_o,
                              uint32_t resp_o, uint32_t resp_max) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_str_addr(inst, url_o)) return -1;
    const char* url = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, url_o));
    const char* body = "";
    if (body_o && wasm_runtime_validate_app_str_addr(inst, body_o)) {
        body = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, body_o));
    }
    esp_http_client_config_t cfg{};
    cfg.url        = url;
    cfg.timeout_ms = 3000;
    cfg.method     = is_post ? HTTP_METHOD_POST : HTTP_METHOD_GET;
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return -1;
    if (is_post && body[0]) {
        esp_http_client_set_post_field(cli, body, static_cast<int>(std::strlen(body)));
    }
    int status = -1;
    if (esp_http_client_open(cli, is_post ? static_cast<int>(std::strlen(body)) : 0) == ESP_OK) {
        if (is_post && body[0]) esp_http_client_write(cli, body, static_cast<int>(std::strlen(body)));
        esp_http_client_fetch_headers(cli);
        status = esp_http_client_get_status_code(cli);
        if (resp_o && resp_max > 1 && wasm_runtime_validate_app_addr(inst, resp_o, resp_max)) {
            char* dst = static_cast<char*>(wasm_runtime_addr_app_to_native(inst, resp_o));
            int r = esp_http_client_read(cli, dst, static_cast<int>(resp_max - 1));
            dst[(r > 0) ? r : 0] = '\0';
        }
        esp_http_client_close(cli);
    }
    esp_http_client_cleanup(cli);
    return status;
}

static int32_t h_net_tcp_probe(wasm_exec_env_t env, uint32_t ip_o, uint32_t port) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_str_addr(inst, ip_o)) return 0;
    const char* ip = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, ip_o));
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return 0;
    struct timeval tv{0, 350000};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(static_cast<uint16_t>(port));
    inet_aton(ip, &sa.sin_addr);
    int ok = (connect(s, reinterpret_cast<struct sockaddr*>(&sa), sizeof(sa)) == 0) ? 1 : 0;
    close(s);
    return ok;
}

static int32_t h_net_wol(wasm_exec_env_t env, uint32_t mac_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (!wasm_runtime_validate_app_str_addr(inst, mac_o)) return 0;
    const char* ms = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, mac_o));
    unsigned int b[6]{};
    if (std::sscanf(ms, "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) return 0;
    uint8_t pkt[102];
    std::memset(pkt, 0xFF, 6);
    for (int i = 0; i < 16; ++i) for (int j = 0; j < 6; ++j) pkt[6 + i * 6 + j] = static_cast<uint8_t>(b[j]);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    int bc = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, &bc, sizeof(bc));
    struct sockaddr_in sa{};
    sa.sin_family      = AF_INET;
    sa.sin_port        = htons(9);
    sa.sin_addr.s_addr = INADDR_BROADCAST;
    int sent = sendto(s, pkt, sizeof(pkt), 0, reinterpret_cast<struct sockaddr*>(&sa), sizeof(sa));
    close(s);
    return sent == static_cast<int>(sizeof(pkt)) ? 1 : 0;
}

// --- Plus2 Bonus Extensions (True Hardware DAC & BM8563 RTC) ---
static int32_t h_p2_dac_set(wasm_exec_env_t, uint32_t pin, uint32_t wave, uint32_t val, uint32_t en) {
    hw_dac_set(static_cast<uint8_t>(pin), static_cast<uint8_t>(wave), val, en != 0);
    return 1;
}
static uint32_t h_p2_rtc_epoch(wasm_exec_env_t) { return hw_rtc_get_epoch(); }

// --- Graceful Stubs for StickS3-Only Hardware (prevents unresolved import errors) ---
static void    stub_v0(wasm_exec_env_t) {}
static void    stub_v1(wasm_exec_env_t, uint32_t) {}
static int32_t stub_i0(wasm_exec_env_t) { return 0; }
static int32_t stub_i1(wasm_exec_env_t, uint32_t) { return 0; }
static int32_t stub_i2(wasm_exec_env_t, uint32_t, uint32_t) { return 0; }
static int32_t stub_i3(wasm_exec_env_t, uint32_t, uint32_t, uint32_t) { return 0; }
static int32_t stub_i4(wasm_exec_env_t, uint32_t, uint32_t, uint32_t, uint32_t) { return 0; }
static int32_t stub_i5(wasm_exec_env_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return 0; }
static int32_t stub_i6(wasm_exec_env_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return 0; }

static NativeSymbol s_plus2_natives[] = {
    // Graphics (7)
    {"gfx_fb_ptr",           reinterpret_cast<void*>(h_gfx_fb_ptr),         "()i",       nullptr},
    {"gfx_present",          reinterpret_cast<void*>(h_gfx_present),        "()",        nullptr},
    {"gfx_rect",             reinterpret_cast<void*>(h_gfx_rect),           "(iiiii)",   nullptr},
    {"gfx_text",             reinterpret_cast<void*>(h_gfx_text),           "(iiiii)",   nullptr},
    {"gfx_text_scaled",      reinterpret_cast<void*>(h_gfx_text_scaled),    "(iiiiii)",  nullptr},
    {"gfx_round_rect",       reinterpret_cast<void*>(h_gfx_round_rect),     "(iiiiii)",  nullptr},
    {"gfx_line",             reinterpret_cast<void*>(h_gfx_line),           "(iiiii)",   nullptr},
    // Input, IMU, System (6)
    {"input_poll",           reinterpret_cast<void*>(h_input_poll),         "()i",       nullptr},
    {"input_imu_read",       reinterpret_cast<void*>(h_input_imu_read),     "(iiiiii)",  nullptr},
    {"sys_millis",           reinterpret_cast<void*>(h_sys_millis),         "()i",       nullptr},
    {"sys_battery_pct",      reinterpret_cast<void*>(h_sys_battery_pct),    "()i",       nullptr},
    {"sys_yield",            reinterpret_cast<void*>(h_sys_yield),          "()i",       nullptr},
    {"sys_log",              reinterpret_cast<void*>(h_sys_log),            "(i)",       nullptr},
    {"sys_trng",             reinterpret_cast<void*>(h_sys_trng),           "()i",       nullptr},
    // Sandboxed VFS (6)
    {"vfs_open",             reinterpret_cast<void*>(h_vfs_open),           "(ii)i",     nullptr},
    {"vfs_read",             reinterpret_cast<void*>(h_vfs_read),           "(iii)i",    nullptr},
    {"vfs_write",            reinterpret_cast<void*>(h_vfs_write),          "(iii)i",    nullptr},
    {"vfs_close",            reinterpret_cast<void*>(h_vfs_close),          "(i)i",      nullptr},
    {"vfs_list",             reinterpret_cast<void*>(h_vfs_list),           "(ii)i",     nullptr},
    {"vfs_has_sd",           reinterpret_cast<void*>(h_vfs_has_sd),         "()i",       nullptr},
    // IR (TX live on G19, RX stubbed)
    {"ir_rx_start",          reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"ir_rx_stop",           reinterpret_cast<void*>(stub_v0),              "()",        nullptr},
    {"ir_rx_poll",           reinterpret_cast<void*>(stub_i5),              "(iiiii)i",  nullptr},
    {"ir_rx_copy_raw",       reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"ir_tx_nec",            reinterpret_cast<void*>(h_ir_tx_nec),          "(ii)i",     nullptr},
    {"ir_tx_raw",            reinterpret_cast<void*>(h_ir_tx_raw),          "(ii)i",     nullptr},
    // Audio (live G2 buzzer + SPM1423 mic FFT)
    {"audio_mic_start",      reinterpret_cast<void*>(h_audio_mic_start),    "()i",       nullptr},
    {"audio_mic_stop",       reinterpret_cast<void*>(h_audio_mic_stop),     "()",        nullptr},
    {"audio_fft_read",       reinterpret_cast<void*>(h_audio_fft_read),     "(iii)i",    nullptr},
    {"audio_pitch_read",     reinterpret_cast<void*>(h_audio_pitch_read),   "(iiii)i",   nullptr},
    {"audio_cadence_poll",   reinterpret_cast<void*>(h_audio_cadence_poll), "(iii)i",    nullptr},
    {"audio_tone",           reinterpret_cast<void*>(h_audio_tone),         "(ii)",      nullptr},
    {"audio_wav_start",      reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"audio_wav_pump",       reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"audio_wav_stop",       reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    // Logic / USB (S3-only stubs)
    {"logic_live_mask",      reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"logic_capture",        reinterpret_cast<void*>(stub_i6),              "(iiiiii)i", nullptr},
    {"usb_set_mode",         reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"usb_is_mounted",       reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"usb_hid_key",          reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"usb_hid_type",         reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    // ChameleonUltra BLE (stubs)
    {"cu_start",             reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"cu_stop",              reinterpret_cast<void*>(stub_v0),              "()",        nullptr},
    {"cu_get_status",        reinterpret_cast<void*>(stub_i6),              "(iiiiii)i", nullptr},
    {"cu_refresh",           reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"cu_set_slot",          reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"cu_set_mode",          reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"cu_scan_tag",          reinterpret_cast<void*>(stub_i4),              "(iiii)i",   nullptr},
    {"cu_raw_cmd",           reinterpret_cast<void*>(stub_i6),              "(iiiiii)i", nullptr},
    // StickLink v2 (live)
    {"sl_start",             reinterpret_cast<void*>(h_sl_start),           "(i)i",      nullptr},
    {"sl_stop",              reinterpret_cast<void*>(h_sl_stop),            "()",        nullptr},
    {"sl_poll_peers",        reinterpret_cast<void*>(h_sl_poll_peers),      "(iiii)i",   nullptr},
    {"sl_send",              reinterpret_cast<void*>(h_sl_send),            "(iiiii)i",  nullptr},
    {"sl_toggle_swap",       reinterpret_cast<void*>(h_sl_toggle_swap),     "()i",       nullptr},
    // Grove I2C & Expansion stubs
    {"bus_scan_all",         reinterpret_cast<void*>(h_bus_scan_all),       "(iiii)i",   nullptr},
    {"bus_i2c_get",          reinterpret_cast<void*>(h_bus_i2c_get),        "(iiii)i",   nullptr},
    {"bus_i2c_read",         reinterpret_cast<void*>(h_bus_i2c_read),       "(iiii)i",   nullptr},
    {"bus_i2c_xfer",         reinterpret_cast<void*>(h_bus_i2c_xfer),       "(iiiii)i",  nullptr},
    {"bus_spi_xfer",         reinterpret_cast<void*>(stub_i5),              "(iiiii)i",  nullptr},
    {"bus_rail_ext5v",       reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"exp_cc1101_probe",     reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"exp_cc1101_sweep",     reinterpret_cast<void*>(stub_i4),              "(iiii)i",   nullptr},
    {"exp_cc1101_capture",   reinterpret_cast<void*>(stub_i4),              "(iiii)i",   nullptr},
    {"exp_pn532_probe",      reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"exp_pn532_poll",       reinterpret_cast<void*>(stub_i3),              "(iii)i",    nullptr},
    {"exp_lora_gps_start",   reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"exp_lora_gps_stop",    reinterpret_cast<void*>(stub_v0),              "()",        nullptr},
    {"exp_lora_gps_poll",    reinterpret_cast<void*>(stub_i4),              "(iiii)i",   nullptr},
    {"exp_lora_send",        reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"exp_mlx_probe",        reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"exp_mlx_read",         reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    // Wi-Fi (live) & BLE/PCAP (stubs)
    {"net_stop",             reinterpret_cast<void*>(h_net_stop),           "()",        nullptr},
    {"net_wifi_scan",        reinterpret_cast<void*>(h_net_wifi_scan),      "(i)i",      nullptr},
    {"net_wifi_get_ap",      reinterpret_cast<void*>(h_net_wifi_get_ap),    "(iii)i",    nullptr},
    {"net_wifi_connect",     reinterpret_cast<void*>(h_net_wifi_connect),   "(ii)i",     nullptr},
    {"net_wifi_status",      reinterpret_cast<void*>(h_net_wifi_status),    "(i)i",      nullptr},
    {"net_http_req",         reinterpret_cast<void*>(h_net_http_req),       "(iiiii)i",  nullptr},
    {"net_wol",              reinterpret_cast<void*>(h_net_wol),            "(i)i",      nullptr},
    {"net_tcp_probe",        reinterpret_cast<void*>(h_net_tcp_probe),      "(ii)i",     nullptr},
    {"net_ble_scan_start",   reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"net_ble_get_dev",      reinterpret_cast<void*>(stub_i4),              "(iiii)i",   nullptr},
    {"net_ble_hid_start",    reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"net_ble_hid_conn",     reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"net_ble_hid_send",     reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"net_ap_share_start",   reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"net_ap_share_reqs",    reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"net_pcap_start",       reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"net_pcap_set_ch",      reinterpret_cast<void*>(stub_v1),              "(i)",       nullptr},
    {"net_pcap_poll",        reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"net_ble_midi_start",   reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"net_ble_midi_conn",    reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"net_ble_midi_send",    reinterpret_cast<void*>(stub_i3),              "(iii)i",    nullptr},
    {"net_ble_bridge_start", reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"net_ble_bridge_conn",  reinterpret_cast<void*>(stub_i0),              "()i",       nullptr},
    {"net_ble_bridge_poll",  reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"net_ble_gatt_conn",    reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"net_ble_gatt_info",    reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"net_ble_gatt_write",   reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    // Crypto & Bench
    {"crypto_totp",          reinterpret_cast<void*>(h_crypto_totp),        "(ii)i",     nullptr},
    {"hw_adc_mv",            reinterpret_cast<void*>(h_hw_adc_mv),          "(i)i",      nullptr},
    {"hw_adc_burst",         reinterpret_cast<void*>(h_hw_adc_burst),       "(iiii)i",   nullptr},
    {"hw_pwm_set",           reinterpret_cast<void*>(h_hw_pwm_set),         "(iii)i",    nullptr},
    {"hw_freq_measure",      reinterpret_cast<void*>(stub_i3),              "(iii)i",    nullptr},
    {"hw_ws2812_send",       reinterpret_cast<void*>(stub_i3),              "(iii)i",    nullptr},
    {"hw_uart_open",         reinterpret_cast<void*>(stub_i1),              "(i)i",      nullptr},
    {"hw_uart_read",         reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"hw_uart_write",        reinterpret_cast<void*>(stub_i2),              "(ii)i",     nullptr},
    {"hw_uart_close",        reinterpret_cast<void*>(stub_v0),              "()",        nullptr},
    {"hw_spiflash_read",     reinterpret_cast<void*>(stub_i4),              "(iiii)i",   nullptr},
    // Plus2 Hardware Bonus Extensions
    {"p2_dac_set",           reinterpret_cast<void*>(h_p2_dac_set),         "(iiii)i",   nullptr},
    {"p2_rtc_epoch",         reinterpret_cast<void*>(h_p2_rtc_epoch),       "()i",       nullptr},
};

// ============================================================================
// Core 1 Cartridge Execution Loop
// ============================================================================

static void release_hw_locks() {
    hw_mic_stop();
    hw_grove_set_i2c_mode(false);
    hw_pwm_set(25, 0, 0);
    if (s_wasm_wifi_busy) {
        esp_wifi_disconnect();
        s_wasm_wifi_busy = false;
        link_resume_espnow();
    }
}

static void unload_slot() {
    if (!s_slot.occupied && !s_slot.wasm_copy && !s_slot.module) return;
    for (int i = 0; i < WASM_MAX_OPEN_FILES; ++i) {
        if (s_slot.open_fds[i]) { std::fclose(s_slot.open_fds[i]); s_slot.open_fds[i] = nullptr; }
    }
    release_hw_locks();
    if (s_slot.exec_env) { wasm_runtime_destroy_exec_env(s_slot.exec_env); s_slot.exec_env = nullptr; }
    if (s_slot.inst)     { wasm_runtime_deinstantiate(s_slot.inst);        s_slot.inst     = nullptr; }
    if (s_slot.module)   { wasm_runtime_unload(s_slot.module);             s_slot.module   = nullptr; }
    if (s_slot.wasm_copy){ heap_caps_free(s_slot.wasm_copy);               s_slot.wasm_copy = nullptr; }
    s_slot = {};
}

static bool do_launch_vfs(const char* app_id, const char* name, const char* path) {
    s_kill_req.store(false, std::memory_order_relaxed);
    wasm_clear_latched_input();

    if (s_slot.occupied && std::strcmp(s_slot.app_str_id, app_id) == 0) {
        s_running.store(true, std::memory_order_release);
        return true;
    }

    unload_slot();
    int64_t t0 = esp_timer_get_time();

    uint8_t* buf = nullptr;
    size_t   len = 0;
    if (!vfs_load_file_psram(path, &buf, &len)) return false;

    s_slot.wasm_copy = buf;
    s_slot.wasm_size = static_cast<uint32_t>(len);
    std::snprintf(s_slot.app_str_id, sizeof(s_slot.app_str_id), "%s", app_id);
    std::snprintf(s_slot.name,       sizeof(s_slot.name),       "%s", name);

    char err[128]{};
    s_slot.module = wasm_runtime_load(s_slot.wasm_copy, s_slot.wasm_size, err, sizeof(err));
    if (!s_slot.module) { ESP_LOGE(TAG, "load(%s): %s", name, err); unload_slot(); return false; }

    s_slot.inst = wasm_runtime_instantiate(s_slot.module, WASM_STACK_BYTES, WASM_HEAP_BYTES, err, sizeof(err));
    if (!s_slot.inst) { ESP_LOGE(TAG, "instantiate(%s): %s", name, err); unload_slot(); return false; }

    s_slot.exec_env = wasm_runtime_create_exec_env(s_slot.inst, WASM_STACK_BYTES);
    if (!s_slot.exec_env) { unload_slot(); return false; }

    wasm_runtime_set_user_data(s_slot.exec_env, &s_slot);
    s_slot.fn_init = wasm_runtime_lookup_function(s_slot.inst, "app_init");
    s_slot.fn_tick = wasm_runtime_lookup_function(s_slot.inst, "app_tick");
    if (!s_slot.fn_tick) { unload_slot(); return false; }

    s_slot.occupied        = true;
    s_slot.yield_stop_flag = false;

    if (s_slot.fn_init && !wasm_runtime_call_wasm(s_slot.exec_env, s_slot.fn_init, 0, nullptr)) {
        unload_slot();
        return false;
    }

    s_slot.load_ms = static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000);
    s_running.store(true, std::memory_order_release);
    ESP_LOGI(TAG, "Loaded '%s' into PSRAM in %lu ms", name, (unsigned long)s_slot.load_ms);
    return true;
}

static void process_cmd_core1() {
    if (xSemaphoreTake(s_cmd_req, 0) != pdTRUE) return;
    switch (s_req.type) {
        case rt_cmd_t::LAUNCH_VFS:
            s_req.result = do_launch_vfs(s_req.app_id, s_req.name, s_req.wasm_path);
            break;
        case rt_cmd_t::STOP:
            s_running.store(false, std::memory_order_release);
            release_hw_locks();
            s_req.result = true;
            break;
        case rt_cmd_t::UNLOAD_ID:
            if (s_slot.occupied && std::strcmp(s_slot.app_str_id, s_req.app_id) == 0) {
                s_running.store(false, std::memory_order_release);
                unload_slot();
            }
            s_req.result = true;
            break;
        default:
            s_req.result = false;
            break;
    }
    s_req.type = rt_cmd_t::NONE;
    xSemaphoreGive(s_cmd_done);
}

static void* core1_wasm_thread(void*) {
    while (true) {
        process_cmd_core1();
        if (!s_running.load(std::memory_order_acquire)) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (!s_slot.occupied || !s_slot.fn_tick) {
            s_running.store(false, std::memory_order_release);
            continue;
        }
        if (!wasm_runtime_call_wasm(s_slot.exec_env, s_slot.fn_tick, 0, nullptr)) {
            bool killed = s_kill_req.exchange(false, std::memory_order_acq_rel);
            if (killed) s_kill_ev.store(true, std::memory_order_release);
            unload_slot();
            s_running.store(false, std::memory_order_release);
        }
        vTaskDelay(pdMS_TO_TICKS(16));
    }
    return nullptr;
}

static bool send_cmd(const rt_req_t& req, uint32_t timeout_ms = 5000) {
    if (!s_cmd_mtx) return false;
    xSemaphoreTake(s_cmd_mtx, portMAX_DELAY);
    s_req = req;
    xSemaphoreGive(s_cmd_req);
    bool ok = (xSemaphoreTake(s_cmd_done, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) ? s_req.result : false;
    xSemaphoreGive(s_cmd_mtx);
    return ok;
}

bool wasm_system_init() {
    s_cmd_mtx  = xSemaphoreCreateMutex();
    s_cmd_req  = xSemaphoreCreateBinary();
    s_cmd_done = xSemaphoreCreateBinary();

    RuntimeInitArgs args{};
    args.mem_alloc_type = Alloc_With_Allocator;
    args.mem_alloc_option.allocator.malloc_func  = reinterpret_cast<void*>(wamr_psram_malloc);
    args.mem_alloc_option.allocator.realloc_func = reinterpret_cast<void*>(wamr_psram_realloc);
    args.mem_alloc_option.allocator.free_func    = reinterpret_cast<void*>(wamr_psram_free);

    if (!wasm_runtime_full_init(&args)) return false;
    if (!wasm_runtime_register_natives("stickos_v1", s_plus2_natives,
                                       sizeof(s_plus2_natives) / sizeof(NativeSymbol))) {
        return false;
    }

    esp_pthread_cfg_t pcfg = esp_pthread_get_default_config();
    pcfg.stack_size  = 16384;
    pcfg.prio        = 5;
    pcfg.pin_to_core = 1;
    pcfg.thread_name = "p2_wasm";
    esp_pthread_set_cfg(&pcfg);
    return pthread_create(&s_core1_tid, nullptr, core1_wasm_thread, nullptr) == 0;
}

bool wasm_launch_vfs(const char* app_id, const char* name, const char* wasm_path) {
    rt_req_t req{};
    req.type = rt_cmd_t::LAUNCH_VFS;
    std::snprintf(req.app_id,    sizeof(req.app_id),    "%s", app_id);
    std::snprintf(req.name,      sizeof(req.name),      "%s", name);
    std::snprintf(req.wasm_path, sizeof(req.wasm_path), "%s", wasm_path);
    return send_cmd(req);
}

void wasm_stop_active() {
    if (!s_running.load(std::memory_order_acquire)) return;
    s_slot.yield_stop_flag = true;
    rt_req_t req{}; req.type = rt_cmd_t::STOP;
    send_cmd(req, 600);
}

void wasm_unload_if_loaded(const char* app_id) {
    if (!app_id) return;
    rt_req_t req{}; req.type = rt_cmd_t::UNLOAD_ID;
    std::snprintf(req.app_id, sizeof(req.app_id), "%s", app_id);
    send_cmd(req, 1000);
}

void wasm_kill_active() {
    if (!s_running.load(std::memory_order_acquire)) return;
    s_slot.yield_stop_flag = true;
    s_kill_req.store(true, std::memory_order_release);
    if (s_slot.inst) wasm_runtime_terminate(s_slot.inst);
}

bool wasm_is_running() { return s_running.load(std::memory_order_acquire); }
bool wasm_consume_kill_event() { return s_kill_ev.exchange(false, std::memory_order_acq_rel); }

wasm_status_t wasm_get_status() {
    wasm_status_t st{};
    st.running         = s_running.load(std::memory_order_acquire);
    st.load_ms         = s_slot.load_ms;
    st.psram_free      = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    st.psram_total     = static_cast<uint32_t>(heap_caps_get_total_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    st.killed_by_chord = s_kill_ev.load(std::memory_order_relaxed);
    std::snprintf(st.app_id,   sizeof(st.app_id),   "%s", s_slot.occupied ? s_slot.app_str_id : "");
    std::snprintf(st.app_name, sizeof(st.app_name), "%s", s_slot.occupied ? s_slot.name : "");
    return st;
}

void wasm_update_input(uint32_t down_mask, uint32_t event_mask) {
    s_key_down.store(down_mask, std::memory_order_relaxed);
    if (event_mask) s_key_events.fetch_or(event_mask, std::memory_order_relaxed);
}

void wasm_clear_latched_input() { s_key_events.store(0, std::memory_order_relaxed); }

void wasm_update_imu(float ax, float ay, float az, float gx, float gy, float gz) {
    portENTER_CRITICAL(&s_imu_mux);
    s_imu[0] = ax; s_imu[1] = ay; s_imu[2] = az;
    s_imu[3] = gx; s_imu[4] = gy; s_imu[5] = gz;
    portEXIT_CRITICAL(&s_imu_mux);
}

} // namespace plus2
