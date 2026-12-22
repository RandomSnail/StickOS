#pragma once

#include <cstdint>

namespace stickos {

enum class cu_state_t : uint8_t {
    OFF = 0,
    SCANNING,
    CONNECTING,
    DISCOVERING,
    READY,
    ERROR
};

struct cu_status_t {
    cu_state_t state;
    bool       is_reader_mode;
    uint8_t    active_slot;      // 0..7
    uint8_t    fw_major;
    uint8_t    fw_minor;
    uint16_t   battery_mv;
    uint8_t    battery_pct;
    char       device_name[24];
    char       slot_nick[24];    // Nickname of currently active slot
};

struct cu_tag_scan_t {
    bool     found;
    bool     is_lf;              // false = HF ISO14443A, true = LF EM410x
    uint8_t  uid_len;
    uint8_t  uid[10];
    uint16_t atqa;
    uint8_t  sak;
};

bool        ar_chameleon_start(); // Acquires WIRELESS profile, starts NimBLE Central & auto-scans
void        ar_chameleon_stop();  // Cleanly disconnects & stops NimBLE to reclaim internal SRAM
bool        ar_chameleon_is_active();

cu_status_t ar_chameleon_get_status();
bool        ar_chameleon_refresh_info();
bool        ar_chameleon_set_slot(uint8_t slot_0_to_7);
bool        ar_chameleon_set_mode(bool reader_mode);
bool        ar_chameleon_scan_hf(cu_tag_scan_t* out);
bool        ar_chameleon_scan_lf(cu_tag_scan_t* out);
int32_t     ar_chameleon_raw_cmd(uint16_t cmd_id, const uint8_t* tx, uint16_t tx_len,
                                 uint8_t* rx_out, uint16_t rx_max, uint16_t* out_status);

} // namespace stickos
