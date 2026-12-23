#include "plus2_vfs.h"
#include "plus2_seed_apps.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <esp_littlefs.h>
#include <esp_log.h>

namespace plus2 {

static const char* TAG        = "plus2_vfs";
static const char* FLASH_BASE = "/flash";

static bool s_mounted = false;
static std::vector<wasm_app_entry_t> s_apps;

static FILE* s_up_file = nullptr;
static char  s_up_tmp[128]{};
static char  s_up_final[128]{};

static bool is_safe_segment(const char* s) {
    if (!s || !s[0] || std::strlen(s) > 40) return false;
    if (std::strstr(s, "..") != nullptr) return false;
    if (s[0] == '.') return false;
    for (const char* p = s; *p; ++p) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    return true;
}

static void ensure_dir(const char* path) {
    struct stat st{};
    if (stat(path, &st) != 0) mkdir(path, 0755);
}

static void extract_json_str(const char* json, const char* key, char* out, size_t out_len) {
    out[0] = '\0';
    char pat[48];
    std::snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = std::strstr(json, pat);
    if (!p) return;
    p += std::strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    if (*p != '"') return;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < out_len) out[i++] = *p++;
    out[i] = '\0';
}

bool vfs_init() {
    esp_vfs_littlefs_conf_t conf{};
    conf.base_path              = FLASH_BASE;
    conf.partition_label        = "storage";
    conf.format_if_mount_failed = true;
    conf.dont_mount             = false;

    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LittleFS mount failed: %s", esp_err_to_name(err));
        return false;
    }
    s_mounted = true;
    ensure_dir("/flash/apps");
    ensure_dir("/flash/data");
    ensure_dir("/flash/packs");

    // One-time first-boot seed of 2 starter .wasm cartridges (user can delete freely)
    struct stat sst{};
    if (stat("/flash/.p2_seeded_v3", &sst) != 0) {
        if (vfs_wasm_upload_begin("snake_arcade", "Snake Arcade")) {
            vfs_wasm_upload_chunk(seed_snake_arcade_wasm, seed_snake_arcade_len);
            vfs_wasm_upload_end(true);
        }
        if (vfs_wasm_upload_begin("pomodoro_timer", "Pomodoro Timer")) {
            vfs_wasm_upload_chunk(seed_pomodoro_timer_wasm, seed_pomodoro_timer_len);
            vfs_wasm_upload_end(true);
        }
        FILE* fm = std::fopen("/flash/.p2_seeded_v3", "wb");
        if (fm) { std::fputs("3.0\n", fm); std::fclose(fm); }
    }

    vfs_refresh_apps();
    return true;
}

vfs_info_t vfs_get_info() {
    vfs_info_t info{};
    info.mounted = s_mounted;
    if (s_mounted) {
        size_t tot = 0, used = 0;
        if (esp_littlefs_info("storage", &tot, &used) == ESP_OK) {
            info.total_bytes = static_cast<uint32_t>(tot);
            info.used_bytes  = static_cast<uint32_t>(used);
        }
    }
    return info;
}

void vfs_refresh_apps() {
    s_apps.clear();
    if (!s_mounted) return;

    DIR* d = opendir("/flash/apps");
    if (!d) return;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.' || !is_safe_segment(e->d_name)) continue;

        char wasm_p[128], man_p[128];
        std::snprintf(wasm_p, sizeof(wasm_p), "/flash/apps/%s/app.wasm", e->d_name);
        std::snprintf(man_p,  sizeof(man_p),  "/flash/apps/%s/manifest.json", e->d_name);

        struct stat st{};
        if (stat(wasm_p, &st) != 0 || st.st_size <= 0) continue;

        wasm_app_entry_t entry{};
        std::snprintf(entry.id,        sizeof(entry.id),        "%s", e->d_name);
        std::snprintf(entry.name,      sizeof(entry.name),      "%s", e->d_name);
        std::snprintf(entry.wasm_path, sizeof(entry.wasm_path), "%s", wasm_p);
        entry.wasm_size = static_cast<uint32_t>(st.st_size);

        FILE* fm = std::fopen(man_p, "rb");
        if (fm) {
            char jbuf[384]{};
            size_t n = std::fread(jbuf, 1, sizeof(jbuf) - 1, fm);
            jbuf[n] = '\0';
            std::fclose(fm);
            char nm[32]{};
            extract_json_str(jbuf, "name", nm, sizeof(nm));
            if (nm[0]) std::snprintf(entry.name, sizeof(entry.name), "%s", nm);
        }
        s_apps.push_back(entry);
    }
    closedir(d);

    std::sort(s_apps.begin(), s_apps.end(), [](const wasm_app_entry_t& a, const wasm_app_entry_t& b) {
        return std::strcmp(a.name, b.name) < 0;
    });
}

