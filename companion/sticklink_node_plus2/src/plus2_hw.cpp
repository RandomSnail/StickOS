#include "plus2_hw.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <M5Unified.h>
#include <driver/dac_oneshot.h>
#include <driver/gpio.h>
#include <driver/ledc.h>
#include <driver/uart.h>
#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_log.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <nvs.h>
#include <nvs_flash.h>

namespace plus2 {

static const char* TAG = "plus2_hw";

const char* BUILTIN_APP_TITLES[BUILTIN_APP_COUNT] = {
    "StickLink Dashboard",
    "BM8563 Clock & Beacon",
    "Tripwire Sentry",
    "IR Universal (12+)",
    "Pager & RF Range Test",
    "True Analog DAC Gen",
    "Telemetry & Bus Probe",
    "Spirit Level & dB",
    "Motion & Gyro Scope",
    "Shake Coin Toss",
    "StickCast HUD & Fob",
    "Settings & App Mgr"
};

static plus2_prefs_t     s_prefs{1, 180, 150, "StickC-Plus2", 1.75f, 74};
static uint32_t          s_app_mask = 0x0FFFu;
static plus2_dac_state_t s_dac{false, PLUS2_PIN_DAC1, 1, 100};
static uint8_t           s_sine_lut[64]{};
static uint32_t          s_dac_phase = 0;

static dac_oneshot_handle_t      s_dac1_hdl  = nullptr;
static dac_oneshot_handle_t      s_dac2_hdl  = nullptr;
static adc_oneshot_unit_handle_t s_adc1_hdl  = nullptr;
static adc_cali_handle_t         s_adc1_cali = nullptr;
static int32_t                   s_bat_mv_cache = 3850;
static uint32_t                  s_bat_last_ms  = 0;

static bool s_grove_i2c_mode = false;
static bool s_uart2_ready    = false;

static int16_t s_mic_buf[128]{};
static int     s_last_db = 35;

static void init_ir_ledc() {
    ledc_timer_config_t tcfg{};
    tcfg.speed_mode      = LEDC_LOW_SPEED_MODE;
    tcfg.duty_resolution = LEDC_TIMER_8_BIT;
    tcfg.timer_num       = LEDC_TIMER_0;
    tcfg.freq_hz         = 38000;
    tcfg.clk_cfg         = LEDC_AUTO_CLK;
    ledc_timer_config(&tcfg);

    ledc_channel_config_t ccfg{};
    ccfg.gpio_num   = PLUS2_PIN_IR_TX;
    ccfg.speed_mode = LEDC_LOW_SPEED_MODE;
    ccfg.channel    = LEDC_CHANNEL_0;
    ccfg.intr_type  = LEDC_INTR_DISABLE;
    ccfg.timer_sel  = LEDC_TIMER_0;
    ccfg.duty       = 0;
    ccfg.hpoint     = 0;
    ledc_channel_config(&ccfg);
}

static void init_dacs() {
    dac_oneshot_config_t c0{};
    c0.chan_id = DAC_CHAN_0; // GPIO 25
    dac_oneshot_new_channel(&c0, &s_dac1_hdl);

    dac_oneshot_config_t c1{};
    c1.chan_id = DAC_CHAN_1; // GPIO 26
    dac_oneshot_new_channel(&c1, &s_dac2_hdl);

    for (int i = 0; i < 64; ++i) {
        s_sine_lut[i] = static_cast<uint8_t>(127.5f + 127.0f * std::sinf(6.2831853f * i / 64.0f));
    }
}

static void init_adc() {
    adc_oneshot_unit_init_cfg_t ucfg{};
    ucfg.unit_id = ADC_UNIT_1;
    if (adc_oneshot_new_unit(&ucfg, &s_adc1_hdl) == ESP_OK) {
        adc_oneshot_chan_cfg_t ccfg{};
        ccfg.bitwidth = ADC_BITWIDTH_12;
        ccfg.atten    = ADC_ATTEN_DB_12;
        adc_oneshot_config_channel(s_adc1_hdl, ADC_CHANNEL_0, &ccfg); // GPIO 36 (Hat ADC)
        adc_oneshot_config_channel(s_adc1_hdl, ADC_CHANNEL_2, &ccfg); // GPIO 38 (Plus2 Bat / 2)

#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
        adc_cali_line_fitting_config_t cal_cfg{};
        cal_cfg.unit_id  = ADC_UNIT_1;
        cal_cfg.atten    = ADC_ATTEN_DB_12;
        cal_cfg.bitwidth = ADC_BITWIDTH_12;
        if (adc_cali_create_scheme_line_fitting(&cal_cfg, &s_adc1_cali) != ESP_OK) {
            s_adc1_cali = nullptr;
        }
#endif
    }
}

static void init_grove_uart2() {
    if (s_uart2_ready) return;
    uart_config_t ucfg{};
    ucfg.baud_rate  = 115200;
    ucfg.data_bits  = UART_DATA_8_BITS;
    ucfg.parity     = UART_PARITY_DISABLE;
    ucfg.stop_bits  = UART_STOP_BITS_1;
    ucfg.flow_ctrl  = UART_HW_FLOWCTRL_DISABLE;
    ucfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(UART_NUM_2, 512, 0, 0, nullptr, 0) == ESP_OK) {
        uart_param_config(UART_NUM_2, &ucfg);
        uart_set_pin(UART_NUM_2, PLUS2_PIN_GROVE_TX, PLUS2_PIN_GROVE_RX,
                     UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
        s_uart2_ready = true;
    }
}

static void load_prefs_nvs() {
    nvs_handle_t nh;
    if (nvs_open("plus2os", NVS_READONLY, &nh) != ESP_OK) return;

    uint8_t u8 = 0;
    if (nvs_get_u8(nh, "rot", &u8) == ESP_OK && (u8 == 1 || u8 == 3)) s_prefs.rotation = u8;
    if (nvs_get_u8(nh, "bri", &u8) == ESP_OK && u8 >= 30) s_prefs.brightness = u8;
    if (nvs_get_u8(nh, "vol", &u8) == ESP_OK) s_prefs.volume = u8;

    uint32_t u32 = 0;
    if (nvs_get_u32(nh, "appmask", &u32) == ESP_OK) s_app_mask = u32;
    s_app_mask |= (1u << APP_SETTINGS);

    int32_t i32 = 0;
    if (nvs_get_i32(nh, "s_db", &i32) == ESP_OK && i32 >= 40 && i32 <= 100) {
        s_prefs.sentry_db_thresh = static_cast<int>(i32);
    }
    if (nvs_get_i32(nh, "s_g100", &i32) == ESP_OK && i32 >= 110 && i32 <= 400) {
        s_prefs.sentry_g_thresh = i32 / 100.0f;
    }

    size_t len = sizeof(s_prefs.node_name);
    char nm[16]{};
    if (nvs_get_str(nh, "name", nm, &len) == ESP_OK && nm[0]) {
        std::snprintf(s_prefs.node_name, sizeof(s_prefs.node_name), "%s", nm);
    }
    nvs_close(nh);
}

bool hw_init() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    auto cfg = M5.config();
    cfg.clear_display  = true;
    cfg.internal_imu   = true;
    cfg.internal_rtc   = true;
    cfg.internal_mic   = true;
    cfg.internal_spk   = true;
    cfg.fallback_board = m5::board_t::board_M5StickCPlus2;
    M5.begin(cfg);

