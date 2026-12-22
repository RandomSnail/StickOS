#include "stickos_abi.h"

#include "kernel/ar_audio.h"
#include "kernel/ar_bench.h"
#include "kernel/ar_bus.h"
#include "kernel/ar_chameleon.h"
#include "kernel/ar_exp_drivers.h"
#include "kernel/ar_ir.h"
#include "kernel/ar_logic.h"
#include "kernel/ar_net.h"
#include "kernel/ar_sticklink.h"
#include "kernel/ar_usb.h"
#include "vfs/ar_vfs.h"
#include "wasm_cartridge.h"

#include <atomic>
#include <cstring>
#include <M5Unified.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <wasm_export.h>

namespace stickos {

static const char* TAG = "stickos_abi";

static std::atomic<uint32_t> s_key_down{0};
static std::atomic<uint32_t> s_key_events{0};
static portMUX_TYPE          s_imu_mux = portMUX_INITIALIZER_UNLOCKED;
static bsp_imu_t             s_latest_imu{};

// Compact 5x7 ASCII font (0x20..0x7E) for fast zero-dependency gfx_text() into RGB565 FB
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

void stickos_abi_update_input(uint32_t down_mask, uint32_t event_mask) {
    s_key_down.store(down_mask, std::memory_order_relaxed);
    if (event_mask) {
        s_key_events.fetch_or(event_mask, std::memory_order_relaxed);
    }
}

void stickos_abi_clear_latched_input() {
    s_key_events.store(0, std::memory_order_relaxed);
}

void stickos_abi_update_imu(const bsp_imu_t& imu) {
    portENTER_CRITICAL(&s_imu_mux);
    s_latest_imu = imu;
    portEXIT_CRITICAL(&s_imu_mux);
}

// Helper: ensure the calling Wasm instance has its 64.8 KB RGB565 FB inside linear memory
static uint16_t* ensure_slot_fb(wasm_exec_env_t exec_env, uint32_t* out_wasm_addr = nullptr) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (!slot) return nullptr;

    if (!slot->fb_native) {
        wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
        void* native_ptr = nullptr;
        uint64_t wasm_addr = wasm_runtime_module_malloc(inst, STICKOS_FB_BYTES, &native_ptr);
        if (wasm_addr == 0 || !native_ptr) {
            ESP_LOGE(TAG, "Failed to allocate 64.8 KB framebuffer in Wasm linear memory!");
            return nullptr;
        }
        std::memset(native_ptr, 0, STICKOS_FB_BYTES);
        slot->fb_wasm_addr = static_cast<uint32_t>(wasm_addr);
        slot->fb_native    = static_cast<uint16_t*>(native_ptr);
    }
    if (out_wasm_addr) *out_wasm_addr = slot->fb_wasm_addr;
    return slot->fb_native;
}

// --- stickos_v1::gfx_* ---

static uint32_t host_gfx_fb_ptr(wasm_exec_env_t exec_env) {
    uint32_t addr = 0;
    ensure_slot_fb(exec_env, &addr);
    return addr;
}

static void host_gfx_present(wasm_exec_env_t exec_env) {
    uint16_t* fb = ensure_slot_fb(exec_env);
    if (!fb) return;

    // Executed on Core 1: DMA-push 64.8 KB RGB565 framebuffer straight to ST7789P3
    M5.Display.startWrite();
    M5.Display.setSwapBytes(true);
    M5.Display.pushImage(0, 0, STICKOS_FB_W, STICKOS_FB_H, fb);
    M5.Display.endWrite();
}

static void host_gfx_rect(wasm_exec_env_t exec_env,
                          int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color565) {
    uint16_t* fb = ensure_slot_fb(exec_env);
    if (!fb || w <= 0 || h <= 0) return;

    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < 0 ? 0 : y;
    int32_t x1 = (x + w) > STICKOS_FB_W ? STICKOS_FB_W : (x + w);
    int32_t y1 = (y + h) > STICKOS_FB_H ? STICKOS_FB_H : (y + h);
    if (x0 >= x1 || y0 >= y1) return;

    uint16_t col = static_cast<uint16_t>(color565 & 0xFFFFu);
    for (int32_t row = y0; row < y1; ++row) {
        uint16_t* dst = fb + (row * STICKOS_FB_W) + x0;
        for (int32_t c = x0; c < x1; ++c) {
            *dst++ = col;
        }
    }
}

static void host_gfx_text(wasm_exec_env_t exec_env,
                          int32_t x, int32_t y, uint32_t str_offset,
                          uint32_t fg565, uint32_t bg565) {
    uint16_t* fb = ensure_slot_fb(exec_env);
    if (!fb) return;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, str_offset)) return;
    const char* s = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, str_offset));
    if (!s) return;

    uint16_t fg = static_cast<uint16_t>(fg565 & 0xFFFFu);
    uint16_t bg = static_cast<uint16_t>(bg565 & 0xFFFFu);
    int32_t cx = x;

    while (*s && cx < STICKOS_FB_W) {
        unsigned char ch = static_cast<unsigned char>(*s++);
        if (ch < 0x20 || ch > 0x7E) ch = '?';
        const uint8_t* glyph = FONT5X7[ch - 0x20];

        for (int col = 0; col < 6; ++col) {
            int32_t px = cx + col;
            if (px < 0 || px >= STICKOS_FB_W) continue;
            uint8_t bits = (col < 5) ? glyph[col] : 0;
            for (int row = 0; row < 8; ++row) {
                int32_t py = y + row;
                if (py < 0 || py >= STICKOS_FB_H) continue;
                bool on = (row < 7) && ((bits >> row) & 1u);
                fb[py * STICKOS_FB_W + px] = on ? fg : bg;
            }
        }
        cx += 6;
    }
}

