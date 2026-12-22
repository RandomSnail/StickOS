#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <wasm_export.h>

namespace stickos {

constexpr int WASM_SLOT_COUNT     = 2; // Slot 0 = App Slot A (FG), Slot 1 = App Slot B (Suspended)
constexpr int WASM_MAX_OPEN_FILES = 4; // Sandboxed VFS handles per slot

struct wasm_slot_ctx_t {
    bool                 occupied;
    char                 app_str_id[32];
    char                 name[32];
    uint8_t*             wasm_copy;      // Copy of .wasm bytes in PSRAM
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
    uint32_t             frames;
    volatile bool        yield_stop_flag;
};

struct runtime_status_t {
    bool     app_running;
    int      fg_slot;
    char     slot_id[2][32];
    char     slot_name[2][32];
    uint32_t last_swap_us;
    uint32_t last_load_ms;
    bool     was_killed_by_chord;
};

bool             wasm_cartridge_system_init();
bool             wasm_cartridge_launch_vfs(const char* app_id, const char* name, const char* wasm_path);
bool             wasm_cartridge_launch(const char* app_id, const char* name,
                                       const uint8_t* wasm_bytes, size_t wasm_len);
bool             wasm_cartridge_hotswap();
void             wasm_cartridge_pause_to_launcher();
void             wasm_cartridge_unload_if_loaded(const char* app_id);
void             wasm_cartridge_kill_active(); // Safe to call from Core 0 Kill-Chord!
void             wasm_cartridge_run_swap_benchmark(int swaps);

// Copies the active Wasm app's 64.8 KB RGB565 framebuffer if running
bool             wasm_cartridge_snapshot_fb(uint16_t* dst_rgb565);

runtime_status_t wasm_cartridge_get_status();
bool             wasm_cartridge_is_app_running();
bool             wasm_cartridge_consume_kill_event();

} // namespace stickos