    load_prefs_nvs();
    M5.Display.setRotation(s_prefs.rotation);
    M5.Display.setBrightness(s_prefs.brightness);
    M5.Speaker.setVolume(s_prefs.volume);
    M5.Mic.end();

    init_ir_ledc();
    init_dacs();
    init_adc();
    init_grove_uart2();

    ESP_LOGI(TAG, "M5StickC Plus2 HW ready (%dx%d)", M5.Display.width(), M5.Display.height());
    return true;
}

uint32_t hw_millis() {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

plus2_prefs_t& hw_prefs() { return s_prefs; }

void hw_prefs_save() {
    s_app_mask |= (1u << APP_SETTINGS);
    nvs_handle_t nh;
    if (nvs_open("plus2os", NVS_READWRITE, &nh) != ESP_OK) return;
    nvs_set_u8(nh, "rot", s_prefs.rotation);
    nvs_set_u8(nh, "bri", s_prefs.brightness);
    nvs_set_u8(nh, "vol", s_prefs.volume);
    nvs_set_u32(nh, "appmask", s_app_mask);
    nvs_set_i32(nh, "s_db", s_prefs.sentry_db_thresh);
    nvs_set_i32(nh, "s_g100", static_cast<int32_t>(s_prefs.sentry_g_thresh * 100.0f));
    nvs_set_str(nh, "name", s_prefs.node_name);
    nvs_commit(nh);
    nvs_close(nh);
}

uint32_t hw_app_mask_get() { return s_app_mask | (1u << APP_SETTINGS); }

void hw_app_mask_set(uint32_t mask) {
    s_app_mask = mask | (1u << APP_SETTINGS);
    hw_prefs_save();
}

void hw_tone(uint32_t freq_hz, uint32_t dur_ms) {
    if (s_prefs.volume == 0 || freq_hz == 0 || dur_ms == 0) return;
    if (M5.Mic.isEnabled()) M5.Mic.end();
    M5.Speaker.tone(static_cast<float>(freq_hz), dur_ms);
}

int hw_mic_sample_db() {
    if (!M5.Mic.isEnabled()) M5.Mic.begin();
    if (!M5.Mic.record(s_mic_buf, 128, 16000)) return s_last_db;
    int64_t sum = 0;
    for (int i = 0; i < 128; ++i) sum += s_mic_buf[i];
    float mean = sum / 128.0f;
    double sq = 0.0;
    for (int i = 0; i < 128; ++i) {
        float v = s_mic_buf[i] - mean;
        sq += v * v;
    }
    float rms = std::sqrtf(static_cast<float>(sq / 128.0));
    float db  = (rms > 1.0f) ? (20.0f * std::log10f(rms / 32768.0f) + 96.0f) : 25.0f;
    int idb = static_cast<int>(db);
    if (idb < 25) idb = 25;
    if (idb > 105) idb = 105;
    s_last_db = idb;
    return s_last_db;
}

bool hw_mic_read_fft(uint8_t* bins32, uint32_t* peak_hz, uint32_t* db_x10) {
    if (!M5.Mic.isEnabled()) M5.Mic.begin();
    if (!M5.Mic.record(s_mic_buf, 128, 16000)) return false;

    float mean = 0.0f;
    for (int i = 0; i < 64; ++i) mean += s_mic_buf[i];
    mean /= 64.0f;

    float sq = 0.0f;
    float x[64];
    for (int i = 0; i < 64; ++i) {
        float v = (s_mic_buf[i] - mean) / 32768.0f;
        sq += v * v;
        float win = 0.5f - 0.5f * std::cosf(6.2831853f * i / 63.0f);
        x[i] = v * win;
    }
    float rms = std::sqrtf(sq / 64.0f);
    float db  = (rms > 0.00003f) ? (20.0f * std::log10f(rms) + 96.0f) : 25.0f;
    if (db < 25.0f) db = 25.0f;
    if (db > 105.0f) db = 105.0f;
    s_last_db = static_cast<int>(db);

    int max_bin = 1;
    float max_mag = 0.0f;
    for (int k = 0; k < 32; ++k) {
        float re = 0.0f, im = 0.0f;
        float w = 6.2831853f * k / 64.0f;
        for (int n = 0; n < 64; ++n) {
            re += x[n] * std::cosf(w * n);
            im -= x[n] * std::sinf(w * n);
        }
        float mag = std::sqrtf(re * re + im * im) * 18.0f;
        if (k >= 1 && mag > max_mag) { max_mag = mag; max_bin = k; }
        int v = static_cast<int>(mag * 255.0f);
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        if (bins32) bins32[k] = static_cast<uint8_t>(v);
    }
    if (peak_hz) *peak_hz = static_cast<uint32_t>(max_bin * 250); // 16000 / 64 = 250 Hz/bin
    if (db_x10)  *db_x10  = static_cast<uint32_t>(db * 10.0f);
    return true;
}

void hw_mic_stop() {
    if (M5.Mic.isEnabled()) M5.Mic.end();
}

uint32_t hw_rtc_get_epoch() {
    auto dt = M5.Rtc.getDateTime();
    if (dt.date.year < 2024 || dt.date.year > 2099) return 0;
    struct tm t{};
    t.tm_year = dt.date.year - 1900;
    t.tm_mon  = dt.date.month - 1;
    t.tm_mday = dt.date.date;
    t.tm_hour = dt.time.hours;
    t.tm_min  = dt.time.minutes;
    t.tm_sec  = dt.time.seconds;
    time_t ep = mktime(&t);
    return (ep > 1700000000) ? static_cast<uint32_t>(ep) : 0;
}

void hw_rtc_set_epoch(uint32_t epoch) {
    if (epoch < 1700000000u) return;
    time_t ep = static_cast<time_t>(epoch);
    struct tm* t = gmtime(&ep);
    if (!t) return;
    m5::rtc_datetime_t dt{};
    dt.date.year    = t->tm_year + 1900;
    dt.date.month   = t->tm_mon + 1;
    dt.date.date    = t->tm_mday;
    dt.date.weekDay = t->tm_wday;
    dt.time.hours   = t->tm_hour;
    dt.time.minutes = t->tm_min;
    dt.time.seconds = t->tm_sec;
    M5.Rtc.setDateTime(dt);
}

static inline void ir_mark(uint32_t us) {
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 85);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
    esp_rom_delay_us(us);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

void hw_ir_send_nec(uint8_t addr, uint8_t cmd) {
    uint32_t frame = static_cast<uint32_t>(addr) |
                     (static_cast<uint32_t>(static_cast<uint8_t>(~addr)) << 8) |
                     (static_cast<uint32_t>(cmd) << 16) |
                     (static_cast<uint32_t>(static_cast<uint8_t>(~cmd)) << 24);
    ir_mark(9000);
    esp_rom_delay_us(4500);
    for (int i = 0; i < 32; ++i) {
        ir_mark(560);
        esp_rom_delay_us(((frame >> i) & 1u) ? 1690 : 560);
    }
    ir_mark(560);
}

void hw_ir_send_samsung(uint8_t addr, uint8_t cmd) {
    uint32_t frame = static_cast<uint32_t>(addr) |
                     (static_cast<uint32_t>(addr) << 8) |
                     (static_cast<uint32_t>(cmd) << 16) |
                     (static_cast<uint32_t>(static_cast<uint8_t>(~cmd)) << 24);
    ir_mark(4500);
    esp_rom_delay_us(4500);
    for (int i = 0; i < 32; ++i) {
        ir_mark(560);
        esp_rom_delay_us(((frame >> i) & 1u) ? 1690 : 560);
    }
    ir_mark(560);
}

void hw_ir_send_sony12(uint8_t cmd7, uint8_t addr5) {
    uint16_t frame = static_cast<uint16_t>(cmd7 & 0x7Fu) |
                     static_cast<uint16_t>((addr5 & 0x1Fu) << 7);
    for (int r = 0; r < 3; ++r) {
        ir_mark(2400);
        esp_rom_delay_us(600);
        for (int i = 0; i < 12; ++i) {
            ir_mark(((frame >> i) & 1u) ? 1200 : 600);
            esp_rom_delay_us(600);
        }
        esp_rom_delay_us(20000);
    }
}

void hw_ir_send_raw(const uint16_t* us_buf, uint32_t count) {
    if (!us_buf || count == 0) return;
    if (count > 256) count = 256;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t d = us_buf[i];
        if (d > 20000) d = 20000;
        if ((i & 1u) == 0) ir_mark(d);
        else esp_rom_delay_us(d);
    }
}

