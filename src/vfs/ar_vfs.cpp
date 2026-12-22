#include "ar_vfs.h"

#include "runtime/demo_apps_bin.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <driver/sdspi_host.h>
#include <driver/spi_common.h>
#include <esp_heap_caps.h>
#include <esp_littlefs.h>
#include <esp_log.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>

namespace stickos {

static const char* TAG = "ar_vfs";

static constexpr const char* FLASH_BASE   = "/flash";
static constexpr const char* SD_BASE      = "/sd";
static constexpr const char* SEED_VERSION = "2.1.0";

static bool         s_flash_mounted = false;
static bool         s_sd_mounted    = false;
static bool         s_sd_msc_locked = false;
static bool         s_spi_bus_init  = false;
static sdmmc_card_t* s_sd_card      = nullptr;

static std::vector<vfs_app_entry_t> s_apps;

// Active Studio upload session
static FILE* s_up_file = nullptr;
static char  s_up_tmp_path[128]{};
static char  s_up_final_path[128]{};

static bool is_safe_segment(const char* s) {
    if (!s || !s[0] || std::strlen(s) > 48) return false;
    if (std::strstr(s, "..") != nullptr) return false;
    for (const char* p = s; *p; ++p) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    if (s[0] == '.') return false;
    return true;
}

static void ensure_dir(const char* path) {
    struct stat st{};
    if (stat(path, &st) != 0) {
        mkdir(path, 0755);
    }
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
    while (*p && *p != '"' && i + 1 < out_len) {
        out[i++] = *p++;
    }
    out[i] = '\0';
}

static void seed_single_app(const char* id, const char* name, const char* profile,
                            const uint8_t* wasm, size_t len, bool force_overwrite) {
    char dir[96], wasm_p[128], man_p[128];
    std::snprintf(dir, sizeof(dir), "%s/apps/%s", FLASH_BASE, id);
    std::snprintf(wasm_p, sizeof(wasm_p), "%s/app.wasm", dir);
    std::snprintf(man_p, sizeof(man_p), "%s/manifest.json", dir);

    struct stat st{};
    if (!force_overwrite && stat(wasm_p, &st) == 0 && st.st_size > 0) {
        return; // Already present and up-to-date
    }

    ensure_dir(dir);

    FILE* fm = std::fopen(man_p, "wb");
    if (fm) {
        std::fprintf(fm,
                     "{\"id\":\"%s\",\"name\":\"%s\",\"version\":\"%s\","
                     "\"profile\":\"%s\",\"permissions\":[\"imu\",\"gfx\"]}\n",
                     id, name, SEED_VERSION, profile);
        std::fclose(fm);
    }

    FILE* fw = std::fopen(wasm_p, "wb");
    if (fw) {
        std::fwrite(wasm, 1, len, fw);
        std::fclose(fw);
        ESP_LOGI(TAG, "Seeded %s (%u bytes%s)", wasm_p, static_cast<unsigned>(len),
                 force_overwrite ? ", upgraded" : "");
    }
}

void ar_vfs_reseed_builtins(bool force_overwrite) {
    // Check stored seed version so firmware upgrades automatically refresh built-in apps
    char ver_path[64];
    std::snprintf(ver_path, sizeof(ver_path), "%s/.seed_ver", FLASH_BASE);
    if (!force_overwrite) {
        FILE* fv = std::fopen(ver_path, "rb");
        if (fv) {
            char cur[32]{};
            size_t n = std::fread(cur, 1, sizeof(cur) - 1, fv);
            cur[n] = '\0';
            std::fclose(fv);
            if (std::strcmp(cur, SEED_VERSION) != 0) {
                force_overwrite = true;
                ESP_LOGI(TAG, "Firmware seed version changed (%s -> %s); upgrading built-ins",
                         cur, SEED_VERSION);
            }
        } else {
            force_overwrite = true;
        }
    }

    seed_single_app("ir_cloner",     "IR Clone & Macro",  "ir_io",      ir_cloner_wasm_bin,     ir_cloner_wasm_len,     force_overwrite);
    seed_single_app("fft_tuner",     "FFT & Guitar Tuner","audio_dsp",  fft_tuner_wasm_bin,     fft_tuner_wasm_len,     force_overwrite);
    seed_single_app("voice_cmd",     "Offline Voice Cmd", "audio_dsp",  voice_cmd_wasm_bin,     voice_cmd_wasm_len,     force_overwrite);
    seed_single_app("logic_probe",   "Hat2 Logic Probe",  "logic_cap",  logic_probe_wasm_bin,   logic_probe_wasm_len,   force_overwrite);
    seed_single_app("badusb_pad",    "USB-HID & Ducky",   "usb_gadget", badusb_pad_wasm_bin,    badusb_pad_wasm_len,    force_overwrite);
    seed_single_app("chameleon_ctrl","ChameleonUltra",    "wireless",   chameleon_ctrl_wasm_bin,chameleon_ctrl_wasm_len,force_overwrite);
    seed_single_app("sticklink_hub", "StickLink Hub",     "wireless",   sticklink_hub_wasm_bin, sticklink_hub_wasm_len, force_overwrite);
    seed_single_app("bus_explorer",  "Bus & Hat2 Explorer","exp_bus",   bus_explorer_wasm_bin,  bus_explorer_wasm_len,  force_overwrite);
    seed_single_app("subghz_cc1101", "Sub-GHz CC1101",    "exp_rf",     subghz_cc1101_wasm_bin, subghz_cc1101_wasm_len, force_overwrite);
    seed_single_app("nfc_pn532",     "NFC PN532 Reader",  "exp_nfc",    nfc_pn532_wasm_bin,     nfc_pn532_wasm_len,     force_overwrite);
    seed_single_app("lora_gps",      "LoRa & GPS Tracker","exp_rf",     lora_gps_wasm_bin,      lora_gps_wasm_len,      force_overwrite);
    seed_single_app("thermal_mlx",   "Thermal MLX90640",  "exp_cam",    thermal_mlx_wasm_bin,   thermal_mlx_wasm_len,   force_overwrite);
    seed_single_app("spirit_level",  "Spirit Level",      "minimal",    spirit_level_wasm_bin,  spirit_level_wasm_len,  force_overwrite);
    seed_single_app("bouncing_ball", "Bouncing Ball",     "minimal",    bouncing_ball_wasm_bin, bouncing_ball_wasm_len, force_overwrite);
    seed_single_app("hang_test",     "Hang Test",         "minimal",    hang_test_wasm_bin,     hang_test_wasm_len,     force_overwrite);

    FILE* fw = std::fopen(ver_path, "wb");
    if (fw) {
        std::fwrite(SEED_VERSION, 1, std::strlen(SEED_VERSION), fw);
        std::fclose(fw);
    }
}

bool ar_vfs_write_data_file(const char* app_id, const char* filename, const uint8_t* data, size_t len) {
    char path[160]{};
    if (!ar_vfs_resolve_sandbox_path(app_id, filename, path, sizeof(path), true)) {
        return false;
    }
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    bool ok = (len == 0) || (std::fwrite(data, 1, len, f) == len);
    std::fclose(f);
    ESP_LOGI(TAG, "Wrote app data file %s (%u bytes)", path, static_cast<unsigned>(len));
    return ok;
}

static void scan_apps_root(const char* root, app_source_t src) {
    char apps_dir[96];
    std::snprintf(apps_dir, sizeof(apps_dir), "%s/apps", root);
    DIR* d = opendir(apps_dir);
    if (!d) return;

    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        if (!is_safe_segment(e->d_name)) continue;

        char wasm_p[128], man_p[128];
        std::snprintf(wasm_p, sizeof(wasm_p), "%s/%s/app.wasm", apps_dir, e->d_name);
        std::snprintf(man_p,  sizeof(man_p),  "%s/%s/manifest.json", apps_dir, e->d_name);

        struct stat st{};
        if (stat(wasm_p, &st) != 0 || st.st_size <= 0) continue;

        vfs_app_entry_t entry{};
        std::snprintf(entry.id, sizeof(entry.id), "%s", e->d_name);
        std::snprintf(entry.name, sizeof(entry.name), "%s", e->d_name);
        std::snprintf(entry.profile, sizeof(entry.profile), "minimal");
        std::snprintf(entry.wasm_path, sizeof(entry.wasm_path), "%s", wasm_p);
        entry.source    = src;
        entry.wasm_size = static_cast<uint32_t>(st.st_size);

        FILE* fm = std::fopen(man_p, "rb");
        if (fm) {
            char jbuf[512]{};
            size_t n = std::fread(jbuf, 1, sizeof(jbuf) - 1, fm);
            jbuf[n] = '\0';
            std::fclose(fm);

            char parsed_name[32]{}, parsed_prof[24]{};
            extract_json_str(jbuf, "name", parsed_name, sizeof(parsed_name));
            extract_json_str(jbuf, "profile", parsed_prof, sizeof(parsed_prof));
            if (parsed_name[0]) std::snprintf(entry.name, sizeof(entry.name), "%s", parsed_name);
            if (parsed_prof[0]) std::snprintf(entry.profile, sizeof(entry.profile), "%s", parsed_prof);
        }

        // SD overrides Flash on duplicate app_id
        auto it = std::find_if(s_apps.begin(), s_apps.end(), [&](const vfs_app_entry_t& a) {
            return std::strcmp(a.id, entry.id) == 0;
        });
        if (it != s_apps.end()) {
            if (src == app_source_t::SD) *it = entry;
        } else {
            s_apps.push_back(entry);
        }
    }
    closedir(d);
}