static void host_gfx_text_scaled(wasm_exec_env_t exec_env,
                                 int32_t x, int32_t y,
                                 uint32_t str_offset,
                                 uint32_t fg565, uint32_t bg565, int32_t scale) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (!slot || !slot->fb_native) return;
    if (scale < 1) scale = 1;
    if (scale > 4) scale = 4;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, str_offset)) return;
    const char* s = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, str_offset));
    if (!s) return;

    uint16_t* fb = slot->fb_native;
    uint16_t fg  = static_cast<uint16_t>(fg565 & 0xFFFFu);
    uint16_t bg  = static_cast<uint16_t>(bg565 & 0xFFFFu);
    bool transparent = (bg565 > 0xFFFFu); // pass 0x10000 for transparent bg!

    int32_t cx = x;
    while (*s && cx < STICKOS_FB_W) {
        unsigned char ch = static_cast<unsigned char>(*s++);
        if (ch < 0x20 || ch > 0x7E) ch = '?';
        const uint8_t* glyph = FONT5X7[ch - 0x20];

        for (int col = 0; col < 6; ++col) {
            uint8_t bits = (col < 5) ? glyph[col] : 0;
            for (int row = 0; row < 8; ++row) {
                bool on = (row < 7) && ((bits >> row) & 1u);
                if (!on && transparent) continue;
                uint16_t c = on ? fg : bg;
                int32_t bx = cx + col * scale;
                int32_t by = y + row * scale;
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

static void host_gfx_round_rect(wasm_exec_env_t exec_env,
                                int32_t x, int32_t y, int32_t w, int32_t h,
                                int32_t r, uint32_t color565) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (!slot || !slot->fb_native || w <= 0 || h <= 0) return;
    if (r < 0) r = 0;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;

    uint16_t* fb = slot->fb_native;
    uint16_t col = static_cast<uint16_t>(color565 & 0xFFFFu);

    for (int32_t dy = 0; dy < h; ++dy) {
        int32_t py = y + dy;
        if (py < 0 || py >= STICKOS_FB_H) continue;
        int32_t inset = 0;
        if (r > 0 && (dy < r || dy >= h - r)) {
            int32_t cy = (dy < r) ? (r - 1 - dy) : (dy - (h - r));
            // Fast integer circle inset
            int32_t rem = r * r - cy * cy;
            int32_t dx_ok = 0;
            while ((dx_ok + 1) * (dx_ok + 1) <= rem) dx_ok++;
            inset = r - dx_ok;
            if (inset < 0) inset = 0;
        }
        int32_t x0 = x + inset;
        int32_t x1 = x + w - inset;
        if (x0 < 0) x0 = 0;
        if (x1 > STICKOS_FB_W) x1 = STICKOS_FB_W;
        uint16_t* row = &fb[py * STICKOS_FB_W];
        for (int32_t px = x0; px < x1; ++px) row[px] = col;
    }
}

static void host_gfx_line(wasm_exec_env_t exec_env,
                          int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                          uint32_t color565) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (!slot || !slot->fb_native) return;
    uint16_t* fb = slot->fb_native;
    uint16_t col = static_cast<uint16_t>(color565 & 0xFFFFu);

    int32_t dx = x1 > x0 ? (x1 - x0) : (x0 - x1);
    int32_t sx = x0 < x1 ? 1 : -1;
    int32_t dy = -(y1 > y0 ? (y1 - y0) : (y0 - y1));
    int32_t sy = y0 < y1 ? 1 : -1;
    int32_t err = dx + dy;
    int32_t guard = 512;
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

// --- stickos_v1::input_* ---

static uint32_t host_input_poll(wasm_exec_env_t exec_env) {
    (void)exec_env;
    uint32_t down = s_key_down.load(std::memory_order_relaxed);
    uint32_t ev   = s_key_events.exchange(0, std::memory_order_relaxed);
    return down | ev;
}

static void write_wasm_f32(wasm_module_inst_t inst, uint32_t offset, float val) {
    if (offset == 0) return;
    if (!wasm_runtime_validate_app_addr(inst, offset, sizeof(float))) return;
    auto* ptr = static_cast<float*>(wasm_runtime_addr_app_to_native(inst, offset));
    if (ptr) *ptr = val;
}

static void host_input_imu_read(wasm_exec_env_t exec_env,
                                uint32_t ax_o, uint32_t ay_o, uint32_t az_o,
                                uint32_t gx_o, uint32_t gy_o, uint32_t gz_o) {
    bsp_imu_t snap{};
    portENTER_CRITICAL(&s_imu_mux);
    snap = s_latest_imu;
    portEXIT_CRITICAL(&s_imu_mux);

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    // Flip X/Y automatically when user rotates display 180 deg (rot=3)
    float sign = (bsp_get_rotation() == 3) ? -1.0f : 1.0f;
    write_wasm_f32(inst, ax_o, snap.ax * sign);
    write_wasm_f32(inst, ay_o, snap.ay * sign);
    write_wasm_f32(inst, az_o, snap.az);
    write_wasm_f32(inst, gx_o, snap.gx * sign);
    write_wasm_f32(inst, gy_o, snap.gy * sign);
    write_wasm_f32(inst, gz_o, snap.gz);
}

// --- stickos_v1::sys_* ---

static uint32_t host_sys_millis(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

static int32_t host_sys_battery_pct(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return bsp_read_power().battery_pct;
}

static uint32_t host_sys_yield(wasm_exec_env_t exec_env) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    vTaskDelay(1);
    return (slot && slot->yield_stop_flag) ? 1u : 0u;
}

static void host_sys_log(wasm_exec_env_t exec_env, uint32_t str_offset) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, str_offset)) return;
    const char* s = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, str_offset));
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (s) {
        ESP_LOGI("wasm_app", "[%s] %s", (slot && slot->name[0]) ? slot->name : "app", s);
    }
}

// --- stickos_v1::vfs_* (strictly sandboxed to /data/<app_id>/) ---

static int32_t host_vfs_open(wasm_exec_env_t exec_env, uint32_t path_offset, int32_t mode) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (!slot || !slot->app_str_id[0]) return -1;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, path_offset)) return -2;
    const char* rel = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, path_offset));
    if (!rel) return -2;

    char full_path[160]{};
    if (!ar_vfs_resolve_sandbox_path(slot->app_str_id, rel, full_path, sizeof(full_path), mode != 0)) {
        ESP_LOGW(TAG, "[SANDBOX] Rejected vfs_open('%s') for app '%s'", rel, slot->app_str_id);
        return -3;
    }

    int fd = -1;
    for (int i = 0; i < WASM_MAX_OPEN_FILES; ++i) {
        if (!slot->open_fds[i]) { fd = i; break; }
    }
    if (fd < 0) return -4;

    const char* fmode = (mode == 1) ? "wb" : ((mode == 2) ? "ab" : "rb");
    FILE* f = std::fopen(full_path, fmode);
    if (!f) return -5;

    slot->open_fds[fd] = f;
    return fd;
}

static int32_t host_vfs_read(wasm_exec_env_t exec_env, int32_t fd, uint32_t buf_offset, uint32_t max_len) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (!slot || fd < 0 || fd >= WASM_MAX_OPEN_FILES || !slot->open_fds[fd]) return -1;
    if (max_len == 0) return 0;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, buf_offset, max_len)) return -2;
    void* dst = wasm_runtime_addr_app_to_native(inst, buf_offset);
    if (!dst) return -2;

    return static_cast<int32_t>(std::fread(dst, 1, max_len, slot->open_fds[fd]));
}

static int32_t host_vfs_write(wasm_exec_env_t exec_env, int32_t fd, uint32_t buf_offset, uint32_t len) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (!slot || fd < 0 || fd >= WASM_MAX_OPEN_FILES || !slot->open_fds[fd]) return -1;
    if (len == 0) return 0;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, buf_offset, len)) return -2;
    const void* src = wasm_runtime_addr_app_to_native(inst, buf_offset);
    if (!src) return -2;

    return static_cast<int32_t>(std::fwrite(src, 1, len, slot->open_fds[fd]));
}

static int32_t host_vfs_close(wasm_exec_env_t exec_env, int32_t fd) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (!slot || fd < 0 || fd >= WASM_MAX_OPEN_FILES || !slot->open_fds[fd]) return -1;
    std::fclose(slot->open_fds[fd]);
    slot->open_fds[fd] = nullptr;
    return 0;
}

static int32_t host_vfs_list(wasm_exec_env_t exec_env, uint32_t buf_offset, uint32_t max_len) {
    auto* slot = static_cast<wasm_slot_ctx_t*>(wasm_runtime_get_user_data(exec_env));
    if (!slot || !slot->app_str_id[0] || max_len == 0) return -1;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, buf_offset, max_len)) return -2;
    char* dst = static_cast<char*>(wasm_runtime_addr_app_to_native(inst, buf_offset));
    if (!dst) return -2;

    if (!ar_vfs_list_sandbox_dir(slot->app_str_id, dst, max_len)) return -3;
    return static_cast<int32_t>(std::strlen(dst));
}

static int32_t host_vfs_has_sd(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_vfs_has_sd() ? 1 : 0;
}

// --- stickos_v1::ir_* (Auto-amp-muting IR arbiter) ---

static int32_t host_ir_rx_start(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_ir_rx_acquire() ? 1 : 0;
}

static void host_ir_rx_stop(wasm_exec_env_t exec_env) {
    (void)exec_env;
    ar_ir_rx_release();
}

static void write_wasm_u32(wasm_module_inst_t inst, uint32_t offset, uint32_t val) {
    if (offset == 0) return;
    if (!wasm_runtime_validate_app_addr(inst, offset, sizeof(uint32_t))) return;
    auto* ptr = static_cast<uint32_t*>(wasm_runtime_addr_app_to_native(inst, offset));
    if (ptr) *ptr = val;
}

static int32_t host_ir_rx_poll(wasm_exec_env_t exec_env,
                               uint32_t proto_o, uint32_t addr_o, uint32_t cmd_o,
                               uint32_t syms_o, uint32_t dur_o) {
    ir_capture_t cap{};
    if (!ar_ir_rx_poll(&cap)) return 0;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, proto_o, static_cast<uint32_t>(cap.protocol));
    write_wasm_u32(inst, addr_o,  cap.address);
    write_wasm_u32(inst, cmd_o,   cap.command);
    write_wasm_u32(inst, syms_o,  static_cast<uint32_t>(cap.symbol_count));
    write_wasm_u32(inst, dur_o,   cap.duration_us);
    return 1;
}

static int32_t host_ir_tx_nec(wasm_exec_env_t exec_env, uint32_t addr, uint32_t cmd) {
    (void)exec_env;
    return ar_ir_tx_nec(static_cast<uint16_t>(addr), static_cast<uint16_t>(cmd)) ? 1 : 0;
}