plus2_dac_state_t& hw_dac_state() { return s_dac; }

static void dac_write_pin(uint8_t pin, uint8_t val) {
    dac_oneshot_handle_t h = (pin == PLUS2_PIN_DAC2) ? s_dac2_hdl : s_dac1_hdl;
    if (h) dac_oneshot_output_voltage(h, val);
}

void hw_dac_set(uint8_t pin, uint8_t wave, uint32_t val, bool enable) {
    if (s_dac.pin != pin) dac_write_pin(s_dac.pin, 0);
    s_dac.pin     = (pin == PLUS2_PIN_DAC2) ? PLUS2_PIN_DAC2 : PLUS2_PIN_DAC1;
    s_dac.wave    = (wave > 4) ? 1 : wave;
    s_dac.val     = val;
    s_dac.enabled = enable;
    if (!enable) dac_write_pin(s_dac.pin, 0);
}

void hw_dac_stop() {
    s_dac.enabled = false;
    dac_write_pin(PLUS2_PIN_DAC1, 0);
    dac_write_pin(PLUS2_PIN_DAC2, 0);
}

void hw_dac_pump() {
    if (!s_dac.enabled) return;
    if (s_dac.wave == 0) {
        uint32_t v = (s_dac.val > 3300u) ? 3300u : s_dac.val;
        dac_write_pin(s_dac.pin, static_cast<uint8_t>((v * 255u) / 3300u));
        return;
    }
    s_dac_phase = (s_dac_phase + 1u) & 63u;
    uint8_t s = 128;
    if (s_dac.wave == 1)      s = s_sine_lut[s_dac_phase];
    else if (s_dac.wave == 2) s = (s_dac_phase < 32) ? (s_dac_phase * 8) : ((63 - s_dac_phase) * 8);
    else if (s_dac.wave == 3) s = static_cast<uint8_t>(s_dac_phase * 4);
    else                      s = (s_dac_phase < 32) ? 255 : 0;
    dac_write_pin(s_dac.pin, s);
}

