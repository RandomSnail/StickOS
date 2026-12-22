#pragma once

#include <cstdint>
#include <driver/gpio.h>

namespace stickos {

// Verified M5StickS3 (K150 / ESP32-S3-PICO-1-N8R8) Pin Constants
constexpr gpio_num_t PIN_IR_TX      = GPIO_NUM_46;
constexpr gpio_num_t PIN_IR_RX      = GPIO_NUM_42;
constexpr gpio_num_t PIN_BTN_A      = GPIO_NUM_11; // Front / KEY1
constexpr gpio_num_t PIN_BTN_B      = GPIO_NUM_12; // Side  / KEY2
constexpr gpio_num_t PIN_GROVE_SDA  = GPIO_NUM_9;
constexpr gpio_num_t PIN_GROVE_SCL  = GPIO_NUM_10;
constexpr gpio_num_t PIN_INT_SDA    = GPIO_NUM_47;
constexpr gpio_num_t PIN_INT_SCL    = GPIO_NUM_48;

struct bsp_imu_t {
    bool  valid;
    float ax, ay, az;       // g
    float gx, gy, gz;       // deg/s
    float pitch_deg;
    float roll_deg;
    bool  is_flat;          // |az| near 1g and tilt < 12 deg
    bool  is_still;         // gyro magnitude < threshold
};

struct bsp_power_t {
    int32_t battery_mv;
    int32_t battery_pct;
    bool    is_charging;
    bool    ext_5v_on;
};

bool        bsp_init();
const char* bsp_get_board_name();
bsp_imu_t   bsp_read_imu();
bsp_power_t bsp_read_power();

bool        bsp_speaker_set_enabled(bool enabled);
bool        bsp_speaker_is_enabled();
void        bsp_speaker_chime();

void        bsp_set_backlight(uint8_t level);
void        bsp_set_ext_5v(bool enabled);
void        bsp_set_rotation(uint8_t rot);
uint8_t     bsp_get_rotation();

// NVS-persisted user preferences
void        bsp_set_brightness_pref(uint8_t level);
uint8_t     bsp_get_brightness_pref();
void        bsp_set_volume_pref(uint8_t vol);
uint8_t     bsp_get_volume_pref();
void        bsp_set_auto_sleep_pref(bool enabled);
bool        bsp_get_auto_sleep_pref();
void        bsp_set_tilt_scroll_pref(bool enabled);
bool        bsp_get_tilt_scroll_pref();

// Global NVS-persisted Wi-Fi STA credentials (used by all Wi-Fi cartridges as fallback)
void        bsp_set_wifi_creds(const char* ssid, const char* pass);
bool        bsp_get_wifi_creds(char* out_ssid, size_t smax, char* out_pass, size_t pmax);

} // namespace stickos