static int32_t host_ir_rx_copy_raw(wasm_exec_env_t exec_env, uint32_t out_us_o, uint32_t max_cnt) {
    if (max_cnt == 0 || max_cnt > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, out_us_o, max_cnt * 2)) return 0;
    auto* dst = static_cast<uint16_t*>(wasm_runtime_addr_app_to_native(inst, out_us_o));
    return static_cast<int32_t>(ar_ir_get_last_raw(dst, max_cnt));
}

static int32_t host_ir_tx_raw(wasm_exec_env_t exec_env, uint32_t in_us_o, uint32_t cnt) {
    if (cnt < 2 || cnt > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, in_us_o, cnt * 2)) return 0;
    const auto* src = static_cast<const uint16_t*>(wasm_runtime_addr_app_to_native(inst, in_us_o));
    return ar_ir_tx_raw(src, cnt) ? 1 : 0;
}

// --- stickos_v1::audio_* (ES8311 MEMS Mic + Native FFT / Pitch / Cadence DSP) ---

static int32_t host_audio_mic_start(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_audio_mic_start() ? 1 : 0;
}

static void host_audio_mic_stop(wasm_exec_env_t exec_env) {
    (void)exec_env;
    ar_audio_mic_stop();
}

static int32_t host_audio_fft_read(wasm_exec_env_t exec_env, uint32_t bins32_o,
                                   uint32_t peak_hz_o, uint32_t db_x10_o) {
    audio_fft_t fft{};
    if (!ar_audio_compute_fft(&fft)) return 0;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (bins32_o && wasm_runtime_validate_app_addr(inst, bins32_o, 32)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, bins32_o), fft.bins, 32);
    }
    write_wasm_u32(inst, peak_hz_o, fft.peak_hz);
    write_wasm_u32(inst, db_x10_o,  static_cast<uint32_t>(fft.db_x10));
    return 1;
}

static int32_t host_audio_pitch_read(wasm_exec_env_t exec_env, uint32_t freq_o,
                                     uint32_t cents_o, uint32_t midi_o, uint32_t rms_o) {
    audio_pitch_t p{};
    if (!ar_audio_compute_pitch(&p)) return 0;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_f32(inst, freq_o,  p.freq_hz);
    write_wasm_u32(inst, cents_o, static_cast<uint32_t>(static_cast<int32_t>(p.cents)));
    write_wasm_u32(inst, midi_o,  static_cast<uint32_t>(static_cast<int32_t>(p.midi_note)));
    write_wasm_u32(inst, rms_o,   p.rms);
    return 1;
}

static int32_t host_audio_cadence_poll(wasm_exec_env_t exec_env, uint32_t thresh_rms,
                                       uint32_t rms_o, uint32_t wave64_o) {
    uint16_t rms = 0;
    int8_t wave[64]{};
    int cmd = ar_audio_poll_cadence(static_cast<uint16_t>(thresh_rms), &rms, wave);

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, rms_o, rms);
    if (wave64_o && wasm_runtime_validate_app_addr(inst, wave64_o, 64)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, wave64_o), wave, 64);
    }
    return cmd;
}

static void host_audio_tone(wasm_exec_env_t exec_env, uint32_t freq_hz, uint32_t dur_ms) {
    (void)exec_env;
    ar_audio_play_tone(static_cast<uint16_t>(freq_hz), static_cast<uint16_t>(dur_ms));
}

// --- stickos_v1::logic_* (8-channel Hat2 G1..G8 Logic Analyzer) ---

static uint32_t host_logic_live_mask(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_logic_read_live_mask();
}

static int32_t host_logic_capture(wasm_exec_env_t exec_env, uint32_t rate_hz, uint32_t count,
                                  uint32_t wait_edge, uint32_t trace_o, uint32_t trace_max,
                                  uint32_t trans_o) {
    logic_capture_info_t info{};
    if (!ar_logic_capture(rate_hz, count, wait_edge != 0, 1500, &info)) return 0;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, trans_o, info.transitions);
    if (trace_o && trace_max > 0 && wasm_runtime_validate_app_addr(inst, trace_o, trace_max)) {
        auto* dst = static_cast<uint8_t*>(wasm_runtime_addr_app_to_native(inst, trace_o));
        return static_cast<int32_t>(ar_logic_get_trace(dst, trace_max, 0));
    }
    return static_cast<int32_t>(info.sample_count);
}

// --- stickos_v1::usb_* (Dynamic USB-OTG Persona & HID Keyboard) ---

static int32_t host_usb_set_mode(wasm_exec_env_t exec_env, uint32_t mode) {
    (void)exec_env;
    if (mode > 2) return 0;
    return ar_usb_set_mode(static_cast<usb_mode_t>(mode)) ? 1 : 0;
}

static int32_t host_usb_is_mounted(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_usb_is_mounted() ? 1 : 0;
}

static int32_t host_usb_hid_key(wasm_exec_env_t exec_env, uint32_t keycode, uint32_t modifier) {
    (void)exec_env;
    return ar_usb_hid_key(static_cast<uint8_t>(keycode), static_cast<uint8_t>(modifier)) ? 1 : 0;
}

static int32_t host_usb_hid_type(wasm_exec_env_t exec_env, uint32_t str_offset) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, str_offset)) return 0;
    const char* s = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, str_offset));
    return (s && ar_usb_hid_type(s)) ? 1 : 0;
}

// --- stickos_v1::cu_* (ChameleonUltra BLE NUS Controller) ---

static int32_t host_cu_start(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_chameleon_start() ? 1 : 0;
}

static void host_cu_stop(wasm_exec_env_t exec_env) {
    (void)exec_env;
    ar_chameleon_stop();
}

static int32_t host_cu_get_status(wasm_exec_env_t exec_env,
                                  uint32_t state_o, uint32_t slot_o, uint32_t mode_o,
                                  uint32_t bat_o, uint32_t name24_o, uint32_t nick24_o) {
    auto st = ar_chameleon_get_status();
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, state_o, static_cast<uint32_t>(st.state));
    write_wasm_u32(inst, slot_o,  st.active_slot);
    write_wasm_u32(inst, mode_o,  st.is_reader_mode ? 1u : 0u);
    write_wasm_u32(inst, bat_o,   (static_cast<uint32_t>(st.battery_mv) << 16) | st.battery_pct);
    if (name24_o && wasm_runtime_validate_app_addr(inst, name24_o, 24)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, name24_o), st.device_name, 24);
    }
    if (nick24_o && wasm_runtime_validate_app_addr(inst, nick24_o, 24)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, nick24_o), st.slot_nick, 24);
    }
    return static_cast<int32_t>(st.state);
}

static int32_t host_cu_refresh(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_chameleon_refresh_info() ? 1 : 0;
}

static int32_t host_cu_set_slot(wasm_exec_env_t exec_env, uint32_t slot) {
    (void)exec_env;
    return ar_chameleon_set_slot(static_cast<uint8_t>(slot)) ? 1 : 0;
}

static int32_t host_cu_set_mode(wasm_exec_env_t exec_env, uint32_t reader_mode) {
    (void)exec_env;
    return ar_chameleon_set_mode(reader_mode != 0) ? 1 : 0;
}

static int32_t host_cu_scan_tag(wasm_exec_env_t exec_env, uint32_t scan_lf,
                                uint32_t uid10_o, uint32_t uid_len_o, uint32_t meta_o) {
    cu_tag_scan_t tag{};
    bool ok = scan_lf ? ar_chameleon_scan_lf(&tag) : ar_chameleon_scan_hf(&tag);
    if (!ok || !tag.found) return 0;

    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (uid10_o && wasm_runtime_validate_app_addr(inst, uid10_o, 10)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, uid10_o), tag.uid, 10);
    }
    write_wasm_u32(inst, uid_len_o, tag.uid_len);
    write_wasm_u32(inst, meta_o,    (static_cast<uint32_t>(tag.atqa) << 8) | tag.sak);
    return 1;
}

// --- stickos_v1::sl_* (StickLink ESP-NOW + Safe Grove UART) ---

static int32_t host_sl_start(wasm_exec_env_t exec_env, uint32_t enable_grove) {
    (void)exec_env;
    return ar_sticklink_start(enable_grove != 0) ? 1 : 0;
}

static void host_sl_stop(wasm_exec_env_t exec_env) {
    (void)exec_env;
    ar_sticklink_stop();
}