static int32_t adc1_read_chan_mv(adc_channel_t ch) {
    if (!s_adc1_hdl) return 0;
    int32_t acc = 0;
    int good = 0;
    for (int i = 0; i < 4; ++i) {
        int raw = 0;
        if (adc_oneshot_read(s_adc1_hdl, ch, &raw) == ESP_OK) {
            int mv = 0;
            if (s_adc1_cali && adc_cali_raw_to_voltage(s_adc1_cali, raw, &mv) == ESP_OK) {
                acc += mv;
            } else {
                acc += (raw * 3150) / 4095;
            }
            good++;
        }
    }
    return good ? (acc / good) : 0;
}

int32_t hw_battery_mv() {
    uint32_t now = hw_millis();
    if (s_bat_last_ms == 0 || (now - s_bat_last_ms) >= 500) {
        int32_t v = adc1_read_chan_mv(ADC_CHANNEL_2) * 2; // Plus2 G38 has 1/2 resistor divider
        if (v > 1000) s_bat_mv_cache = v;
        s_bat_last_ms = now;
    }
    return s_bat_mv_cache;
}

int32_t hw_battery_pct() {
    int32_t mv = hw_battery_mv();
    int32_t pct = ((mv - 3300) * 100) / (4150 - 3300);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return pct;
}

