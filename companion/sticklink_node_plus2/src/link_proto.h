#pragma once

#include <cstdint>

namespace plus2 {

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

static_assert(sizeof(sl_packet_t) == 61, "sl_packet_t must be 61 bytes");

// M5StickC Plus2 (K016-P2 / ESP32-PICO-V3-02) verified hardware pins
constexpr int PLUS2_PIN_IR_TX    = 19; // Onboard IR LED (38 kHz LEDC)
constexpr int PLUS2_PIN_GROVE_TX = 32; // Grove Port.A UART TX / I2C SDA
constexpr int PLUS2_PIN_GROVE_RX = 33; // Grove Port.A UART RX / I2C SCL
constexpr int PLUS2_PIN_DAC1     = 25; // Hat True 8-bit Hardware DAC1
constexpr int PLUS2_PIN_DAC2     = 26; // Hat True 8-bit Hardware DAC2
constexpr int PLUS2_PIN_HAT_ADC  = 36; // Hat Input-only ADC1_CH0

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
    uint32_t metric1;
    uint32_t metric2;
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

} // namespace plus2
