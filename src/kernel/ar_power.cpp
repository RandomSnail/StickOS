#include "ar_power.h"

#include "ar_profile.h"
#include "ar_usb.h"
#include "stickos_bsp.h"

#include <M5Unified.h>
#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_pm.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <nvs.h>
#include <nvs_flash.h>

namespace stickos {

static const char* TAG = "ar_power";

constexpr uint32_t IDLE_TIER1_MS       = 8000;   // 8s -> Tier 1 (40 MHz + dim)
constexpr uint32_t IDLE_TIER2_MS       = 45000;  // 45s -> Tier 2 Light Sleep (when auto-sleep on)
constexpr uint32_t FLAT_STILL_TIER3_MS = 180000; // 3 min flat & still -> Tier 3 Deep Sleep

static power_state_t s_state{};
static int64_t       s_last_activity_ms = 0;
static int64_t       s_flat_since_ms    = 0;

static void apply_cpu_freq(int max_mhz, int min_mhz) {
    esp_pm_config_t pm{};
    pm.max_freq_mhz       = max_mhz;
    pm.min_freq_mhz       = min_mhz;
    pm.light_sleep_enable = false;
    esp_err_t err = esp_pm_configure(&pm);
    if (err == ESP_OK) {
        s_state.cpu_mhz = max_mhz;
    } else {
        ESP_LOGW(TAG, "esp_pm_configure(%d/%d MHz) failed: %s",
                 max_mhz, min_mhz, esp_err_to_name(err));
    }
}

void ar_power_init() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    s_state.tier               = power_tier_t::TIER_0_ACTIVE;
    s_state.cpu_mhz            = 240;
    s_state.auto_sleep_enabled = bsp_get_auto_sleep_pref();
    s_state.light_sleep_wakes  = 0;
    s_state.saved_page         = 0;

    nvs_handle_t h;
    if (nvs_open("stickos", NVS_READWRITE, &h) == ESP_OK) {
        uint32_t boots = 0;
        int32_t  page  = 0;
        nvs_get_u32(h, "boot_cnt", &boots);
        nvs_get_i32(h, "last_page", &page);
        boots++;
        nvs_set_u32(h, "boot_cnt", boots);
        nvs_commit(h);
        nvs_close(h);
        s_state.boot_count = boots;
        s_state.saved_page = static_cast<int>(page);
    }

    apply_cpu_freq(240, 80);
    s_last_activity_ms = esp_timer_get_time() / 1000;
    s_flat_since_ms    = 0;

    ESP_LOGI(TAG, "ar_power ready (boot #%u, restored page=%d)",
             static_cast<unsigned>(s_state.boot_count), s_state.saved_page);
}