int32_t hw_hat_adc_mv() {
    return adc1_read_chan_mv(ADC_CHANNEL_0);
}

bool hw_pwm_set(int gpio, uint32_t freq_hz, uint32_t duty_permille) {
    // Allow safe external pins only (Hat G0, G25, G26, Grove G32, G33)
    if (gpio != 0 && gpio != 25 && gpio != 26 && gpio != 32 && gpio != 33) return false;
    if (freq_hz == 0 || duty_permille == 0) {
        ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 0);
        return true;
    }
    if (freq_hz > 40000) freq_hz = 40000;
    if (duty_permille > 1000) duty_permille = 1000;

    ledc_timer_config_t tcfg{};
    tcfg.speed_mode      = LEDC_LOW_SPEED_MODE;
    tcfg.duty_resolution = LEDC_TIMER_10_BIT;
    tcfg.timer_num       = LEDC_TIMER_1;
    tcfg.freq_hz         = freq_hz;
    tcfg.clk_cfg         = LEDC_AUTO_CLK;
    if (ledc_timer_config(&tcfg) != ESP_OK) return false;

    ledc_channel_config_t ccfg{};
    ccfg.gpio_num   = gpio;
    ccfg.speed_mode = LEDC_LOW_SPEED_MODE;
    ccfg.channel    = LEDC_CHANNEL_1;
    ccfg.intr_type  = LEDC_INTR_DISABLE;
    ccfg.timer_sel  = LEDC_TIMER_1;
    ccfg.duty       = (duty_permille * 1023u) / 1000u;
    ccfg.hpoint     = 0;
    return ledc_channel_config(&ccfg) == ESP_OK;
}

