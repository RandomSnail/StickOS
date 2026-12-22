#pragma once

#include <cstddef>
#include <cstdint>

namespace stickos {

constexpr int STICKLINK_MAX_PEERS = 8;

enum class sl_cmd_t : uint8_t {
    BEACON      = 0x01,
    PING        = 0x02,
    PONG        = 0x03,
    BEEP        = 0x04,
    IR_NEC      = 0x05,
    TEXT        = 0x06,
    TIME_SYNC   = 0x07, // arg1 = unix_ts from Plus2 BM8563 RTC
    TELEMETRY   = 0x08, // arg1 = (db<<16)|mv, arg2 = (pitch_deg<<16)|(roll_deg&0xFFFF)
    ALERT       = 0x09, // Motion/Sound Sentry tripwire alert
    HUD_PUSH    = 0x0A, // StickCast wireless 2nd screen status card
    DAC_SET     = 0x0B, // arg1 = (pin<<16)|wave_mode, arg2 = freq_hz_or_mv
    IR_RAW_TX   = 0x0C,
    GPIO_BRIDGE = 0x0D
};

struct sl_peer_t {
    bool     valid;
    bool     is_wired;       // false = ESP-NOW RF, true = Grove-Link UART
    uint8_t  mac[6];
    char     name[16];
    uint8_t  battery_pct;
    int8_t   rssi;
    uint32_t last_seen_ms;
    char     last_msg[32];
};

bool ar_sticklink_start(bool enable_grove_uart);
void ar_sticklink_stop();
bool ar_sticklink_is_active();

// Safe Grove-Link TX/RX crossover swap (G9/G10 <-> G10/G9) with EXT_5V ALWAYS OFF!
bool ar_sticklink_toggle_grove_swap();
bool ar_sticklink_is_grove_swapped();

// Send command to peer index (-1 = broadcast over ESP-NOW + Grove UART)
bool ar_sticklink_send_beacon();
bool ar_sticklink_send_cmd(int peer_idx, sl_cmd_t cmd, uint32_t arg1, uint32_t arg2, const char* text);

int  ar_sticklink_get_peers(sl_peer_t* out_arr, int max_peers);
void ar_sticklink_poll_wired(); // Pumps Grove UART RX frames

} // namespace stickos
