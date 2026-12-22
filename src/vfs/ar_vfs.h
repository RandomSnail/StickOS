#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace stickos {

// Standard StickOS Hat2 SPI MicroSD pins (per AGENTS.md & PLAN.md)
constexpr int PIN_SD_SCK  = 5;
constexpr int PIN_SD_MOSI = 4;
constexpr int PIN_SD_MISO = 6;
constexpr int PIN_SD_CS0  = 7;

enum class app_source_t : uint8_t {
    FLASH = 0,
    SD    = 1
};

struct vfs_app_entry_t {
    char         id[32];
    char         name[32];
    char         profile[24];
    char         wasm_path[96];
    app_source_t source;
    uint32_t     wasm_size;
};

struct vfs_storage_info_t {
    bool     flash_mounted;
    uint32_t flash_total_bytes;
    uint32_t flash_used_bytes;
    bool     sd_mounted;
    bool     sd_msc_locked;
    uint64_t sd_total_bytes;
    uint64_t sd_free_bytes;
};

// Initialize /flash LittleFS, seed default apps if empty or upgraded, and probe Hat2 MicroSD
bool ar_vfs_init();
void ar_vfs_reseed_builtins(bool force_overwrite = true);
bool ar_vfs_write_data_file(const char* app_id, const char* filename, const uint8_t* data, size_t len);

// SD card hot-plug & MSC handoff controls
bool  ar_vfs_has_sd();
bool  ar_vfs_sd_mount();
void  ar_vfs_sd_unmount();
void* ar_vfs_sd_acquire_raw_for_msc();  // Unmounts FatFS, returns sdmmc_card_t* (or nullptr)
void  ar_vfs_sd_release_from_msc();     // Releases raw card & remounts /sd + refreshes /apps/

// Merged /apps/ overlay (/flash/apps + /sd/apps)
void ar_vfs_refresh_apps();
const std::vector<vfs_app_entry_t>& ar_vfs_get_apps();
const vfs_app_entry_t* ar_vfs_find_app(const char* app_id);

// Load a .wasm file directly into 8 MB Octal PSRAM (caller frees with heap_caps_free)
bool ar_vfs_load_file_psram(const char* path, uint8_t** out_buf, size_t* out_len);

// Per-app sandboxed /data/<app_id>/ path resolver (strictly rejects "..")
bool ar_vfs_resolve_sandbox_path(const char* app_id, const char* rel_path,
                                 char* out_path, size_t out_len, bool ensure_dir);
bool ar_vfs_list_sandbox_dir(const char* app_id, char* out_buf, size_t max_len);

// Streaming app installer & removal (used by ar_usb Studio protocol)
bool ar_vfs_upload_begin(bool target_sd, const char* app_id, const char* filename);
bool ar_vfs_upload_chunk(const uint8_t* data, size_t len);
bool ar_vfs_upload_end(bool commit);
bool ar_vfs_delete_app(bool target_sd, const char* app_id);

vfs_storage_info_t ar_vfs_get_info();

} // namespace stickos