bool ar_vfs_init() {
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
    s_flash_mounted = true;

    size_t total = 0, used = 0;
    esp_littlefs_info("storage", &total, &used);
    ESP_LOGI(TAG, "Mounted /flash (LittleFS): %u KB used / %u KB total",
             static_cast<unsigned>(used / 1024), static_cast<unsigned>(total / 1024));

    ensure_dir("/flash/apps");
    ensure_dir("/flash/data");
    ar_vfs_reseed_builtins(false);

    // Probe optional Hat2 MicroSD cleanly (never fails boot if absent)
    ar_vfs_sd_mount();
    ar_vfs_refresh_apps();
    return true;
}

static bool init_sd_spi_bus() {
    if (s_spi_bus_init) return true;
    spi_bus_config_t bus_cfg{};
    bus_cfg.mosi_io_num     = PIN_SD_MOSI;
    bus_cfg.miso_io_num     = PIN_SD_MISO;
    bus_cfg.sclk_io_num     = PIN_SD_SCK;
    bus_cfg.quadwp_io_num   = -1;
    bus_cfg.quadhd_io_num   = -1;
    bus_cfg.max_transfer_sz = 16384;

    esp_err_t err = spi_bus_initialize(SPI3_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "SPI3 bus init failed: %s", esp_err_to_name(err));
        return false;
    }
    s_spi_bus_init = true;
    return true;
}