static int32_t host_sl_poll_peers(wasm_exec_env_t exec_env, uint32_t idx,
                                  uint32_t name16_o, uint32_t msg32_o, uint32_t meta_o) {
    ar_sticklink_poll_wired();
    sl_peer_t peers[STICKLINK_MAX_PEERS]{};
    int count = ar_sticklink_get_peers(peers, STICKLINK_MAX_PEERS);
    if (idx < static_cast<uint32_t>(count)) {
        const auto& p = peers[idx];
        wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
        if (name16_o && wasm_runtime_validate_app_addr(inst, name16_o, 16)) {
            std::memcpy(wasm_runtime_addr_app_to_native(inst, name16_o), p.name, 16);
        }
        if (msg32_o && wasm_runtime_validate_app_addr(inst, msg32_o, 32)) {
            std::memcpy(wasm_runtime_addr_app_to_native(inst, msg32_o), p.last_msg, 32);
        }
        // meta: [bit 24 = wired][bits 16..23 = battery_pct][bits 0..7 = (uint8_t)rssi]
        uint32_t meta = (p.is_wired ? (1u << 24) : 0u) |
                        (static_cast<uint32_t>(p.battery_pct) << 16) |
                        static_cast<uint8_t>(p.rssi);
        write_wasm_u32(inst, meta_o, meta);
    }
    return count;
}

static int32_t host_sl_send(wasm_exec_env_t exec_env, int32_t peer_idx, uint32_t cmd,
                            uint32_t arg1, uint32_t arg2, uint32_t text_o) {
    const char* txt = nullptr;
    if (text_o) {
        wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
        if (wasm_runtime_validate_app_str_addr(inst, text_o)) {
            txt = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, text_o));
        }
    }
    return ar_sticklink_send_cmd(peer_idx, static_cast<sl_cmd_t>(cmd), arg1, arg2, txt) ? 1 : 0;
}

static int32_t host_sl_toggle_swap(wasm_exec_env_t exec_env) {
    (void)exec_env;
    ar_sticklink_toggle_grove_swap();
    return ar_sticklink_is_grove_swapped() ? 1 : 0;
}

// --- Phase 6: stickos_v1::bus_* & exp_* (Expansion Bus & Hardware Drivers) ---

static int32_t host_bus_scan_all(wasm_exec_env_t exec_env, uint32_t flags_o,
                                 uint32_t bat_pct_o, uint32_t bat_mv_o, uint32_t hat24_o) {
    auto st = ar_bus_scan_all();
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, flags_o, st.flags);
    write_wasm_u32(inst, bat_pct_o, static_cast<uint32_t>(st.battery_pct));
    write_wasm_u32(inst, bat_mv_o, static_cast<uint32_t>(st.battery_mv));
    if (hat24_o && wasm_runtime_validate_app_addr(inst, hat24_o, 24)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, hat24_o), st.hat_id_str, 24);
    }
    return st.i2c_count;
}

static int32_t host_bus_i2c_get(wasm_exec_env_t exec_env, uint32_t idx,
                                uint32_t addr_o, uint32_t whoami_o, uint32_t name28_o) {
    bus_i2c_dev_t devs[BUS_MAX_I2C_DEVICES]{};
    int cnt = ar_bus_get_cached_i2c(devs, BUS_MAX_I2C_DEVICES);
    if (idx >= static_cast<uint32_t>(cnt)) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, addr_o, devs[idx].addr);
    write_wasm_u32(inst, whoami_o, devs[idx].whoami);
    if (name28_o && wasm_runtime_validate_app_addr(inst, name28_o, 28)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, name28_o), devs[idx].name, 28);
    }
    return 1;
}

static int32_t host_bus_i2c_read(wasm_exec_env_t exec_env, uint32_t addr, uint32_t reg,
                                 uint32_t rx_o, uint32_t rx_len) {
    if (rx_len == 0 || rx_len > 64) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, rx_o, rx_len)) return 0;
    auto* rx = static_cast<uint8_t*>(wasm_runtime_addr_app_to_native(inst, rx_o));
    return ar_bus_i2c_read_reg(static_cast<uint8_t>(addr), static_cast<uint8_t>(reg), rx, rx_len, 100000) ? 1 : 0;
}

static int32_t host_bus_i2c_xfer(wasm_exec_env_t exec_env, uint32_t addr,
                                 uint32_t tx_o, uint32_t tx_len,
                                 uint32_t rx_o, uint32_t rx_len) {
    if (tx_len > 64 || rx_len > 64) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    const uint8_t* tx = nullptr;
    uint8_t* rx = nullptr;
    if (tx_o && tx_len > 0) {
        if (!wasm_runtime_validate_app_addr(inst, tx_o, tx_len)) return 0;
        tx = static_cast<const uint8_t*>(wasm_runtime_addr_app_to_native(inst, tx_o));
    }
    if (rx_o && rx_len > 0) {
        if (!wasm_runtime_validate_app_addr(inst, rx_o, rx_len)) return 0;
        rx = static_cast<uint8_t*>(wasm_runtime_addr_app_to_native(inst, rx_o));
    }
    return ar_bus_i2c_xfer(static_cast<uint8_t>(addr), tx, tx_len, rx, rx_len, 100000) ? 1 : 0;
}

static int32_t host_bus_spi_xfer(wasm_exec_env_t exec_env, uint32_t cs_slot, uint32_t freq_hz,
                                 uint32_t tx_o, uint32_t rx_o, uint32_t len) {
    if (len == 0 || len > 128) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    const uint8_t* tx = nullptr;
    uint8_t* rx = nullptr;
    if (tx_o) {
        if (!wasm_runtime_validate_app_addr(inst, tx_o, len)) return 0;
        tx = static_cast<const uint8_t*>(wasm_runtime_addr_app_to_native(inst, tx_o));
    }
    if (rx_o) {
        if (!wasm_runtime_validate_app_addr(inst, rx_o, len)) return 0;
        rx = static_cast<uint8_t*>(wasm_runtime_addr_app_to_native(inst, rx_o));
    }
    return ar_bus_spi_xfer(static_cast<uint8_t>(cs_slot), freq_hz ? freq_hz : 2000000, 0, tx, rx, len) ? 1 : 0;
}

static int32_t host_net_ap_share_start(wasm_exec_env_t exec_env, uint32_t ssid_o) {
    const char* ssid = "StickOS-Share";
    if (ssid_o) {
        wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
        if (wasm_runtime_validate_app_str_addr(inst, ssid_o)) {
            ssid = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, ssid_o));
        }
    }
    return ar_net_ap_share_start(ssid) ? 1 : 0;
}

static uint32_t host_net_ap_share_reqs(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_net_ap_share_get_reqs();
}

static int32_t host_bus_rail_ext5v(wasm_exec_env_t exec_env, uint32_t enable) {
    (void)exec_env;
    return ar_bus_set_ext_5v(enable != 0);
}

static int32_t host_exp_cc1101_probe(wasm_exec_env_t exec_env, uint32_t ver_o) {
    auto info = ar_exp_cc1101_probe();
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, ver_o, (static_cast<uint32_t>(info.partnum) << 8) | info.version);
    return info.present ? 1 : 0;
}

static int32_t host_exp_cc1101_sweep(wasm_exec_env_t exec_env, uint32_t band_idx,
                                     uint32_t bins32_o, uint32_t peak_khz_o, uint32_t peak_dbm_o) {
    auto sw = ar_exp_cc1101_sweep(static_cast<uint8_t>(band_idx));
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, peak_khz_o, sw.peak_khz);
    write_wasm_u32(inst, peak_dbm_o, static_cast<uint32_t>(sw.peak_dbm));
    if (sw.ok && bins32_o && wasm_runtime_validate_app_addr(inst, bins32_o, 32)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, bins32_o), sw.bins_dbm, 32);
    }
    return sw.ok ? 1 : 0;
}

static int32_t host_exp_cc1101_capture(wasm_exec_env_t exec_env, uint32_t band_idx,
                                       uint32_t out_us_o, uint32_t max_edges, uint32_t timeout_ms) {
    if (max_edges == 0 || max_edges > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, out_us_o, max_edges * 2)) return 0;
    auto* out = static_cast<uint16_t*>(wasm_runtime_addr_app_to_native(inst, out_us_o));
    return ar_exp_cc1101_capture_ook(static_cast<uint8_t>(band_idx), out,
                                     static_cast<int>(max_edges), timeout_ms);
}

