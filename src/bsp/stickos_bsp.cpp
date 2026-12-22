#include "stickos_bsp.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <M5Unified.h>
#include <esp_log.h>
#include <nvs.h>
#include <nvs_flash.h>

namespace stickos {

static const char* TAG = "stickos_bsp";
static bool    s_speaker_enabled = false;
static bool    s_ext_5v_enabled  = false;
static uint8_t s_rotation        = 1;   // 1 or 3 (landscape)
static uint8_t s_brightness_pref = 180; // 60 / 150 / 230
static uint8_t s_volume_pref     = 150; // 0 (mute) / 80 / 150 / 220
static bool    s_auto_sleep_pref = true;
static bool    s_tilt_scroll_pref = false;

bool bsp_init() {
    auto cfg = M5.config();
    cfg.clear_display   = true;
    cfg.output_power    = false; // Keep EXT_5V OFF by default to protect 250mAh cell
    cfg.internal_imu    = true;
    cfg.internal_rtc    = false;
    cfg.internal_spk    = true;
    cfg.internal_mic    = true; // Required so M5Unified binds StickS3 ES8311 mic pins & callback
    cfg.fallback_board  = m5::board_t::board_M5StickS3;

    M5.begin(cfg);
    // Keep mic stopped at boot while speaker is active; ar_audio starts it on-demand
    M5.Mic.end();

    // Restore persisted screen rotation (1 or 3) from NVS
    esp_err_t nerr = nvs_flash_init();
    if (nerr == ESP_ERR_NVS_NO_FREE_PAGES || nerr == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    nvs_handle_t nh;
    if (nvs_open("stickos", NVS_READONLY, &nh) == ESP_OK) {
        uint8_t saved_rot = 1;
        if (nvs_get_u8(nh, "disp_rot", &saved_rot) == ESP_OK && (saved_rot == 1 || saved_rot == 3)) {
            s_rotation = saved_rot;
        }
        uint8_t saved_bri = 180;
        if (nvs_get_u8(nh, "disp_bri", &saved_bri) == ESP_OK && saved_bri >= 20) {
            s_brightness_pref = saved_bri;
        }
        uint8_t saved_vol = 150;
        if (nvs_get_u8(nh, "spk_vol", &saved_vol) == ESP_OK) {
            s_volume_pref = saved_vol;
        }
        uint8_t saved_slp = 1;
        if (nvs_get_u8(nh, "auto_slp", &saved_slp) == ESP_OK) {
            s_auto_sleep_pref = (saved_slp != 0);
        }
        uint8_t saved_tilt = 0;
        if (nvs_get_u8(nh, "tilt_scr", &saved_tilt) == ESP_OK) {
            s_tilt_scroll_pref = (saved_tilt != 0);
        }
        nvs_close(nh);
    }

    M5.Display.setRotation(s_rotation); // 240x135 landscape
    M5.Display.setBrightness(s_brightness_pref);
    M5.Display.fillScreen(TFT_BLACK);

    s_speaker_enabled = M5.Speaker.isEnabled();
    if (s_speaker_enabled) {
        M5.Speaker.setVolume(s_volume_pref);
    }

    ESP_LOGI(TAG, "Board detected: %s (%dx%d), IMU=%s, SPK=%s",
             bsp_get_board_name(),
             M5.Display.width(), M5.Display.height(),
             M5.Imu.isEnabled() ? "OK" : "NONE",
             s_speaker_enabled ? "OK" : "OFF");

    return true;
}

const char* bsp_get_board_name() {
    switch (M5.getBoard()) {
        case m5::board_t::board_M5StickS3:      return "M5StickS3";
        case m5::board_t::board_M5StickCPlus2:  return "M5StickCPlus2";
        case m5::board_t::board_M5StickCPlus:   return "M5StickCPlus";
        default:                                return "ESP32-S3 (Fallback)";
    }
}

bsp_imu_t bsp_read_imu() {
    bsp_imu_t out{};
    if (!M5.Imu.isEnabled()) {
        out.valid = false;
        return out;
    }

    float ax = 0, ay = 0, az = 0;
    float gx = 0, gy = 0, gz = 0;
    bool ok_a = M5.Imu.getAccelData(&ax, &ay, &az);
    bool ok_g = M5.Imu.getGyroData(&gx, &gy, &gz);

    out.valid = ok_a;
    out.ax = ax; out.ay = ay; out.az = az;
    out.gx = gx; out.gy = gy; out.gz = gz;

    constexpr float RAD2DEG = 57.2957795f;
    out.pitch_deg = std::atan2(-ax, std::sqrt(ay * ay + az * az)) * RAD2DEG;
    out.roll_deg  = std::atan2(ay, az) * RAD2DEG;

    float tilt_abs = std::fabs(out.pitch_deg) + std::fabs(out.roll_deg);
    out.is_flat    = (std::fabs(az) > 0.85f) && (tilt_abs < 18.0f);

    float gyro_mag = std::sqrt(gx * gx + gy * gy + gz * gz);
    out.is_still   = ok_g ? (gyro_mag < 6.0f) : true;

    return out;
}

bsp_power_t bsp_read_power() {
    bsp_power_t p{};
    p.battery_mv  = M5.Power.getBatteryVoltage();
    p.battery_pct = M5.Power.getBatteryLevel();
    p.is_charging = (M5.Power.isCharging() == m5::Power_Class::is_charging_t::is_charging);
    p.ext_5v_on   = s_ext_5v_enabled;
    return p;
}

bool bsp_speaker_set_enabled(bool enabled) {
    if (enabled == s_speaker_enabled) {
        return true;
    }
    if (enabled) {
        bool ok = M5.Speaker.begin();
        if (ok) {
            M5.Speaker.setVolume(s_volume_pref);
            s_speaker_enabled = true;
            ESP_LOGI(TAG, "AW8737 / ES8311 Speaker ENABLED (vol=%u)", s_volume_pref);
        }
        return ok;
    } else {
        M5.Speaker.stop();
        M5.Speaker.end();
        s_speaker_enabled = false;
        ESP_LOGI(TAG, "AW8737 / ES8311 Speaker MUTED & DISABLED");
        return true;
    }
}

bool bsp_speaker_is_enabled() {
    return s_speaker_enabled;
}

void bsp_speaker_chime() {
    if (!s_speaker_enabled) {
        return;
    }
    M5.Speaker.tone(880, 70);
    vTaskDelay(pdMS_TO_TICKS(85));
    M5.Speaker.tone(1320, 90);
    vTaskDelay(pdMS_TO_TICKS(105));
    M5.Speaker.tone(1760, 110);
}

void bsp_set_backlight(uint8_t level) {
    M5.Display.setBrightness(level);
}

void bsp_set_ext_5v(bool enabled) {
    M5.Power.setExtOutput(enabled);
    s_ext_5v_enabled = enabled;
    ESP_LOGI(TAG, "EXT_5V rail -> %s", enabled ? "ON" : "OFF");
}

void bsp_set_rotation(uint8_t rot) {
    if (rot != 1 && rot != 3) rot = (s_rotation == 1) ? 3 : 1;
    s_rotation = rot;
    M5.Display.setRotation(s_rotation);
    nvs_handle_t nh;
    if (nvs_open("stickos", NVS_READWRITE, &nh) == ESP_OK) {
        nvs_set_u8(nh, "disp_rot", s_rotation);
        nvs_commit(nh);
        nvs_close(nh);
    }
    ESP_LOGI(TAG, "Display rotation -> %u", static_cast<unsigned>(s_rotation));
}

uint8_t bsp_get_rotation() {
    return s_rotation;
}

void bsp_set_brightness_pref(uint8_t level) {
    if (level < 20) level = 20;
    s_brightness_pref = level;
    M5.Display.setBrightness(level);
    nvs_handle_t nh;
    if (nvs_open("stickos", NVS_READWRITE, &nh) == ESP_OK) {
        nvs_set_u8(nh, "disp_bri", level);
        nvs_commit(nh);
        nvs_close(nh);
    }
}

uint8_t bsp_get_brightness_pref() {
    return s_brightness_pref;
}

void bsp_set_volume_pref(uint8_t vol) {
    s_volume_pref = vol;
    if (s_speaker_enabled) {
        M5.Speaker.setVolume(vol);
    }
    nvs_handle_t nh;
    if (nvs_open("stickos", NVS_READWRITE, &nh) == ESP_OK) {
        nvs_set_u8(nh, "spk_vol", vol);
        nvs_commit(nh);
        nvs_close(nh);
    }
}

uint8_t bsp_get_volume_pref() {
    return s_volume_pref;
}

void bsp_set_auto_sleep_pref(bool enabled) {
    s_auto_sleep_pref = enabled;
    nvs_handle_t nh;
    if (nvs_open("stickos", NVS_READWRITE, &nh) == ESP_OK) {
        nvs_set_u8(nh, "auto_slp", enabled ? 1 : 0);
        nvs_commit(nh);
        nvs_close(nh);
    }
}

bool bsp_get_auto_sleep_pref() {
    return s_auto_sleep_pref;
}

void bsp_set_tilt_scroll_pref(bool enabled) {
    s_tilt_scroll_pref = enabled;
    nvs_handle_t nh;
    if (nvs_open("stickos", NVS_READWRITE, &nh) == ESP_OK) {
        nvs_set_u8(nh, "tilt_scr", enabled ? 1 : 0);
        nvs_commit(nh);
        nvs_close(nh);
    }
}

bool bsp_get_tilt_scroll_pref() {
    return s_tilt_scroll_pref;
}

void bsp_set_wifi_creds(const char* ssid, const char* pass) {
    nvs_handle_t nh;
    if (nvs_open("stickos", NVS_READWRITE, &nh) == ESP_OK) {
        nvs_set_str(nh, "wifi_ssid", ssid ? ssid : "");
        nvs_set_str(nh, "wifi_pass", pass ? pass : "");
        nvs_commit(nh);
        nvs_close(nh);
        ESP_LOGI(TAG, "Saved global Wi-Fi SSID: '%s'", ssid ? ssid : "");
    }
}

bool bsp_get_wifi_creds(char* out_ssid, size_t smax, char* out_pass, size_t pmax) {
    if (out_ssid && smax > 0) out_ssid[0] = '\0';
    if (out_pass && pmax > 0) out_pass[0] = '\0';
    nvs_handle_t nh;
    if (nvs_open("stickos", NVS_READONLY, &nh) != ESP_OK) return false;
    if (out_ssid && smax > 0) {
        size_t len = smax;
        if (nvs_get_str(nh, "wifi_ssid", out_ssid, &len) != ESP_OK) out_ssid[0] = '\0';
    }
    if (out_pass && pmax > 0) {
        size_t len = pmax;
        if (nvs_get_str(nh, "wifi_pass", out_pass, &len) != ESP_OK) out_pass[0] = '\0';
    }
    nvs_close(nh);
    return (out_ssid && out_ssid[0] != '\0');
}

} // namespace stickos