const std::vector<wasm_app_entry_t>& vfs_get_apps() { return s_apps; }

const wasm_app_entry_t* vfs_find_app(const char* app_id) {
    if (!app_id || !app_id[0]) return nullptr;
    for (const auto& a : s_apps) {
        if (std::strcmp(a.id, app_id) == 0) return &a;
    }
    return nullptr;
}

bool vfs_load_file_psram(const char* path, uint8_t** out_buf, size_t* out_len) {
    if (!path || !out_buf || !out_len) return false;
    *out_buf = nullptr;
    *out_len = 0;

    struct stat st{};
    if (stat(path, &st) != 0 || st.st_size <= 0 || st.st_size > 256 * 1024) return false;
    size_t sz = static_cast<size_t>(st.st_size);

    uint8_t* buf = static_cast<uint8_t*>(
        heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!buf) {
        buf = static_cast<uint8_t*>(
            heap_caps_malloc(sz, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
        );
    }
    if (!buf) return false;

    FILE* f = std::fopen(path, "rb");
    if (!f) { heap_caps_free(buf); return false; }
    size_t n = std::fread(buf, 1, sz, f);
    std::fclose(f);
    if (n != sz) { heap_caps_free(buf); return false; }

    *out_buf = buf;
    *out_len = sz;
    return true;
}

bool vfs_wasm_upload_begin(const char* app_id, const char* display_name) {
    if (!s_mounted || !is_safe_segment(app_id)) return false;
    if (s_up_file) { std::fclose(s_up_file); s_up_file = nullptr; }

    char dir[96], man_p[128];
    std::snprintf(dir,        sizeof(dir),        "/flash/apps/%s", app_id);
    std::snprintf(man_p,      sizeof(man_p),      "%s/manifest.json", dir);
    std::snprintf(s_up_final, sizeof(s_up_final), "%s/app.wasm", dir);
    std::snprintf(s_up_tmp,   sizeof(s_up_tmp),   "%s/app.wasm.tmp", dir);
    ensure_dir(dir);

    const char* nm = (display_name && display_name[0]) ? display_name : app_id;
    FILE* fm = std::fopen(man_p, "wb");
    if (fm) {
        std::fprintf(fm, "{\"id\":\"%s\",\"name\":\"%.30s\",\"version\":\"1.0\"}\n", app_id, nm);
        std::fclose(fm);
    }

    s_up_file = std::fopen(s_up_tmp, "wb");
    return s_up_file != nullptr;
}

bool vfs_wasm_upload_chunk(const uint8_t* data, size_t len) {
    if (!s_up_file || !data) return false;
    if (len == 0) return true;
    return std::fwrite(data, 1, len, s_up_file) == len;
}

bool vfs_wasm_upload_end(bool commit) {
    if (!s_up_file) return false;
    std::fclose(s_up_file);
    s_up_file = nullptr;

    if (!commit) {
        unlink(s_up_tmp);
        return false;
    }
    unlink(s_up_final);
    bool ok = (std::rename(s_up_tmp, s_up_final) == 0);
    vfs_refresh_apps();
    return ok;
}

bool vfs_wasm_delete_app(const char* app_id) {
    if (!s_mounted || !is_safe_segment(app_id)) return false;
    char p1[128], p2[128], p3[128], dir[96];
    std::snprintf(dir, sizeof(dir), "/flash/apps/%s", app_id);
    std::snprintf(p1,  sizeof(p1),  "%s/app.wasm", dir);
    std::snprintf(p2,  sizeof(p2),  "%s/manifest.json", dir);
    std::snprintf(p3,  sizeof(p3),  "%s/app.wasm.tmp", dir);
    unlink(p1);
    unlink(p2);
    unlink(p3);
    rmdir(dir);
    vfs_refresh_apps();
    return true;
}

bool vfs_resolve_sandbox_path(const char* app_id, const char* rel_path,
                              char* out_path, size_t out_len, bool ensure_flag) {
    if (!s_mounted || !is_safe_segment(app_id) || !is_safe_segment(rel_path)) return false;
    char dir[96];
    std::snprintf(dir, sizeof(dir), "/flash/data/%s", app_id);
    if (ensure_flag) ensure_dir(dir);
    int n = std::snprintf(out_path, out_len, "%s/%s", dir, rel_path);
    return n > 0 && static_cast<size_t>(n) < out_len;
}

bool vfs_list_sandbox_dir(const char* app_id, char* out_buf, size_t max_len) {
    if (!out_buf || max_len < 2) return false;
    out_buf[0] = '\0';
    if (!s_mounted || !is_safe_segment(app_id)) return false;

    char dir[96];
    std::snprintf(dir, sizeof(dir), "/flash/data/%s", app_id);
    DIR* d = opendir(dir);
    if (!d) return true;

    size_t pos = 0;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        size_t nlen = std::strlen(e->d_name);
        if (pos + nlen + 2 >= max_len) break;
        if (pos > 0) out_buf[pos++] = '\n';
        std::memcpy(out_buf + pos, e->d_name, nlen);
        pos += nlen;
        out_buf[pos] = '\0';
    }
    closedir(d);
    return true;
}