static int32_t host_exp_pn532_probe(wasm_exec_env_t exec_env, uint32_t fw_packed_o) {
    auto fw = ar_exp_pn532_probe();
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    uint32_t packed = (static_cast<uint32_t>(fw.ic) << 24) |
                      (static_cast<uint32_t>(fw.ver) << 16) |
                      (static_cast<uint32_t>(fw.rev) << 8) | fw.support;
    write_wasm_u32(inst, fw_packed_o, packed);
    return fw.present ? 1 : 0;
}

static int32_t host_exp_pn532_poll(wasm_exec_env_t exec_env, uint32_t uid10_o,
                                   uint32_t len_o, uint32_t meta_o) {
    auto tag = ar_exp_pn532_poll_iso14443a();
    if (!tag.found) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (uid10_o && wasm_runtime_validate_app_addr(inst, uid10_o, 10)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, uid10_o), tag.uid, 10);
    }
    write_wasm_u32(inst, len_o, tag.uid_len);
    write_wasm_u32(inst, meta_o, (static_cast<uint32_t>(tag.atqa) << 8) | tag.sak);
    return 1;
}

static int32_t host_exp_lora_gps_start(wasm_exec_env_t exec_env, uint32_t baud, uint32_t mhz) {
    (void)exec_env;
    return ar_exp_lora_gps_start(baud ? baud : 9600, mhz ? mhz : 868) ? 1 : 0;
}

static void host_exp_lora_gps_stop(wasm_exec_env_t exec_env) {
    (void)exec_env;
    ar_exp_lora_gps_stop();
}

static int32_t host_exp_lora_gps_poll(wasm_exec_env_t exec_env, uint32_t gps_f4_o,
                                      uint32_t gps_u32_o, uint32_t lora_u32_o, uint32_t rx32_o) {
    exp_gps_fix_t gps{};
    exp_lora_state_t lora{};
    ar_exp_lora_gps_poll(&gps, &lora);
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);

    // gps_f4: [lat_deg, lon_deg, alt_m, speed_kmh]
    if (gps_f4_o && wasm_runtime_validate_app_addr(inst, gps_f4_o, 16)) {
        float vals[4] = {gps.lat_deg, gps.lon_deg, gps.alt_m, gps.speed_kmh};
        std::memcpy(wasm_runtime_addr_app_to_native(inst, gps_f4_o), vals, 16);
    }
    // gps_u32: [bit0=uart_active, bit1=has_fix, bits8..15=sats, bits16..31=nmea_lines&0xFFFF]
    uint32_t gflags = (gps.uart_active ? 1u : 0u) |
                      (gps.has_fix ? 2u : 0u) |
                      (static_cast<uint32_t>(gps.sats) << 8) |
                      ((gps.nmea_lines & 0xFFFFu) << 16);
    write_wasm_u32(inst, gps_u32_o, gflags);

    // lora_u32: [bit0=present, bits8..15=tx_cnt&0xFF, bits16..23=rx_cnt&0xFF, bits24..31=(uint8_t)rssi]
    uint32_t lflags = (lora.present ? 1u : 0u) |
                      ((lora.tx_count & 0xFFu) << 8) |
                      ((lora.rx_count & 0xFFu) << 16) |
                      (static_cast<uint32_t>(static_cast<uint8_t>(lora.last_rssi)) << 24);
    write_wasm_u32(inst, lora_u32_o, lflags);

    if (rx32_o && wasm_runtime_validate_app_addr(inst, rx32_o, 32)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, rx32_o), lora.last_rx, 32);
    }
    return (gps.has_fix ? 2 : 0) | (lora.present ? 1 : 0);
}

static int32_t host_exp_lora_send(wasm_exec_env_t exec_env, uint32_t text_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, text_o)) return 0;
    const char* txt = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, text_o));
    return ar_exp_lora_send(txt) ? 1 : 0;
}

static int32_t host_exp_mlx_probe(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_exp_mlx_probe() ? 1 : 0;
}

static int32_t host_exp_mlx_read(wasm_exec_env_t exec_env, uint32_t temps768_o,
                                 uint32_t stats4_i16_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, temps768_o, MLX_PIXELS * 2)) return 0;
    auto* dst = static_cast<int16_t*>(wasm_runtime_addr_app_to_native(inst, temps768_o));
    auto res = ar_exp_mlx_read_frame(dst);
    if (!res.ok) return 0;
    if (stats4_i16_o && wasm_runtime_validate_app_addr(inst, stats4_i16_o, 8)) {
        int16_t s4[4] = {res.min_c10, res.max_c10, res.center_c10, res.amb_c10};
        std::memcpy(wasm_runtime_addr_app_to_native(inst, stats4_i16_o), s4, 8);
    }
    return 1;
}

// --- Phase 9: stickos_v1::net_* & crypto_* ---

static void host_net_stop(wasm_exec_env_t exec_env) {
    (void)exec_env;
    ar_net_stop();
}

static int32_t host_net_wifi_scan(wasm_exec_env_t exec_env, uint32_t max_aps) {
    (void)exec_env;
    return ar_net_wifi_scan(static_cast<int>(max_aps ? max_aps : NET_MAX_APS));
}

static int32_t host_net_wifi_get_ap(wasm_exec_env_t exec_env, uint32_t idx,
                                    uint32_t ssid24_o, uint32_t meta_o) {
    net_ap_t ap{};
    if (!ar_net_wifi_get_ap(static_cast<int>(idx), &ap)) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (ssid24_o && wasm_runtime_validate_app_addr(inst, ssid24_o, 24)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, ssid24_o), ap.ssid, 24);
    }
    uint32_t meta = (static_cast<uint32_t>(ap.channel) << 16) |
                    (static_cast<uint32_t>(ap.authmode) << 8) |
                    static_cast<uint8_t>(ap.rssi);
    write_wasm_u32(inst, meta_o, meta);
    return 1;
}

static int32_t host_net_wifi_connect(wasm_exec_env_t exec_env, uint32_t ssid_o, uint32_t pass_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, ssid_o)) return 0;
    const char* ssid = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, ssid_o));
    const char* pass = "";
    if (pass_o && wasm_runtime_validate_app_str_addr(inst, pass_o)) {
        pass = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, pass_o));
    }
    return ar_net_wifi_connect(ssid, pass, 9000) ? 1 : 0;
}

static int32_t host_net_wifi_status(wasm_exec_env_t exec_env, uint32_t ip16_o) {
    char ip[16]{};
    bool ok = ar_net_wifi_is_connected(ip);
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (ip16_o && wasm_runtime_validate_app_addr(inst, ip16_o, 16)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, ip16_o), ip, 16);
    }
    return ok ? 1 : 0;
}

static int32_t host_net_http_req(wasm_exec_env_t exec_env, uint32_t is_post,
                                 uint32_t url_o, uint32_t body_o,
                                 uint32_t resp_o, uint32_t resp_max) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, url_o)) return -1;
    const char* url = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, url_o));
    const char* body = nullptr;
    if (body_o && wasm_runtime_validate_app_str_addr(inst, body_o)) {
        body = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, body_o));
    }
    char* resp = nullptr;
    if (resp_o && resp_max > 0 && wasm_runtime_validate_app_addr(inst, resp_o, resp_max)) {
        resp = static_cast<char*>(wasm_runtime_addr_app_to_native(inst, resp_o));
    }
    return ar_net_http_req(is_post != 0, url, body, resp, resp ? resp_max : 0);
}

static int32_t host_net_wol(wasm_exec_env_t exec_env, uint32_t mac_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, mac_o)) return 0;
    const char* mac = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, mac_o));
    return ar_net_wol(mac) ? 1 : 0;
}

static int32_t host_net_tcp_probe(wasm_exec_env_t exec_env, uint32_t ip_o, uint32_t port) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, ip_o)) return 0;
    const char* ip = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, ip_o));
    return ar_net_tcp_probe(ip, static_cast<uint16_t>(port), 650);
}

static int32_t host_net_ble_scan_start(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_net_ble_scan_start() ? 1 : 0;
}