void ar_power_save_checkpoint(int active_page) {
    s_state.saved_page = active_page;
    nvs_handle_t h;
    if (nvs_open("stickos", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i32(h, "last_page", active_page);
        nvs_commit(h);
        nvs_close(h);
    }
}

void ar_power_note_activity() {
    s_last_activity_ms = esp_timer_get_time() / 1000;
    s_flat_since_ms    = 0;
    s_state.idle_sec   = 0;
    s_state.flat_still_sec = 0;

    if (s_state.tier != power_tier_t::TIER_0_ACTIVE) {
        s_state.tier = power_tier_t::TIER_0_ACTIVE;
        apply_cpu_freq(240, 80);
        bsp_set_backlight(bsp_get_brightness_pref());
        ESP_LOGI(TAG, "Power -> TIER_0_ACTIVE (240 MHz)");
    }
}

void ar_power_set_auto_sleep(bool enabled) {
    s_state.auto_sleep_enabled = enabled;
    bsp_set_auto_sleep_pref(enabled);
    ar_power_note_activity();
    ESP_LOGI(TAG, "Auto-sleep -> %s", enabled ? "ON" : "OFF");
}

bool ar_power_enter_light_sleep() {
    ESP_LOGI(TAG, "Entering TIER_2_LIGHT_SLEEP (PSRAM retained, wake on KEY1 GPIO%d)...", PIN_BTN_A);
    s_state.tier = power_tier_t::TIER_2_LIGHT_SLEEP;

    // Wait until button is released so we don't wake instantaneously
    while (gpio_get_level(PIN_BTN_A) == 0) {
        vTaskDelay(pdMS_TO_TICKS(15));
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    bsp_set_backlight(0);
    M5.Display.sleep();

    gpio_wakeup_enable(PIN_BTN_A, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();

    esp_err_t err = esp_light_sleep_start();

    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    M5.Display.wakeup();
    bsp_set_backlight(200);

    // Wait for button release after wake
    while (gpio_get_level(PIN_BTN_A) == 0) {
        vTaskDelay(pdMS_TO_TICKS(15));
    }

    s_state.light_sleep_wakes++;
    ar_power_note_activity();

    bool canary_ok = ar_profile_check_psram_canary();
    ESP_LOGI(TAG, "Woke from TIER_2_LIGHT_SLEEP (err=%s, wakes=%u, PSRAM_canary=%s)",
             esp_err_to_name(err),
             static_cast<unsigned>(s_state.light_sleep_wakes),
             canary_ok ? "OK" : "CORRUPT");
    return (err == ESP_OK) && canary_ok;
}

void ar_power_enter_desk_sleep(int active_page) {
    ESP_LOGI(TAG, "Saving checkpoint (page=%d) and entering TIER_3_DESK_SLEEP...", active_page);
    ar_power_save_checkpoint(active_page);

    while (gpio_get_level(PIN_BTN_A) == 0) {
        vTaskDelay(pdMS_TO_TICKS(15));
    }
    vTaskDelay(pdMS_TO_TICKS(60));

    bsp_set_ext_5v(false);
    bsp_speaker_set_enabled(false);
    bsp_set_backlight(0);
    M5.Display.sleep();

    // Wake via KEY1 (GPIO 11 low) or M5PM1 power button
    esp_sleep_enable_ext0_wakeup(PIN_BTN_A, 0);
    esp_deep_sleep_start();
}

void ar_power_update(const bsp_imu_t& imu, bool block_sleep) {
    int64_t now_ms = esp_timer_get_time() / 1000;

    if (block_sleep) {
        s_last_activity_ms = now_ms;
        s_flat_since_ms    = 0;
        s_state.idle_sec   = 0;
        s_state.flat_still_sec = 0;
        return;
    }

    // Wake from Tier 1 if user picks up / moves the StickS3
    if (imu.valid && !imu.is_still) {
        if (s_state.tier == power_tier_t::TIER_1_IDLE) {
            ar_power_note_activity();
            return;
        }
        s_flat_since_ms = 0;
    }

    uint32_t idle_ms = static_cast<uint32_t>(now_ms - s_last_activity_ms);
    s_state.idle_sec = idle_ms / 1000;

    if (imu.valid && imu.is_flat && imu.is_still) {
        if (s_flat_since_ms == 0) s_flat_since_ms = now_ms;
        s_state.flat_still_sec = static_cast<uint32_t>((now_ms - s_flat_since_ms) / 1000);
    } else {
        s_flat_since_ms = 0;
        s_state.flat_still_sec = 0;
    }

    if (!s_state.auto_sleep_enabled) return;

    bool on_usb = ar_usb_is_mounted() ||
                  (M5.Power.isCharging() == m5::Power_Class::is_charging_t::is_charging);

    if (s_state.tier == power_tier_t::TIER_0_ACTIVE && idle_ms >= IDLE_TIER1_MS) {
        s_state.tier = power_tier_t::TIER_1_IDLE;
        // Keep 80 MHz floor when USB-tethered so TinyUSB stays responsive
        int idle_mhz = on_usb ? 80 : 40;
        apply_cpu_freq(idle_mhz, idle_mhz);
        bsp_set_backlight(40);
        ESP_LOGI(TAG, "Power -> TIER_1_IDLE (%d MHz, dim)", idle_mhz);
    } else if (s_state.tier == power_tier_t::TIER_1_IDLE && !on_usb) {
        // Only auto-sleep on battery so USB-Studio/CDC stays live even at 100% battery
        if (s_flat_since_ms != 0 && (now_ms - s_flat_since_ms) >= FLAT_STILL_TIER3_MS) {
            ar_power_enter_desk_sleep(s_state.saved_page);
        } else if (idle_ms >= IDLE_TIER2_MS) {
            ar_power_enter_light_sleep();
        }
    }
}

power_state_t ar_power_get_state() {
    return s_state;
}

} // namespace stickos
