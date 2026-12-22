#pragma once

#include <cstddef>
#include <cstdint>

namespace stickos {

// --- 1. CC1101 Sub-GHz Driver (Hat2 SPI3 CS1=G1, GDO0=G3) ---
struct exp_cc1101_info_t {
    bool    present;
    uint8_t partnum;
    uint8_t version;
};

struct exp_cc1101_sweep_t {
    bool     ok;
    uint32_t center_khz;
    uint32_t peak_khz;
    int32_t  peak_dbm;
    int8_t   bins_dbm[32]; // 32 frequency bins around center_khz
};

exp_cc1101_info_t  ar_exp_cc1101_probe();
exp_cc1101_sweep_t ar_exp_cc1101_sweep(uint8_t band_idx); // 0=315, 1=433.92, 2=868.35, 3=915 MHz
// Captures OOK edge durations (us) on GDO0=G3 into out_us[max_edges]; returns edge count
int                ar_exp_cc1101_capture_ook(uint8_t band_idx, uint16_t* out_us, int max_edges, uint32_t timeout_ms);

// --- 2. PN532 13.56 MHz NFC Driver (Grove I2C 0x24) ---
struct exp_pn532_fw_t {
    bool    present;
    uint8_t ic;
    uint8_t ver;
    uint8_t rev;
    uint8_t support;
};

struct exp_pn532_tag_t {
    bool     found;
    uint8_t  uid[10];
    uint8_t  uid_len;
    uint16_t atqa;
    uint8_t  sak;
};

exp_pn532_fw_t  ar_exp_pn532_probe();
exp_pn532_tag_t ar_exp_pn532_poll_iso14443a();

// --- 3. SX1262 LoRa (CS1=G1, DIO1=G3, BUSY=G8) + Hat2 NMEA GPS (UART2 G43/G44) ---
struct exp_gps_fix_t {
    bool    uart_active;
    bool    has_fix;
    uint8_t sats;
    float   lat_deg;
    float   lon_deg;
    float   alt_m;
    float   speed_kmh;
    uint32_t nmea_lines;
};

struct exp_lora_state_t {
    bool     present;
    uint32_t freq_mhz;
    uint32_t tx_count;
    uint32_t rx_count;
    int16_t  last_rssi;
    char     last_rx[32];
};

bool             ar_exp_lora_gps_start(uint32_t gps_baud = 9600, uint32_t lora_mhz = 868);
void             ar_exp_lora_gps_stop();
bool             ar_exp_lora_gps_is_active();
void             ar_exp_lora_gps_poll(exp_gps_fix_t* out_gps, exp_lora_state_t* out_lora);
bool             ar_exp_lora_send(const char* text);

// --- 4. MLX90640 32x24 Thermal IR Camera Driver (Grove I2C 0x33) ---
constexpr int MLX_W      = 32;
constexpr int MLX_H      = 24;
constexpr int MLX_PIXELS = MLX_W * MLX_H; // 768

struct exp_mlx_frame_t {
    bool    ok;
    int16_t min_c10;    // tenths of deg C (e.g. 245 = 24.5 C)
    int16_t max_c10;
    int16_t center_c10;
    int16_t amb_c10;
};

bool            ar_exp_mlx_probe();
exp_mlx_frame_t ar_exp_mlx_read_frame(int16_t* out_temps_c10 /* 768 entries */);

// Release any active expansion peripherals (called on cartridge exit / kill chord)
void ar_exp_release_all();

} // namespace stickos