static int32_t host_net_ble_get_dev(wasm_exec_env_t exec_env, uint32_t idx,
                                    uint32_t name20_o, uint32_t mac18_o, uint32_t meta_o) {
    int cnt = ar_net_ble_get_count();
    net_ble_dev_t dev{};
    if (ar_net_ble_get_dev(static_cast<int>(idx), &dev)) {
        wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
        if (name20_o && wasm_runtime_validate_app_addr(inst, name20_o, 20)) {
            std::memcpy(wasm_runtime_addr_app_to_native(inst, name20_o), dev.name, 20);
        }
        if (mac18_o && wasm_runtime_validate_app_addr(inst, mac18_o, 18)) {
            std::memcpy(wasm_runtime_addr_app_to_native(inst, mac18_o), dev.mac_str, 18);
        }
        uint32_t meta = (static_cast<uint32_t>(dev.tag_type) << 8) | static_cast<uint8_t>(dev.rssi);
        write_wasm_u32(inst, meta_o, meta);
    }
    return cnt;
}

static int32_t host_net_ble_hid_start(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_net_ble_hid_start() ? 1 : 0;
}

static int32_t host_net_ble_hid_connected(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_net_ble_hid_is_connected() ? 1 : 0;
}

static int32_t host_net_ble_hid_send(wasm_exec_env_t exec_env, uint32_t page, uint32_t code) {
    (void)exec_env;
    return ar_net_ble_hid_send(static_cast<uint8_t>(page), static_cast<uint16_t>(code)) ? 1 : 0;
}

static int32_t host_crypto_totp(wasm_exec_env_t exec_env, uint32_t sec_o, uint32_t epoch_sec) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, sec_o)) return -1;
    const char* sec = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, sec_o));
    return ar_net_totp_calc(sec, static_cast<uint64_t>(epoch_sec));
}

static uint32_t host_sys_trng(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_net_trng();
}

// --- Phase 10: stickos_v1::hw_* (Hardware Bench Tools) ---

static int32_t host_hw_adc_mv(wasm_exec_env_t exec_env, uint32_t gpio) {
    (void)exec_env;
    return ar_bench_adc_mv(static_cast<uint8_t>(gpio));
}

static int32_t host_hw_adc_burst(wasm_exec_env_t exec_env, uint32_t gpio,
                                 uint32_t out_mv_o, uint32_t count, uint32_t delay_us) {
    if (count == 0 || count > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, out_mv_o, count * 2)) return 0;
    auto* dst = static_cast<uint16_t*>(wasm_runtime_addr_app_to_native(inst, out_mv_o));
    return ar_bench_adc_burst(static_cast<uint8_t>(gpio), dst, static_cast<int>(count), delay_us);
}

static int32_t host_hw_pwm_set(wasm_exec_env_t exec_env, uint32_t gpio,
                               uint32_t freq_hz, uint32_t duty_permille) {
    (void)exec_env;
    return ar_bench_pwm_set(static_cast<uint8_t>(gpio), freq_hz, duty_permille) ? 1 : 0;
}

static uint32_t host_hw_freq_measure(wasm_exec_env_t exec_env, uint32_t gpio,
                                     uint32_t window_ms, uint32_t duty_pct_o) {
    uint32_t duty = 0;
    uint32_t hz = ar_bench_freq_measure(static_cast<uint8_t>(gpio), window_ms, &duty);
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, duty_pct_o, duty);
    return hz;
}

static int32_t host_hw_ws2812_send(wasm_exec_env_t exec_env, uint32_t gpio,
                                   uint32_t rgb_o, uint32_t num_leds) {
    if (num_leds == 0 || num_leds > 64) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, rgb_o, num_leds * 3)) return 0;
    const auto* rgb = static_cast<const uint8_t*>(wasm_runtime_addr_app_to_native(inst, rgb_o));
    return ar_bench_ws2812_send(static_cast<uint8_t>(gpio), rgb, num_leds) ? 1 : 0;
}

static int32_t host_hw_uart_open(wasm_exec_env_t exec_env, uint32_t baud) {
    (void)exec_env;
    return ar_bench_uart_open(baud) ? 1 : 0;
}

static int32_t host_hw_uart_read(wasm_exec_env_t exec_env, uint32_t buf_o, uint32_t max_len) {
    if (max_len == 0 || max_len > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, buf_o, max_len)) return 0;
    auto* dst = static_cast<uint8_t*>(wasm_runtime_addr_app_to_native(inst, buf_o));
    return ar_bench_uart_read(dst, max_len);
}

static int32_t host_hw_uart_write(wasm_exec_env_t exec_env, uint32_t buf_o, uint32_t len) {
    if (len == 0 || len > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, buf_o, len)) return 0;
    const auto* src = static_cast<const uint8_t*>(wasm_runtime_addr_app_to_native(inst, buf_o));
    return ar_bench_uart_write(src, len);
}

static void host_hw_uart_close(wasm_exec_env_t exec_env) {
    (void)exec_env;
    ar_bench_uart_close();
}

static int32_t host_hw_spiflash_read(wasm_exec_env_t exec_env, uint32_t jedec3_o,
                                     uint32_t addr, uint32_t out_o, uint32_t len) {
    if (len > 128) len = 128;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    uint8_t j3[3]{};
    uint8_t* dst = nullptr;
    if (out_o && len > 0 && wasm_runtime_validate_app_addr(inst, out_o, len)) {
        dst = static_cast<uint8_t*>(wasm_runtime_addr_app_to_native(inst, out_o));
    }
    bool ok = ar_bench_spiflash_read(j3, addr, dst, dst ? len : 0);
    if (jedec3_o && wasm_runtime_validate_app_addr(inst, jedec3_o, 3)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, jedec3_o), j3, 3);
    }
    return ok ? 1 : 0;
}

// --- StickOS v2.1: WAV Recorder, Chameleon Raw, Wi-Fi PCAP, BLE-MIDI, BLE Bridge, BLE GATT ---

static int32_t host_audio_wav_start(wasm_exec_env_t exec_env, uint32_t app_o, uint32_t fn_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, app_o) ||
        !wasm_runtime_validate_app_str_addr(inst, fn_o)) return 0;
    const char* aid = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, app_o));
    const char* fn  = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, fn_o));
    return ar_audio_wav_start(aid, fn) ? 1 : 0;
}

static int32_t host_audio_wav_pump(wasm_exec_env_t exec_env, uint32_t rms_o) {
    uint16_t rms = 0;
    int32_t total = ar_audio_wav_pump(&rms);
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    write_wasm_u32(inst, rms_o, rms);
    return total;
}

static uint32_t host_audio_wav_stop(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_audio_wav_stop();
}

static int32_t host_cu_raw_cmd(wasm_exec_env_t exec_env, uint32_t cmd_id,
                               uint32_t tx_o, uint32_t tx_len,
                               uint32_t rx_o, uint32_t rx_max, uint32_t status_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (tx_len > 256) tx_len = 256;
    if (rx_max > 256) rx_max = 256;
    const uint8_t* tx = nullptr;
    uint8_t* rx = nullptr;
    if (tx_o && tx_len > 0 && wasm_runtime_validate_app_addr(inst, tx_o, tx_len)) {
        tx = static_cast<const uint8_t*>(wasm_runtime_addr_app_to_native(inst, tx_o));
    }
    if (rx_o && rx_max > 0 && wasm_runtime_validate_app_addr(inst, rx_o, rx_max)) {
        rx = static_cast<uint8_t*>(wasm_runtime_addr_app_to_native(inst, rx_o));
    }
    uint16_t st = 0xFFFF;
    int32_t r = ar_chameleon_raw_cmd(static_cast<uint16_t>(cmd_id), tx,
                                     static_cast<uint16_t>(tx ? tx_len : 0),
                                     rx, static_cast<uint16_t>(rx ? rx_max : 0), &st);
    write_wasm_u32(inst, status_o, st);
    return r;
}

static int32_t host_net_pcap_start(wasm_exec_env_t exec_env, uint32_t ch, uint32_t save_file) {
    (void)exec_env;
    return ar_net_pcap_start(static_cast<uint8_t>(ch), save_file != 0) ? 1 : 0;
}

static void host_net_pcap_set_ch(wasm_exec_env_t exec_env, uint32_t ch) {
    (void)exec_env;
    ar_net_pcap_set_channel(static_cast<uint8_t>(ch));
}

static int32_t host_net_pcap_poll(wasm_exec_env_t exec_env, uint32_t out5_o) {
    uint32_t stats[5]{};
    if (!ar_net_pcap_poll(stats)) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (out5_o && wasm_runtime_validate_app_addr(inst, out5_o, 20)) {
        std::memcpy(wasm_runtime_addr_app_to_native(inst, out5_o), stats, 20);
    }
    return 1;
}

