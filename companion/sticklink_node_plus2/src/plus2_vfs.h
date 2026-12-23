#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace plus2 {

struct wasm_app_entry_t {
    char     id[32];
    char     name[32];
    char     wasm_path[96];
    uint32_t wasm_size;
};

struct pack_entry_t {
    char     name[48];
    uint32_t size;
};

struct vfs_info_t {
    bool     mounted;
    uint32_t total_bytes;
    uint32_t used_bytes;
};

bool vfs_init();
vfs_info_t vfs_get_info();

// Modular .wasm cartridges in /flash/apps/<id>/app.wasm
void vfs_refresh_apps();
const std::vector<wasm_app_entry_t>& vfs_get_apps();
const wasm_app_entry_t* vfs_find_app(const char* app_id);
bool vfs_load_file_psram(const char* path, uint8_t** out_buf, size_t* out_len);

// Streaming .wasm installer (used by WebSerial & Wi-Fi Portal)
bool vfs_wasm_upload_begin(const char* app_id, const char* display_name);
bool vfs_wasm_upload_chunk(const uint8_t* data, size_t len);
bool vfs_wasm_upload_end(bool commit);
bool vfs_wasm_delete_app(const char* app_id);

// Per-app sandboxed data storage (/flash/data/<app_id>/)
bool vfs_resolve_sandbox_path(const char* app_id, const char* rel_path,
                              char* out_path, size_t out_len, bool ensure_dir);
bool vfs_list_sandbox_dir(const char* app_id, char* out_buf, size_t max_len);
bool vfs_write_data_file(const char* app_id, const char* filename,
                         const uint8_t* data, size_t len);

// Custom LittleFS Packs (/flash/packs/)
std::vector<pack_entry_t> vfs_list_packs();
bool vfs_write_pack(const char* filename, const uint8_t* data, size_t len);
bool vfs_delete_pack(const char* filename);

} // namespace plus2
