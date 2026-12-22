#pragma once

#include <Arduino.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <time.h>

// Must match StickOS src/kernel/ar_sticklink.cpp wire format byte-for-byte (60 bytes)
constexpr uint16_t SL_MAGIC   = 0x534Cu; // "SL"
constexpr uint8_t  SL_VERSION = 1;

enum : uint8_t {
    SL_CMD_BEACON      = 0x01,
    SL_CMD_PING        = 0x02,
    SL_CMD_PONG        = 0x03,
    SL_CMD_BEEP        = 0x04,
    SL_CMD_IR_NEC      = 0x05,
    SL_CMD_TEXT        = 0x06,
    SL_CMD_TIME_SYNC   = 0x07, // arg1 = unix_ts from Plus2 BM8563 RTC
    SL_CMD_TELEMETRY   = 0x08, // arg1 = (db<<16)|mv, arg2 = (pitch_deg<<16)|(roll_deg&0xFFFF)
    SL_CMD_ALERT       = 0x09, // Sentry tripwire alert
    SL_CMD_HUD_PUSH    = 0x0A, // StickCast wireless 2nd screen status card
    SL_CMD_DAC_SET     = 0x0B, // arg1 = (pin<<16)|wave_mode, arg2 = freq_hz_or_mv
    SL_CMD_IR_RAW_TX   = 0x0C,
    SL_CMD_GPIO_BRIDGE = 0x0D
};

struct __attribute__((packed)) sl_packet_t {
    uint16_t magic;
    uint8_t  version;
    uint8_t  cmd;
    char     name[16];
    uint8_t  battery_pct;
    uint32_t arg1;
    uint32_t arg2;
    char     text[32];
};

// M5StickC Plus2 verified hardware pins
constexpr int PLUS2_PIN_IR_TX    = 19; // Onboard IR LED (38 kHz LEDC)
constexpr int PLUS2_PIN_GROVE_TX = 32; // Grove Port.A UART TX / I2C SDA
constexpr int PLUS2_PIN_GROVE_RX = 33; // Grove Port.A UART RX / I2C SCL
constexpr int PLUS2_PIN_DAC1     = 25; // Hat True 8-bit Hardware DAC1
constexpr int PLUS2_PIN_DAC2     = 26; // Hat True 8-bit Hardware DAC2
constexpr int PLUS2_PIN_HAT_ADC  = 36; // Hat Input-only ADC

struct plus2_prefs_t {
    uint8_t rotation;
    uint8_t brightness;
    uint8_t volume;
    char    node_name[16];
    float   sentry_g_thresh;
    int     sentry_db_thresh;
};

struct plus2_hud_card_t {
    bool     valid;
    uint32_t metric1; // e.g. battery % or value
    uint32_t metric2; // e.g. uptime sec
    char     title[32];
    char     hub[18];
    uint32_t rx_ms;
};

struct plus2_dac_state_t {
    bool     enabled;
    uint8_t  pin;      // 25 or 26
    uint8_t  wave;     // 0=DC, 1=SINE, 2=TRI, 3=SAW, 4=SQ
    uint32_t val;      // mV for DC (0..3300), Hz for waves (10..500)
};

// --- Multi-Protocol IR TX Helpers (GPIO 19, 38 kHz LEDC Ch 0) ---
inline void plus2_ir_init() {
    ledcSetup(0, 38000, 8);
    ledcAttachPin(PLUS2_PIN_IR_TX, 0);
    ledcWrite(0, 0);
}

inline void plus2_ir_mark(uint32_t us) {
    ledcWrite(0, 85); // ~33% duty @ 38 kHz
    delayMicroseconds(us);
    ledcWrite(0, 0);
}

inline void plus2_ir_send_nec(uint8_t addr, uint8_t cmd) {
    uint32_t frame = (uint32_t)addr |
                     ((uint32_t)(uint8_t)(~addr) << 8) |
                     ((uint32_t)cmd << 16) |
                     ((uint32_t)(uint8_t)(~cmd) << 24);
    plus2_ir_mark(9000);
    delayMicroseconds(4500);
    for (int i = 0; i < 32; ++i) {
        plus2_ir_mark(560);
        delayMicroseconds(((frame >> i) & 1u) ? 1690 : 560);
    }
    plus2_ir_mark(560);
}

inline void plus2_ir_send_samsung(uint8_t addr, uint8_t cmd) {
    uint32_t frame = (uint32_t)addr | ((uint32_t)addr << 8) |
                     ((uint32_t)cmd << 16) | ((uint32_t)(uint8_t)(~cmd) << 24);
    plus2_ir_mark(4500);
    delayMicroseconds(4500);
    for (int i = 0; i < 32; ++i) {
        plus2_ir_mark(560);
        delayMicroseconds(((frame >> i) & 1u) ? 1690 : 560);
    }
    plus2_ir_mark(560);
}

inline void plus2_ir_send_sony12(uint8_t cmd7, uint8_t addr5) {
    uint16_t frame = (uint16_t)(cmd7 & 0x7Fu) | ((uint16_t)(addr5 & 0x1Fu) << 7);
    for (int r = 0; r < 3; ++r) {
        plus2_ir_mark(2400);
        delayMicroseconds(600);
        for (int i = 0; i < 12; ++i) {
            plus2_ir_mark(((frame >> i) & 1u) ? 1200 : 600);
            delayMicroseconds(600);
        }
        delay(20);
    }
}

// --- BM8563 Hardware RTC -> Unix Epoch Helper ---
inline uint32_t plus2_rtc_get_epoch() {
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

inline void plus2_rtc_set_epoch(uint32_t epoch) {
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