static int32_t host_net_ble_midi_start(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_net_ble_midi_start() ? 1 : 0;
}

static int32_t host_net_ble_midi_conn(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_net_ble_midi_is_connected() ? 1 : 0;
}

static int32_t host_net_ble_midi_send(wasm_exec_env_t exec_env, uint32_t st, uint32_t d1, uint32_t d2) {
    (void)exec_env;
    return ar_net_ble_midi_send(static_cast<uint8_t>(st), static_cast<uint8_t>(d1),
                                static_cast<uint8_t>(d2)) ? 1 : 0;
}

static int32_t host_net_ble_bridge_start(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_net_ble_bridge_start() ? 1 : 0;
}

static int32_t host_net_ble_bridge_conn(wasm_exec_env_t exec_env) {
    (void)exec_env;
    return ar_net_ble_bridge_is_connected() ? 1 : 0;
}

static int32_t host_net_ble_bridge_poll(wasm_exec_env_t exec_env, uint32_t buf_o, uint32_t max_len) {
    if (max_len < 2 || max_len > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, buf_o, max_len)) return 0;
    char* dst = static_cast<char*>(wasm_runtime_addr_app_to_native(inst, buf_o));
    return ar_net_ble_bridge_poll(dst, max_len);
}

static int32_t host_net_ble_gatt_conn(wasm_exec_env_t exec_env, uint32_t mac_o) {
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_str_addr(inst, mac_o)) return 0;
    const char* mac = static_cast<const char*>(wasm_runtime_addr_app_to_native(inst, mac_o));
    return ar_net_ble_gatt_connect(mac) ? 1 : 0;
}

static int32_t host_net_ble_gatt_info(wasm_exec_env_t exec_env, uint32_t buf_o, uint32_t max_len) {
    if (max_len < 2 || max_len > 256) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, buf_o, max_len)) return 0;
    char* dst = static_cast<char*>(wasm_runtime_addr_app_to_native(inst, buf_o));
    return ar_net_ble_gatt_info(dst, max_len);
}

static int32_t host_net_ble_gatt_write(wasm_exec_env_t exec_env, uint32_t buf_o, uint32_t len) {
    if (len == 0 || len > 128) return 0;
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(exec_env);
    if (!wasm_runtime_validate_app_addr(inst, buf_o, len)) return 0;
    const uint8_t* src = static_cast<const uint8_t*>(wasm_runtime_addr_app_to_native(inst, buf_o));
    return ar_net_ble_gatt_write(src, len) ? 1 : 0;
}