bool ar_vfs_sd_mount() {
    if (s_sd_mounted) return true;
    if (s_sd_msc_locked) return false;
    if (!init_sd_spi_bus()) return false;

    esp_vfs_fat_sdmmc_mount_config_t mnt{};
    mnt.format_if_mount_failed = false;
    mnt.max_files              = 6;
    mnt.allocation_unit_size   = 16 * 1024;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot         = SPI3_HOST;
    host.max_freq_khz = 16000;

    sdspi_device_config_t slot_cfg = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_cfg.gpio_cs = static_cast<gpio_num_t>(PIN_SD_CS0);
    slot_cfg.host_id = SPI3_HOST;

    esp_err_t err = esp_vfs_fat_sdspi_mount(SD_BASE, &host, &slot_cfg, &mnt, &s_sd_card);
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "No MicroSD detected on Hat2 (G4/G5/G6/G7: %s) — running with /flash only",
                 esp_err_to_name(err));
        s_sd_card    = nullptr;
        s_sd_mounted = false;
        return false;
    }

    s_sd_mounted = true;
    ensure_dir("/sd/apps");
    ensure_dir("/sd/data");
    uint64_t mb = (static_cast<uint64_t>(s_sd_card->csd.capacity) * s_sd_card->csd.sector_size) / (1024ULL * 1024ULL);
    ESP_LOGI(TAG, "Mounted /sd (MicroSD Hat2): %llu MB", static_cast<unsigned long long>(mb));
    return true;
}

void ar_vfs_sd_unmount() {
    if (s_sd_mounted && s_sd_card) {
        esp_vfs_fat_sdcard_unmount(SD_BASE, s_sd_card);
        s_sd_card    = nullptr;
        s_sd_mounted = false;
        ESP_LOGI(TAG, "Unmounted /sd");
    }
}

