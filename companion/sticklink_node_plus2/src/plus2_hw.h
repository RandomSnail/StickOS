#pragma once

#include "link_proto.h"

#include <cstddef>
#include <cstdint>

namespace plus2 {

constexpr int BUILTIN_APP_COUNT = 12;

enum BuiltinAppId : int {
    APP_LAUNCHER  = -1,
    APP_LINK      = 0,
    APP_CLOCK     = 1,
    APP_SENTRY    = 2,
    APP_IR        = 3,
    APP_RANGE     = 4,
    APP_DAC       = 5,
    APP_TELEMETRY = 6,
    APP_LEVEL_DB  = 7,
    APP_MOTION    = 8,
    APP_COIN      = 9,
    APP_STICKCAST = 10,
    APP_SETTINGS  = 11
};

extern const char* BUILTIN_APP_TITLES[BUILTIN_APP_COUNT];

bool     hw_init();
uint32_t hw_millis();

// NVS Preferences & Built-in App Visibility Mask
plus2_prefs_t& hw_prefs();
void           hw_prefs_save();
uint32_t       hw_app_mask_get();
void           hw_app_mask_set(uint32_t mask);

// Audio (auto-stops SPM1423 mic before playing G2 passive buzzer)
void hw_tone(uint32_t freq_hz, uint32_t dur_ms);
int  hw_mic_sample_db();
bool hw_mic_read_fft(uint8_t* bins32, uint32_t* peak_hz, uint32_t* db_x10);
void hw_mic_stop();

// BM8563 Hardware RTC
uint32_t hw_rtc_get_epoch();
void     hw_rtc_set_epoch(uint32_t epoch);

// Multi-Protocol IR TX (GPIO 19, 38 kHz LEDC)
void hw_ir_send_nec(uint8_t addr, uint8_t cmd);
void hw_ir_send_samsung(uint8_t addr, uint8_t cmd);
void hw_ir_send_sony12(uint8_t cmd7, uint8_t addr5);
void hw_ir_send_raw(const uint16_t* us_buf, uint32_t count);

// True 8-Bit Hardware DAC (G25 / G26)
plus2_dac_state_t& hw_dac_state();
void               hw_dac_set(uint8_t pin, uint8_t wave, uint32_t val, bool enable);
void               hw_dac_stop();
void               hw_dac_pump();

// Hat ADC (G36), Battery ADC (G38), & PWM (LEDC)
int32_t hw_battery_mv();
int32_t hw_battery_pct();
int32_t hw_hat_adc_mv();
bool    hw_pwm_set(int gpio, uint32_t freq_hz, uint32_t duty_permille);

// Grove Port.A (G32/G33): Mutual-exclusion UART2 (StickLink) <-> I2C Master
void hw_grove_set_i2c_mode(bool i2c_on);
bool hw_grove_is_i2c_mode();
int  hw_grove_i2c_scan(uint8_t* out_addrs, int max_addrs);
bool hw_grove_i2c_xfer(uint8_t addr, const uint8_t* tx, size_t tx_len,
                       uint8_t* rx, size_t rx_len);
int  hw_grove_uart_write(const uint8_t* data, size_t len);
int  hw_grove_uart_read(uint8_t* out, size_t max_len, uint32_t timeout_ms);

} // namespace plus2