void hw_grove_set_i2c_mode(bool i2c_on) {
    if (s_grove_i2c_mode == i2c_on) return;
    if (i2c_on) {
        if (s_uart2_ready) {
            uart_driver_delete(UART_NUM_2);
            s_uart2_ready = false;
        }
        // Use M5.Ex_I2C on I2C_NUM_0 (leaves M5.In_I2C on I2C_NUM_1 untouched for BM8563 & MPU6886!)
        if (M5.Ex_I2C.begin(I2C_NUM_0, PLUS2_PIN_GROVE_TX, PLUS2_PIN_GROVE_RX)) {
            s_grove_i2c_mode = true;
        } else {
            init_grove_uart2();
        }
    } else {
        M5.Ex_I2C.release();
        s_grove_i2c_mode = false;
        init_grove_uart2();
    }
}

bool hw_grove_is_i2c_mode() { return s_grove_i2c_mode; }

int hw_grove_i2c_scan(uint8_t* out_addrs, int max_addrs) {
    hw_grove_set_i2c_mode(true);
    int found = 0;
    for (uint8_t a = 8; a < 120 && found < max_addrs; ++a) {
        if (M5.Ex_I2C.scanID(a)) {
            out_addrs[found++] = a;
        }
    }
    return found;
}

bool hw_grove_i2c_xfer(uint8_t addr, const uint8_t* tx, size_t tx_len,
                       uint8_t* rx, size_t rx_len) {
    hw_grove_set_i2c_mode(true);
    bool ok = false;
    if (tx && tx_len > 0 && rx && rx_len > 0) {
        if (M5.Ex_I2C.start(addr, false, 100000)) {
            ok = M5.Ex_I2C.write(tx, tx_len) &&
                 M5.Ex_I2C.restart(addr, true, 100000) &&
                 M5.Ex_I2C.read(rx, rx_len);
            M5.Ex_I2C.stop();
        }
    } else if (tx && tx_len > 0) {
        if (M5.Ex_I2C.start(addr, false, 100000)) {
            ok = M5.Ex_I2C.write(tx, tx_len);
            M5.Ex_I2C.stop();
        }
    } else if (rx && rx_len > 0) {
        if (M5.Ex_I2C.start(addr, true, 100000)) {
            ok = M5.Ex_I2C.read(rx, rx_len);
            M5.Ex_I2C.stop();
        }
    }
    return ok;
}

int hw_grove_uart_write(const uint8_t* data, size_t len) {
    if (s_grove_i2c_mode || !s_uart2_ready || !data || len == 0) return 0;
    return uart_write_bytes(UART_NUM_2, data, len);
}

int hw_grove_uart_read(uint8_t* out, size_t max_len, uint32_t timeout_ms) {
    if (s_grove_i2c_mode || !s_uart2_ready || !out || max_len == 0) return 0;
    return uart_read_bytes(UART_NUM_2, out, max_len, pdMS_TO_TICKS(timeout_ms));
}

} // namespace plus2