void* ar_vfs_sd_acquire_raw_for_msc() {
    if (!s_sd_mounted && !s_sd_msc_locked) {
        if (!ar_vfs_sd_mount()) return nullptr;
    }
    if (s_sd_mounted) {
        ar_vfs_sd_unmount();
    }
    if (!init_sd_spi_bus()) return nullptr;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot         = SPI3_HOST;
    host.max_freq_khz = 16000;

    sdspi_device_config_t slot_cfg = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_cfg.gpio_cs = static_cast<gpio_num_t>(PIN_SD_CS0);
    slot_cfg.host_id = SPI3_HOST;

    sdspi_dev_handle_t handle{};
    if (sdspi_host_init_device(&slot_cfg, &handle) != ESP_OK) {
        return nullptr;
    }
    host.slot = handle;

    auto* card = static_cast<sdmmc_card_t*>(calloc(1, sizeof(sdmmc_card_t)));
    if (!card || sdmmc_card_init(&host, card) != ESP_OK) {
        free(card);
        sdspi_host_remove_device(handle);
        return nullptr;
    }

    s_sd_card       = card;
    s_sd_msc_locked = true;
    ESP_LOGI(TAG, "Acquired raw MicroSD handle for USB_MODE_MSC");
    return s_sd_card;
}

void ar_vfs_sd_release_from_msc() {
    if (s_sd_msc_locked) {
        if (s_sd_card) {
            sdspi_host_remove_device(s_sd_card->host.slot);
            free(s_sd_card);
            s_sd_card = nullptr;
        }
        s_sd_msc_locked = false;
        ar_vfs_sd_mount();
        ar_vfs_refresh_apps();
        ESP_LOGI(TAG, "Released MicroSD from MSC -> remounted /sd & refreshed /apps/");
    }
}

bool ar_vfs_has_sd() {
    return s_sd_mounted || s_sd_msc_locked;
}

void ar_vfs_refresh_apps() {
    s_apps.clear();
    if (s_flash_mounted) scan_apps_root(FLASH_BASE, app_source_t::FLASH);
    if (s_sd_mounted)    scan_apps_root(SD_BASE,    app_source_t::SD);
    ESP_LOGI(TAG, "Merged /apps/ index: %u cartridges", static_cast<unsigned>(s_apps.size()));
}

const std::vector<vfs_app_entry_t>& ar_vfs_get_apps() {
    return s_apps;
}

const vfs_app_entry_t* ar_vfs_find_app(const char* app_id) {
    if (!app_id) return nullptr;
    for (const auto& a : s_apps) {
        if (std::strcmp(a.id, app_id) == 0) return &a;
    }
    return nullptr;
}

bool ar_vfs_load_file_psram(const char* path, uint8_t** out_buf, size_t* out_len) {
    if (!path || !out_buf || !out_len) return false;
    *out_buf = nullptr;
    *out_len = 0;

    struct stat st{};
    if (stat(path, &st) != 0 || st.st_size <= 0) {
        ESP_LOGE(TAG, "Cannot stat %s", path);
        return false;
    }

    FILE* f = std::fopen(path, "rb");
    if (!f) {
        ESP_LOGE(TAG, "Cannot open %s", path);
        return false;
    }

    size_t sz = static_cast<size_t>(st.st_size);
    auto* buf = static_cast<uint8_t*>(
        heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!buf) {
        std::fclose(f);
        ESP_LOGE(TAG, "PSRAM OOM reading %s (%u B)", path, static_cast<unsigned>(sz));
        return false;
    }

    size_t n = std::fread(buf, 1, sz, f);
    std::fclose(f);
    if (n != sz) {
        heap_caps_free(buf);
        return false;
    }

    *out_buf = buf;
    *out_len = sz;
    return true;
}

bool ar_vfs_resolve_sandbox_path(const char* app_id, const char* rel_path,
                                 char* out_path, size_t out_len, bool ensure_app_dir) {
    if (!is_safe_segment(app_id) || !rel_path || !rel_path[0]) return false;
    if (rel_path[0] == '/' || rel_path[0] == '\\') return false;
    if (std::strstr(rel_path, "..") != nullptr) return false;
    if (std::strchr(rel_path, '\\') != nullptr) return false;

    const char* root = s_sd_mounted ? SD_BASE : FLASH_BASE;
    char app_dir[96];
    std::snprintf(app_dir, sizeof(app_dir), "%s/data/%s", root, app_id);
    if (ensure_app_dir) {
        ensure_dir(app_dir);
    }

    int written = std::snprintf(out_path, out_len, "%s/%s", app_dir, rel_path);
    return (written > 0 && static_cast<size_t>(written) < out_len);
}