bool vfs_write_data_file(const char* app_id, const char* filename,
                         const uint8_t* data, size_t len) {
    char p[160]{};
    if (!vfs_resolve_sandbox_path(app_id, filename, p, sizeof(p), true)) return false;
    FILE* f = std::fopen(p, "wb");
    if (!f) return false;
    bool ok = (len == 0) || (std::fwrite(data, 1, len, f) == len);
    std::fclose(f);
    return ok;
}

std::vector<pack_entry_t> vfs_list_packs() {
    std::vector<pack_entry_t> res;
    if (!s_mounted) return res;
    DIR* d = opendir("/flash/packs");
    if (!d) return res;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        char full[128];
        std::snprintf(full, sizeof(full), "/flash/packs/%s", e->d_name);
        struct stat st{};
        if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) {
            pack_entry_t pe{};
            std::snprintf(pe.name, sizeof(pe.name), "%s", e->d_name);
            pe.size = static_cast<uint32_t>(st.st_size);
            res.push_back(pe);
        }
    }
    closedir(d);
    return res;
}

bool vfs_write_pack(const char* filename, const uint8_t* data, size_t len) {
    if (!s_mounted || !is_safe_segment(filename)) return false;
    ensure_dir("/flash/packs");
    char full[128];
    std::snprintf(full, sizeof(full), "/flash/packs/%s", filename);
    FILE* f = std::fopen(full, "wb");
    if (!f) return false;
    bool ok = (len == 0) || (std::fwrite(data, 1, len, f) == len);
    std::fclose(f);
    return ok;
}

bool vfs_delete_pack(const char* filename) {
    if (!s_mounted || !is_safe_segment(filename)) return false;
    char full[128];
    std::snprintf(full, sizeof(full), "/flash/packs/%s", filename);
    return unlink(full) == 0;
}

} // namespace plus2
