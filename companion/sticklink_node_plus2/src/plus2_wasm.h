#pragma once

#include <cstddef>
#include <cstdint>

namespace plus2 {

constexpr int STICKOS_FB_W     = 240;
constexpr int STICKOS_FB_H     = 135;
constexpr int STICKOS_FB_BYTES = STICKOS_FB_W * STICKOS_FB_H * 2;

// stickos_v1 input_poll() bitmask (identical to M5StickS3)
constexpr uint32_t INPUT_KEY1_DOWN  = (1u << 0);
constexpr uint32_t INPUT_KEY2_DOWN  = (1u << 1);
constexpr uint32_t INPUT_KEY1_CLICK = (1u << 2);
constexpr uint32_t INPUT_KEY2_CLICK = (1u << 3);
constexpr uint32_t INPUT_KEY1_LONG  = (1u << 4);
constexpr uint32_t INPUT_KEY2_LONG  = (1u << 5);

struct wasm_status_t {
    bool     running;
    char     app_id[32];
    char     app_name[32];
    uint32_t load_ms;
    uint32_t psram_free;
    uint32_t psram_total;
    bool     killed_by_chord;
};

bool wasm_system_init();
bool wasm_launch_vfs(const char* app_id, const char* name, const char* wasm_path);
void wasm_stop_active();
void wasm_unload_if_loaded(const char* app_id);
void wasm_kill_active(); // Core 0 Kill-Chord (wasm_runtime_terminate)

bool          wasm_is_running();
bool          wasm_consume_kill_event();
wasm_status_t wasm_get_status();

// Called from Core 0 main loop while a .wasm cartridge is active
void wasm_update_input(uint32_t down_mask, uint32_t event_mask);
void wasm_clear_latched_input();
void wasm_update_imu(float ax, float ay, float az, float gx, float gy, float gz);

} // namespace plus2