bool ar_vfs_list_sandbox_dir(const char* app_id, char* out_buf, size_t max_len) {
    if (!is_safe_segment(app_id) || !out_buf || max_len == 0) return false;
    out_buf[0] = '\0';

    const char* root = s_sd_mounted ? SD_BASE : FLASH_BASE;
    char app_dir[96];
    std::snprintf(app_dir, sizeof(app_dir), "%s/data/%s", root, app_id);
    ensure_dir(app_dir);

    DIR* d = opendir(app_dir);
    if (!d) return false;

    size_t pos = 0;
    while (struct dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        size_t nl = std::strlen(e->d_name);
        if (pos + nl + 2 >= max_len) break;
        std::memcpy(out_buf + pos, e->d_name, nl);
        pos += nl;
        out_buf[pos++] = '\n';
        out_buf[pos] = '\0';
    }
    closedir(d);
    return true;
}

bool ar_vfs_upload_begin(bool target_sd, const char* app_id, const char* filename) {
    if (s_up_file) ar_vfs_upload_end(false);
    if (!is_safe_segment(app_id) || !is_safe_segment(filename)) return false;
    if (target_sd && !s_sd_mounted) return false;

    const char* root = target_sd ? SD_BASE : FLASH_BASE;
    char dir[96];
    std::snprintf(dir, sizeof(dir), "%s/apps/%s", root, app_id);
    ensure_dir(dir);

    std::snprintf(s_up_tmp_path,   sizeof(s_up_tmp_path),   "%s/.%s.tmp", dir, filename);
    std::snprintf(s_up_final_path, sizeof(s_up_final_path), "%s/%s", dir, filename);

    s_up_file = std::fopen(s_up_tmp_path, "wb");
    if (!s_up_file) {
        ESP_LOGE(TAG, "Upload open failed: %s", s_up_tmp_path);
        return false;
    }
    ESP_LOGI(TAG, "Upload started -> %s", s_up_final_path);
    return true;
}

bool ar_vfs_upload_chunk(const uint8_t* data, size_t len) {
    if (!s_up_file || !data) return false;
    return std::fwrite(data, 1, len, s_up_file) == len;
}

bool ar_vfs_upload_end(bool commit) {
    if (!s_up_file) return false;
    std::fflush(s_up_file);
    std::fclose(s_up_file);
    s_up_file = nullptr;

    if (commit) {
        unlink(s_up_final_path);
        if (rename(s_up_tmp_path, s_up_final_path) != 0) {
            ESP_LOGE(TAG, "Upload rename failed: %s -> %s", s_up_tmp_path, s_up_final_path);
            unlink(s_up_tmp_path);
            return false;
        }
        ESP_LOGI(TAG, "Upload committed: %s", s_up_final_path);
        ar_vfs_refresh_apps();
        return true;
    } else {
        unlink(s_up_tmp_path);
        return true;
    }
}

bool ar_vfs_delete_app(bool target_sd, const char* app_id) {
    if (!is_safe_segment(app_id)) return false;
    if (target_sd && !s_sd_mounted) return false;

    const char* root = target_sd ? SD_BASE : FLASH_BASE;
    char dir[96];
    std::snprintf(dir, sizeof(dir), "%s/apps/%s", root, app_id);

    DIR* d = opendir(dir);
    if (!d) return false;
    while (struct dirent* e = readdir(d)) {
        if (std::strcmp(e->d_name, ".") == 0 || std::strcmp(e->d_name, "..") == 0) continue;
        char fp[160];
        std::snprintf(fp, sizeof(fp), "%s/%s", dir, e->d_name);
        unlink(fp);
    }
    closedir(d);
    rmdir(dir);
    ar_vfs_refresh_apps();
    ESP_LOGI(TAG, "Deleted app %s (%s)", app_id, target_sd ? "SD" : "FLASH");
    return true;
}

vfs_storage_info_t ar_vfs_get_info() {
    vfs_storage_info_t info{};
    info.flash_mounted = s_flash_mounted;
    info.sd_mounted    = s_sd_mounted;
    info.sd_msc_locked = s_sd_msc_locked;

    if (s_flash_mounted) {
        size_t total = 0, used = 0;
        if (esp_littlefs_info("storage", &total, &used) == ESP_OK) {
            info.flash_total_bytes = static_cast<uint32_t>(total);
            info.flash_used_bytes  = static_cast<uint32_t>(used);
        }
    }
    if (s_sd_mounted && s_sd_card) {
        info.sd_total_bytes = static_cast<uint64_t>(s_sd_card->csd.capacity) * s_sd_card->csd.sector_size;
        uint64_t tot = 0, free_b = 0;
        if (esp_vfs_fat_info(SD_BASE, &tot, &free_b) == ESP_OK) {
            info.sd_free_bytes = free_b;
        }
    }
    return info;
}

} // namespace stickos