static NativeSymbol s_stickos_v1_natives[] = {
    {"gfx_fb_ptr",         reinterpret_cast<void*>(host_gfx_fb_ptr),         "()i",       nullptr},
    {"gfx_present",        reinterpret_cast<void*>(host_gfx_present),        "()",        nullptr},
    {"gfx_rect",           reinterpret_cast<void*>(host_gfx_rect),           "(iiiii)",   nullptr},
    {"gfx_text",           reinterpret_cast<void*>(host_gfx_text),           "(iiiii)",   nullptr},
    {"gfx_text_scaled",    reinterpret_cast<void*>(host_gfx_text_scaled),    "(iiiiii)",  nullptr},
    {"gfx_round_rect",     reinterpret_cast<void*>(host_gfx_round_rect),     "(iiiiii)",  nullptr},
    {"gfx_line",           reinterpret_cast<void*>(host_gfx_line),           "(iiiii)",   nullptr},
    {"input_poll",         reinterpret_cast<void*>(host_input_poll),         "()i",       nullptr},
    {"input_imu_read",     reinterpret_cast<void*>(host_input_imu_read),     "(iiiiii)",  nullptr},
    {"sys_millis",         reinterpret_cast<void*>(host_sys_millis),         "()i",       nullptr},
    {"sys_battery_pct",    reinterpret_cast<void*>(host_sys_battery_pct),    "()i",       nullptr},
    {"sys_yield",          reinterpret_cast<void*>(host_sys_yield),          "()i",       nullptr},
    {"sys_log",            reinterpret_cast<void*>(host_sys_log),            "(i)",       nullptr},
    {"vfs_open",           reinterpret_cast<void*>(host_vfs_open),           "(ii)i",     nullptr},
    {"vfs_read",           reinterpret_cast<void*>(host_vfs_read),           "(iii)i",    nullptr},
    {"vfs_write",          reinterpret_cast<void*>(host_vfs_write),          "(iii)i",    nullptr},
    {"vfs_close",          reinterpret_cast<void*>(host_vfs_close),          "(i)i",      nullptr},
    {"vfs_list",           reinterpret_cast<void*>(host_vfs_list),           "(ii)i",     nullptr},
    {"vfs_has_sd",         reinterpret_cast<void*>(host_vfs_has_sd),         "()i",       nullptr},
    {"ir_rx_start",        reinterpret_cast<void*>(host_ir_rx_start),        "()i",       nullptr},
    {"ir_rx_stop",         reinterpret_cast<void*>(host_ir_rx_stop),         "()",        nullptr},
    {"ir_rx_poll",         reinterpret_cast<void*>(host_ir_rx_poll),         "(iiiii)i",  nullptr},
    {"ir_rx_copy_raw",     reinterpret_cast<void*>(host_ir_rx_copy_raw),     "(ii)i",     nullptr},
    {"ir_tx_nec",          reinterpret_cast<void*>(host_ir_tx_nec),          "(ii)i",     nullptr},
    {"ir_tx_raw",          reinterpret_cast<void*>(host_ir_tx_raw),          "(ii)i",     nullptr},
    {"audio_mic_start",    reinterpret_cast<void*>(host_audio_mic_start),    "()i",       nullptr},
    {"audio_mic_stop",     reinterpret_cast<void*>(host_audio_mic_stop),     "()",        nullptr},
    {"audio_fft_read",     reinterpret_cast<void*>(host_audio_fft_read),     "(iii)i",    nullptr},
    {"audio_pitch_read",   reinterpret_cast<void*>(host_audio_pitch_read),   "(iiii)i",   nullptr},
    {"audio_cadence_poll", reinterpret_cast<void*>(host_audio_cadence_poll), "(iii)i",    nullptr},
    {"audio_tone",         reinterpret_cast<void*>(host_audio_tone),         "(ii)",      nullptr},
    {"logic_live_mask",    reinterpret_cast<void*>(host_logic_live_mask),    "()i",       nullptr},
    {"logic_capture",      reinterpret_cast<void*>(host_logic_capture),      "(iiiiii)i", nullptr},
    {"usb_set_mode",       reinterpret_cast<void*>(host_usb_set_mode),       "(i)i",      nullptr},
    {"usb_is_mounted",     reinterpret_cast<void*>(host_usb_is_mounted),     "()i",       nullptr},
    {"usb_hid_key",        reinterpret_cast<void*>(host_usb_hid_key),        "(ii)i",     nullptr},
    {"usb_hid_type",       reinterpret_cast<void*>(host_usb_hid_type),       "(i)i",      nullptr},
    {"cu_start",           reinterpret_cast<void*>(host_cu_start),           "()i",       nullptr},
    {"cu_stop",            reinterpret_cast<void*>(host_cu_stop),            "()",        nullptr},
    {"cu_get_status",      reinterpret_cast<void*>(host_cu_get_status),      "(iiiiii)i", nullptr},
    {"cu_refresh",         reinterpret_cast<void*>(host_cu_refresh),         "()i",       nullptr},
    {"cu_set_slot",        reinterpret_cast<void*>(host_cu_set_slot),        "(i)i",      nullptr},
    {"cu_set_mode",        reinterpret_cast<void*>(host_cu_set_mode),        "(i)i",      nullptr},
    {"cu_scan_tag",        reinterpret_cast<void*>(host_cu_scan_tag),        "(iiii)i",   nullptr},
    {"sl_start",           reinterpret_cast<void*>(host_sl_start),           "(i)i",      nullptr},
    {"sl_stop",            reinterpret_cast<void*>(host_sl_stop),            "()",        nullptr},
    {"sl_poll_peers",      reinterpret_cast<void*>(host_sl_poll_peers),      "(iiii)i",   nullptr},
    {"sl_send",            reinterpret_cast<void*>(host_sl_send),            "(iiiii)i",  nullptr},
    {"sl_toggle_swap",     reinterpret_cast<void*>(host_sl_toggle_swap),     "()i",       nullptr},
    {"bus_scan_all",       reinterpret_cast<void*>(host_bus_scan_all),       "(iiii)i",   nullptr},
    {"bus_i2c_get",        reinterpret_cast<void*>(host_bus_i2c_get),        "(iiii)i",   nullptr},
    {"bus_i2c_read",       reinterpret_cast<void*>(host_bus_i2c_read),       "(iiii)i",   nullptr},
    {"bus_i2c_xfer",       reinterpret_cast<void*>(host_bus_i2c_xfer),       "(iiiii)i",  nullptr},
    {"bus_spi_xfer",       reinterpret_cast<void*>(host_bus_spi_xfer),       "(iiiii)i",  nullptr},
    {"bus_rail_ext5v",     reinterpret_cast<void*>(host_bus_rail_ext5v),     "(i)i",      nullptr},
    {"exp_cc1101_probe",   reinterpret_cast<void*>(host_exp_cc1101_probe),   "(i)i",      nullptr},
    {"exp_cc1101_sweep",   reinterpret_cast<void*>(host_exp_cc1101_sweep),   "(iiii)i",   nullptr},
    {"exp_cc1101_capture", reinterpret_cast<void*>(host_exp_cc1101_capture), "(iiii)i",   nullptr},
    {"exp_pn532_probe",    reinterpret_cast<void*>(host_exp_pn532_probe),    "(i)i",      nullptr},
    {"exp_pn532_poll",     reinterpret_cast<void*>(host_exp_pn532_poll),     "(iii)i",    nullptr},
    {"exp_lora_gps_start", reinterpret_cast<void*>(host_exp_lora_gps_start), "(ii)i",     nullptr},
    {"exp_lora_gps_stop",  reinterpret_cast<void*>(host_exp_lora_gps_stop),  "()",        nullptr},
    {"exp_lora_gps_poll",  reinterpret_cast<void*>(host_exp_lora_gps_poll),  "(iiii)i",   nullptr},
    {"exp_lora_send",      reinterpret_cast<void*>(host_exp_lora_send),      "(i)i",      nullptr},
    {"exp_mlx_probe",      reinterpret_cast<void*>(host_exp_mlx_probe),      "()i",       nullptr},
    {"exp_mlx_read",       reinterpret_cast<void*>(host_exp_mlx_read),       "(ii)i",     nullptr},
    {"net_stop",           reinterpret_cast<void*>(host_net_stop),           "()",        nullptr},
    {"net_wifi_scan",      reinterpret_cast<void*>(host_net_wifi_scan),      "(i)i",      nullptr},
    {"net_wifi_get_ap",    reinterpret_cast<void*>(host_net_wifi_get_ap),    "(iii)i",    nullptr},
    {"net_wifi_connect",   reinterpret_cast<void*>(host_net_wifi_connect),   "(ii)i",     nullptr},
    {"net_wifi_status",    reinterpret_cast<void*>(host_net_wifi_status),    "(i)i",      nullptr},
    {"net_http_req",       reinterpret_cast<void*>(host_net_http_req),       "(iiiii)i",  nullptr},
    {"net_wol",            reinterpret_cast<void*>(host_net_wol),            "(i)i",      nullptr},
    {"net_tcp_probe",      reinterpret_cast<void*>(host_net_tcp_probe),      "(ii)i",     nullptr},
    {"net_ble_scan_start", reinterpret_cast<void*>(host_net_ble_scan_start), "()i",       nullptr},
    {"net_ble_get_dev",    reinterpret_cast<void*>(host_net_ble_get_dev),    "(iiii)i",   nullptr},
    {"net_ble_hid_start",  reinterpret_cast<void*>(host_net_ble_hid_start),  "()i",       nullptr},
    {"net_ble_hid_conn",   reinterpret_cast<void*>(host_net_ble_hid_connected),"()i",     nullptr},
    {"net_ble_hid_send",   reinterpret_cast<void*>(host_net_ble_hid_send),   "(ii)i",     nullptr},
    {"crypto_totp",        reinterpret_cast<void*>(host_crypto_totp),        "(ii)i",     nullptr},
    {"sys_trng",           reinterpret_cast<void*>(host_sys_trng),           "()i",       nullptr},
    {"hw_adc_mv",          reinterpret_cast<void*>(host_hw_adc_mv),          "(i)i",      nullptr},
    {"hw_adc_burst",       reinterpret_cast<void*>(host_hw_adc_burst),       "(iiii)i",   nullptr},
    {"hw_pwm_set",         reinterpret_cast<void*>(host_hw_pwm_set),         "(iii)i",    nullptr},
    {"hw_freq_measure",    reinterpret_cast<void*>(host_hw_freq_measure),    "(iii)i",    nullptr},
    {"hw_ws2812_send",     reinterpret_cast<void*>(host_hw_ws2812_send),     "(iii)i",    nullptr},
    {"hw_uart_open",       reinterpret_cast<void*>(host_hw_uart_open),       "(i)i",      nullptr},
    {"hw_uart_read",       reinterpret_cast<void*>(host_hw_uart_read),       "(ii)i",     nullptr},
    {"hw_uart_write",      reinterpret_cast<void*>(host_hw_uart_write),      "(ii)i",     nullptr},
    {"hw_uart_close",      reinterpret_cast<void*>(host_hw_uart_close),      "()",        nullptr},
    {"hw_spiflash_read",   reinterpret_cast<void*>(host_hw_spiflash_read),   "(iiii)i",   nullptr},
    {"net_ap_share_start", reinterpret_cast<void*>(host_net_ap_share_start), "(i)i",      nullptr},
    {"net_ap_share_reqs",  reinterpret_cast<void*>(host_net_ap_share_reqs),  "()i",       nullptr},
    {"audio_wav_start",    reinterpret_cast<void*>(host_audio_wav_start),    "(ii)i",     nullptr},
    {"audio_wav_pump",     reinterpret_cast<void*>(host_audio_wav_pump),     "(i)i",      nullptr},
    {"audio_wav_stop",     reinterpret_cast<void*>(host_audio_wav_stop),     "()i",       nullptr},
    {"cu_raw_cmd",         reinterpret_cast<void*>(host_cu_raw_cmd),         "(iiiiii)i", nullptr},
    {"net_pcap_start",     reinterpret_cast<void*>(host_net_pcap_start),     "(ii)i",     nullptr},
    {"net_pcap_set_ch",    reinterpret_cast<void*>(host_net_pcap_set_ch),    "(i)",       nullptr},
    {"net_pcap_poll",      reinterpret_cast<void*>(host_net_pcap_poll),      "(i)i",      nullptr},
    {"net_ble_midi_start", reinterpret_cast<void*>(host_net_ble_midi_start), "()i",       nullptr},
    {"net_ble_midi_conn",  reinterpret_cast<void*>(host_net_ble_midi_conn),  "()i",       nullptr},
    {"net_ble_midi_send",  reinterpret_cast<void*>(host_net_ble_midi_send),  "(iii)i",    nullptr},
    {"net_ble_bridge_start",reinterpret_cast<void*>(host_net_ble_bridge_start),"()i",     nullptr},
    {"net_ble_bridge_conn",reinterpret_cast<void*>(host_net_ble_bridge_conn),"()i",       nullptr},
    {"net_ble_bridge_poll",reinterpret_cast<void*>(host_net_ble_bridge_poll),"(ii)i",     nullptr},
    {"net_ble_gatt_conn",  reinterpret_cast<void*>(host_net_ble_gatt_conn),  "(i)i",      nullptr},
    {"net_ble_gatt_info",  reinterpret_cast<void*>(host_net_ble_gatt_info),  "(ii)i",     nullptr},
    {"net_ble_gatt_write", reinterpret_cast<void*>(host_net_ble_gatt_write), "(ii)i",     nullptr},
};

bool stickos_abi_register() {
    bool ok = wasm_runtime_register_natives(
        "stickos_v1",
        s_stickos_v1_natives,
        sizeof(s_stickos_v1_natives) / sizeof(NativeSymbol)
    );
    if (ok) {
        ESP_LOGI(TAG, "Registered stickos_v1 Host ABI (%u functions)",
                 static_cast<unsigned>(sizeof(s_stickos_v1_natives) / sizeof(NativeSymbol)));
    } else {
        ESP_LOGE(TAG, "Failed to register stickos_v1 Host ABI!");
    }
    return ok;
}

} // namespace stickos
