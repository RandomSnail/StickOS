#include "ar_exp_drivers.h"

#include "kernel/ar_bus.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <driver/gpio.h>
#include <driver/uart.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace stickos {

static const char* TAG = "ar_exp";

// ============================================================================
// 1. CC1101 Sub-GHz Driver (Hat2 SPI3 CS1=G1, GDO0=G3)
// ============================================================================
static constexpr uint8_t CC_SRES    = 0x30;
static constexpr uint8_t CC_SRX     = 0x34;
static constexpr uint8_t CC_SIDLE   = 0x36;
static constexpr uint8_t CC_FREQ2   = 0x0D;
static constexpr uint8_t CC_FREQ1   = 0x0E;
static constexpr uint8_t CC_FREQ0   = 0x0F;
static constexpr uint8_t CC_MDMCFG4 = 0x10;
static constexpr uint8_t CC_MDMCFG3 = 0x11;
static constexpr uint8_t CC_MDMCFG2 = 0x12;
static constexpr uint8_t CC_MCSM0   = 0x18;
static constexpr uint8_t CC_IOCFG0  = 0x02;
static constexpr uint8_t CC_PARTNUM = 0x30;
static constexpr uint8_t CC_VERSION = 0x31;
static constexpr uint8_t CC_RSSI    = 0x34;

static bool cc_strobe(uint8_t cmd) {
    uint8_t rx = 0;
    return ar_bus_spi_xfer(1, 4000000, 0, &cmd, &rx, 1);
}

static bool cc_write_reg(uint8_t reg, uint8_t val) {
    uint8_t tx[2] = {static_cast<uint8_t>(reg & 0x3F), val};
    uint8_t rx[2]{};
    return ar_bus_spi_xfer(1, 4000000, 0, tx, rx, 2);
}

static bool cc_read_status(uint8_t reg, uint8_t* out) {
    uint8_t tx[2] = {static_cast<uint8_t>((reg & 0x3F) | 0xC0), 0x00};
    uint8_t rx[2]{};
    if (!ar_bus_spi_xfer(1, 4000000, 0, tx, rx, 2)) return false;
    *out = rx[1];
    return true;
}

static void cc_set_freq_khz(uint32_t khz) {
    // f_carrier = (f_xosc / 2^16) * FREQ, f_xosc = 26000 kHz
    uint64_t fword = (static_cast<uint64_t>(khz) << 16) / 26000ULL;
    cc_write_reg(CC_FREQ2, static_cast<uint8_t>((fword >> 16) & 0xFF));
    cc_write_reg(CC_FREQ1, static_cast<uint8_t>((fword >> 8) & 0xFF));
    cc_write_reg(CC_FREQ0, static_cast<uint8_t>(fword & 0xFF));
}

static int8_t cc_raw_rssi_to_dbm(uint8_t raw) {
    int r = (raw >= 128) ? ((static_cast<int>(raw) - 256) / 2 - 74)
                         : (static_cast<int>(raw) / 2 - 74);
    if (r < -120) r = -120;
    if (r > -10)  r = -10;
    return static_cast<int8_t>(r);
}

static uint32_t band_center_khz(uint8_t band_idx) {
    switch (band_idx & 3) {
        case 0:  return 315000;
        case 1:  return 433920;
        case 2:  return 868350;
        default: return 915000;
    }
}

exp_cc1101_info_t ar_exp_cc1101_probe() {
    exp_cc1101_info_t info{};
    uint8_t p = 0xFF, v = 0xFF;
    if (!cc_read_status(CC_PARTNUM, &p) || !cc_read_status(CC_VERSION, &v)) {
        return info;
    }
    info.partnum = p;
    info.version = v;
    info.present = (p == 0x00 && (v == 0x14 || v == 0x04 || v == 0x17));
    if (info.present) {
        cc_strobe(CC_SRES);
        vTaskDelay(pdMS_TO_TICKS(2));
        cc_write_reg(CC_MCSM0, 0x18);   // Auto-calibrate from IDLE->RX/TX
        cc_write_reg(CC_MDMCFG4, 0xC7); // ~203 kHz RX filter BW
        cc_write_reg(CC_MDMCFG3, 0x83);
        cc_write_reg(CC_MDMCFG2, 0x30); // ASK/OOK, no sync
        cc_write_reg(CC_IOCFG0, 0x0D);  // Async serial OOK output on GDO0
    }
    return info;
}

exp_cc1101_sweep_t ar_exp_cc1101_sweep(uint8_t band_idx) {
    exp_cc1101_sweep_t sw{};
    sw.center_khz = band_center_khz(band_idx);
    sw.peak_khz   = sw.center_khz;
    sw.peak_dbm   = -120;

    auto info = ar_exp_cc1101_probe();
    if (!info.present) return sw;

    // Sweep +/- 1.6 MHz around center in 100 kHz steps (32 bins)
    uint32_t start_khz = sw.center_khz - 1600;
    for (int i = 0; i < 32; ++i) {
        uint32_t f = start_khz + static_cast<uint32_t>(i) * 100;
        cc_strobe(CC_SIDLE);
        cc_set_freq_khz(f);
        cc_strobe(CC_SRX);
        esp_rom_delay_us(900);
        uint8_t raw = 0;
        cc_read_status(CC_RSSI, &raw);
        int8_t dbm = cc_raw_rssi_to_dbm(raw);
        sw.bins_dbm[i] = dbm;
        if (dbm > sw.peak_dbm) {
            sw.peak_dbm = dbm;
            sw.peak_khz = f;
        }
    }
    cc_strobe(CC_SIDLE);
    sw.ok = true;
    return sw;
}

int ar_exp_cc1101_capture_ook(uint8_t band_idx, uint16_t* out_us, int max_edges, uint32_t timeout_ms) {
    if (!out_us || max_edges <= 0) return 0;
    auto info = ar_exp_cc1101_probe();
    if (!info.present) return 0;

    gpio_config_t io{};
    io.pin_bit_mask = (1ULL << PIN_HAT_IRQ0);
    io.mode         = GPIO_MODE_INPUT;
    io.pull_down_en = GPIO_PULLDOWN_ENABLE;
    gpio_config(&io);

    cc_strobe(CC_SIDLE);
    cc_set_freq_khz(band_center_khz(band_idx));
    cc_strobe(CC_SRX);

    int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000LL;
    int last_lvl = gpio_get_level(PIN_HAT_IRQ0);
    int64_t last_t = esp_timer_get_time();
    int count = 0;

    while (count < max_edges && esp_timer_get_time() < deadline) {
        int lvl = gpio_get_level(PIN_HAT_IRQ0);
        if (lvl != last_lvl) {
            int64_t now = esp_timer_get_time();
            int64_t dt  = now - last_t;
            if (dt > 65000) dt = 65000;
            out_us[count++] = static_cast<uint16_t>(dt);
            last_t   = now;
            last_lvl = lvl;
            // Extend capture window slightly once activity starts
            if (count == 1) deadline = now + 80000;
        }
    }
    cc_strobe(CC_SIDLE);
    return count;
}

// ============================================================================
// 2. PN532 13.56 MHz NFC Driver (Grove I2C 0x24)
// ============================================================================
static constexpr uint8_t PN532_I2C_ADDR = 0x24;

static bool pn532_send_cmd(const uint8_t* body, size_t body_len) {
    if (body_len > 32) return false;
    uint8_t frame[42];
    uint8_t len = static_cast<uint8_t>(body_len + 1); // TFI (0xD4) + body
    uint8_t lcs = static_cast<uint8_t>(0x100u - len);

    int p = 0;
    frame[p++] = 0x00; // Preamble
    frame[p++] = 0x00; // Start code 1
    frame[p++] = 0xFF; // Start code 2
    frame[p++] = len;
    frame[p++] = lcs;
    frame[p++] = 0xD4; // Host -> PN532 TFI
    uint8_t sum = 0xD4;
    for (size_t i = 0; i < body_len; ++i) {
        frame[p++] = body[i];
        sum = static_cast<uint8_t>(sum + body[i]);
    }
    frame[p++] = static_cast<uint8_t>(0x100u - sum); // DCS
    frame[p++] = 0x00;                               // Postamble

    return ar_bus_i2c_xfer(PN532_I2C_ADDR, frame, static_cast<size_t>(p), nullptr, 0, 100000);
}

static bool pn532_wait_ready(uint32_t timeout_ms) {
    int64_t end = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000LL;
    while (esp_timer_get_time() < end) {
        uint8_t rdy = 0;
        if (ar_bus_i2c_xfer(PN532_I2C_ADDR, nullptr, 0, &rdy, 1, 100000) && (rdy & 0x01)) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return false;
}

static bool pn532_read_ack() {
    if (!pn532_wait_ready(80)) return false;
    uint8_t buf[7]{};
    if (!ar_bus_i2c_xfer(PN532_I2C_ADDR, nullptr, 0, buf, 7, 100000)) return false;
    // buf[0] is RDY byte (0x01), followed by 00 00 FF 00 FF 00
    return (buf[1] == 0x00 && buf[2] == 0x00 && buf[3] == 0xFF && buf[4] == 0x00 && buf[5] == 0xFF);
}

static int pn532_read_resp(uint8_t* out_data, size_t max_len, uint32_t timeout_ms) {
    if (!pn532_wait_ready(timeout_ms)) return -1;
    uint8_t raw[40]{};
    size_t want = (max_len + 9 < sizeof(raw)) ? (max_len + 9) : sizeof(raw);
    if (!ar_bus_i2c_xfer(PN532_I2C_ADDR, nullptr, 0, raw, want, 100000)) return -1;
    // Locate 00 FF start code after RDY byte
    int s = -1;
    for (size_t i = 1; i + 5 < want; ++i) {
        if (raw[i] == 0x00 && raw[i + 1] == 0xFF) {
            s = static_cast<int>(i);
            break;
        }
    }
    if (s < 0) return -1;
    uint8_t len = raw[s + 2];
    uint8_t lcs = raw[s + 3];
    if (static_cast<uint8_t>(len + lcs) != 0 || len < 2) return -1;
    if (raw[s + 4] != 0xD5) return -1; // PN532 -> Host TFI

    size_t payload = len - 1; // Exclude TFI
    if (payload > max_len) payload = max_len;
    if (static_cast<size_t>(s + 5) + payload > want) return -1;
    std::memcpy(out_data, &raw[s + 5], payload);
    return static_cast<int>(payload);
}

exp_pn532_fw_t ar_exp_pn532_probe() {
    exp_pn532_fw_t fw{};
    if (!ar_bus_i2c_xfer(PN532_I2C_ADDR, nullptr, 0, nullptr, 0, 100000)) {
        return fw;
    }

    const uint8_t cmd_fw[1] = {0x02}; // GetFirmwareVersion
    if (!pn532_send_cmd(cmd_fw, 1) || !pn532_read_ack()) return fw;

    uint8_t resp[16]{};
    int n = pn532_read_resp(resp, sizeof(resp), 120);
    if (n >= 5 && resp[0] == 0x03) {
        fw.present = true;
        fw.ic      = resp[1];
        fw.ver     = resp[2];
        fw.rev     = resp[3];
        fw.support = resp[4];

        // Configure SAM in Normal mode (0x01), timeout 50ms*20 = 1s, IRQ=1
        const uint8_t sam[4] = {0x14, 0x01, 0x14, 0x01};
        if (pn532_send_cmd(sam, 4) && pn532_read_ack()) {
            uint8_t r2[8]{};
            pn532_read_resp(r2, sizeof(r2), 100);
        }
    }
    return fw;
}

exp_pn532_tag_t ar_exp_pn532_poll_iso14443a() {
    exp_pn532_tag_t tag{};
    const uint8_t cmd[3] = {0x4A, 0x01, 0x00}; // InListPassiveTarget, MaxTg=1, 106kbps Type A
    if (!pn532_send_cmd(cmd, 3) || !pn532_read_ack()) return tag;

    uint8_t resp[28]{};
    int n = pn532_read_resp(resp, sizeof(resp), 220);
    // resp: [0]=0x4B, [1]=NbTg, [2]=Tg, [3..4]=SENS_RES(ATQA), [5]=SEL_RES(SAK), [6]=NFCIDLen, [7..]=UID
    if (n >= 8 && resp[0] == 0x4B && resp[1] >= 1) {
        tag.found   = true;
        tag.atqa    = (static_cast<uint16_t>(resp[3]) << 8) | resp[4];
        tag.sak     = resp[5];
        tag.uid_len = resp[6] > 10 ? 10 : resp[6];
        if (static_cast<int>(7 + tag.uid_len) <= n) {
            std::memcpy(tag.uid, &resp[7], tag.uid_len);
        }
    }
    return tag;
}

// ============================================================================
// 3. SX1262 LoRa (Hat2 CS1=G1, DIO1=G3, BUSY=G8) + Hat2 NMEA GPS (UART2 G43/G44)
// ============================================================================
static constexpr uart_port_t GPS_UART = UART_NUM_2;

static bool             s_lora_gps_on = false;
static exp_gps_fix_t    s_gps{};
static exp_lora_state_t s_lora{};
static char             s_nmea_line[128]{};
static int              s_nmea_pos = 0;

static void sx1262_wait_busy(uint32_t max_ms = 20) {
    int64_t end = esp_timer_get_time() + static_cast<int64_t>(max_ms) * 1000LL;
    while (gpio_get_level(PIN_HAT_IRQ1) != 0 && esp_timer_get_time() < end) {
        esp_rom_delay_us(100);
    }
}

static bool sx1262_cmd(const uint8_t* tx, uint8_t* rx, size_t len) {
    sx1262_wait_busy(15);
    return ar_bus_spi_xfer(1, 2000000, 0, tx, rx, len);
}

static bool sx1262_init_hw(uint32_t freq_mhz) {
    gpio_config_t busy_cfg{};
    busy_cfg.pin_bit_mask = (1ULL << PIN_HAT_IRQ1);
    busy_cfg.mode         = GPIO_MODE_INPUT;
    busy_cfg.pull_down_en = GPIO_PULLDOWN_ENABLE;
    gpio_config(&busy_cfg);

    uint8_t tx[2] = {0xC0, 0x00}, rx[2]{}; // GetStatus
    if (!sx1262_cmd(tx, rx, 2)) return false;
    uint8_t st = rx[1];
    uint8_t mode = (st >> 4) & 0x07;
    if (st == 0x00 || st == 0xFF || mode < 2 || mode > 6) return false;

    // SetStandby(STDBY_RC=0)
    const uint8_t stdby[2] = {0x80, 0x00};
    sx1262_cmd(stdby, nullptr, 2);
    // SetPacketType(LoRa=0x01)
    const uint8_t ptype[2] = {0x8A, 0x01};
    sx1262_cmd(ptype, nullptr, 2);
    // SetRfFrequency = freq_hz * 2^25 / 32e6
    uint32_t rf = static_cast<uint32_t>((static_cast<uint64_t>(freq_mhz) * 1000000ULL << 25) / 32000000ULL);
    const uint8_t rff[5] = {
        0x86,
        static_cast<uint8_t>((rf >> 24) & 0xFF),
        static_cast<uint8_t>((rf >> 16) & 0xFF),
        static_cast<uint8_t>((rf >> 8) & 0xFF),
        static_cast<uint8_t>(rf & 0xFF)
    };
    sx1262_cmd(rff, nullptr, 5);
    // SetBufferBaseAddress(tx=0, rx=128)
    const uint8_t bba[3] = {0x8F, 0x00, 0x80};
    sx1262_cmd(bba, nullptr, 3);
    // SetModulationParams(SF7, BW125=0x04, CR4/5=0x01, LDRO=0)
    const uint8_t mod[5] = {0x8B, 0x07, 0x04, 0x01, 0x00};
    sx1262_cmd(mod, nullptr, 5);
    // SetRx continuous (timeout 0xFFFFFF)
    const uint8_t rx_go[4] = {0x82, 0xFF, 0xFF, 0xFF};
    sx1262_cmd(rx_go, nullptr, 4);
    return true;
}

static float nmea_to_deg(const char* fld, char hemi) {
    if (!fld || !fld[0]) return 0.0f;
    double raw = std::atof(fld);
    int deg = static_cast<int>(raw / 100.0);
    double mins = raw - deg * 100.0;
    float out = static_cast<float>(deg + mins / 60.0);
    if (hemi == 'S' || hemi == 'W') out = -out;
    return out;
}

static void parse_nmea_sentence(char* line) {
    if (line[0] != '$') return;
    s_gps.nmea_lines++;

    // Split by ',' in-place
    char* f[16]{};
    int nf = 0;
    char* p = line;
    while (nf < 16) {
        f[nf++] = p;
        char* comma = std::strchr(p, ',');
        if (!comma) break;
        *comma = '\0';
        p = comma + 1;
    }

    if (nf >= 10 && std::strstr(f[0], "GGA")) {
        int fix = std::atoi(f[6]);
        s_gps.has_fix = (fix > 0);
        s_gps.sats    = static_cast<uint8_t>(std::atoi(f[7]));
        if (s_gps.has_fix) {
            s_gps.lat_deg = nmea_to_deg(f[2], f[3][0]);
            s_gps.lon_deg = nmea_to_deg(f[4], f[5][0]);
            s_gps.alt_m   = static_cast<float>(std::atof(f[9]));
        }
    } else if (nf >= 8 && std::strstr(f[0], "RMC")) {
        if (f[2][0] == 'A') {
            s_gps.has_fix   = true;
            s_gps.lat_deg   = nmea_to_deg(f[3], f[4][0]);
            s_gps.lon_deg   = nmea_to_deg(f[5], f[6][0]);
            s_gps.speed_kmh = static_cast<float>(std::atof(f[7]) * 1.852);
        }
    }
}

bool ar_exp_lora_gps_start(uint32_t gps_baud, uint32_t lora_mhz) {
    if (s_lora_gps_on) return true;

    s_gps  = {};
    s_lora = {};
    s_lora.freq_mhz = lora_mhz;
    s_nmea_pos = 0;
    std::snprintf(s_lora.last_rx, sizeof(s_lora.last_rx), "Listening...");

    // Start Hat2 UART2 on G43 (TX) / G44 (RX) for NMEA GPS (never conflicts with USB-CDC!)
    uart_config_t ucfg{};
    ucfg.baud_rate  = static_cast<int>(gps_baud);
    ucfg.data_bits  = UART_DATA_8_BITS;
    ucfg.parity     = UART_PARITY_DISABLE;
    ucfg.stop_bits  = UART_STOP_BITS_1;
    ucfg.flow_ctrl  = UART_HW_FLOWCTRL_DISABLE;
    ucfg.source_clk = UART_SCLK_DEFAULT;

    if (uart_driver_install(GPS_UART, 1024, 0, 0, nullptr, 0) == ESP_OK) {
        uart_param_config(GPS_UART, &ucfg);
        uart_set_pin(GPS_UART, PIN_HAT_UART_TX, PIN_HAT_UART_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
        s_gps.uart_active = true;
    }

    s_lora.present = sx1262_init_hw(lora_mhz);
    s_lora_gps_on  = true;
    ESP_LOGI(TAG, "LoRa/GPS started (SX1262=%s, GPS UART2 G43/G44=%s)",
             s_lora.present ? "OK" : "ABSENT", s_gps.uart_active ? "OK" : "ERR");
    return true;
}

void ar_exp_lora_gps_stop() {
    if (!s_lora_gps_on) return;
    if (s_gps.uart_active) {
        uart_driver_delete(GPS_UART);
        s_gps.uart_active = false;
    }
    s_lora_gps_on = false;
}

bool ar_exp_lora_gps_is_active() {
    return s_lora_gps_on;
}

void ar_exp_lora_gps_poll(exp_gps_fix_t* out_gps, exp_lora_state_t* out_lora) {
    if (s_lora_gps_on && s_gps.uart_active) {
        uint8_t buf[128];
        int n = uart_read_bytes(GPS_UART, buf, sizeof(buf), 0);
        for (int i = 0; i < n; ++i) {
            char c = static_cast<char>(buf[i]);
            if (c == '\r' || c == '\n') {
                if (s_nmea_pos > 6) {
                    s_nmea_line[s_nmea_pos] = '\0';
                    parse_nmea_sentence(s_nmea_line);
                }
                s_nmea_pos = 0;
            } else if (s_nmea_pos + 1 < static_cast<int>(sizeof(s_nmea_line))) {
                s_nmea_line[s_nmea_pos++] = c;
            }
        }
    }

    if (s_lora_gps_on && s_lora.present) {
        // Check SX1262 GetIrqStatus (0x12, 0x00, 0x00, 0x00) -> bit 1 = RxDone
        uint8_t tx[4] = {0x12, 0x00, 0x00, 0x00}, rx[4]{};
        if (sx1262_cmd(tx, rx, 4)) {
            uint16_t irq = (static_cast<uint16_t>(rx[2]) << 8) | rx[3];
            if (irq & 0x0002) {
                uint8_t st_tx[4] = {0x13, 0x00, 0x00, 0x00}, st_rx[4]{}; // GetRxBufferStatus
                if (sx1262_cmd(st_tx, st_rx, 4)) {
                    uint8_t plen = st_rx[2] > 31 ? 31 : st_rx[2];
                    uint8_t ptr  = st_rx[3];
                    uint8_t rb_tx[35]{}, rb_rx[35]{};
                    rb_tx[0] = 0x1E; // ReadBuffer
                    rb_tx[1] = ptr;
                    rb_tx[2] = 0x00;
                    if (plen > 0 && sx1262_cmd(rb_tx, rb_rx, 3 + plen)) {
                        std::memcpy(s_lora.last_rx, &rb_rx[3], plen);
                        s_lora.last_rx[plen] = '\0';
                        s_lora.rx_count++;
                    }
                }
                // GetPacketStatus (0x14) for RSSI
                uint8_t ps_tx[5] = {0x14, 0, 0, 0, 0}, ps_rx[5]{};
                if (sx1262_cmd(ps_tx, ps_rx, 5)) {
                    s_lora.last_rssi = -static_cast<int16_t>(ps_rx[2] / 2);
                }
                // ClearIrqStatus(0xFFFF)
                const uint8_t clr[3] = {0x02, 0xFF, 0xFF};
                sx1262_cmd(clr, nullptr, 3);
            }
        }
    }

    if (out_gps)  *out_gps  = s_gps;
    if (out_lora) *out_lora = s_lora;
}

bool ar_exp_lora_send(const char* text) {
    if (!s_lora_gps_on || !s_lora.present || !text) return false;
    size_t len = std::strlen(text);
    if (len == 0) return false;
    if (len > 31) len = 31;

    uint8_t wb[34]{};
    wb[0] = 0x0E; // WriteBuffer
    wb[1] = 0x00; // offset 0
    std::memcpy(&wb[2], text, len);
    if (!sx1262_cmd(wb, nullptr, 2 + len)) return false;

    // SetPacketParams (preamble=8, explicit header=0, len, crc=1, iq=0)
    const uint8_t pp[7] = {0x8C, 0x00, 0x08, 0x00, static_cast<uint8_t>(len), 0x01, 0x00};
    sx1262_cmd(pp, nullptr, 7);

    // SetTx (timeout ~1s)
    const uint8_t tx_go[4] = {0x83, 0x00, 0xFA, 0x00};
    sx1262_cmd(tx_go, nullptr, 4);
    vTaskDelay(pdMS_TO_TICKS(60));

    // Return to RX
    const uint8_t rx_go[4] = {0x82, 0xFF, 0xFF, 0xFF};
    sx1262_cmd(rx_go, nullptr, 4);

    s_lora.tx_count++;
    return true;
}

// ============================================================================
// 4. MLX90640 32x24 Thermal IR Camera Driver (Grove I2C 0x33)
// ============================================================================
static constexpr uint8_t MLX_I2C_ADDR = 0x33;
static bool s_mlx_init = false;

bool ar_exp_mlx_probe() {
    uint8_t reg[2]{};
    if (!ar_bus_i2c_read_reg16(MLX_I2C_ADDR, 0x800D, reg, 2, 100000)) {
        s_mlx_init = false;
        return false;
    }
    if (!s_mlx_init) {
        // Set 4 Hz refresh rate (bits 9:7 = 0b011) & chess mode (bit 12 = 1) in ctrl reg 0x800D
        uint16_t ctrl = (static_cast<uint16_t>(reg[0]) << 8) | reg[1];
        ctrl = static_cast<uint16_t>((ctrl & ~0x0380u) | 0x1180u);
        uint8_t wr[2] = {static_cast<uint8_t>(ctrl >> 8), static_cast<uint8_t>(ctrl & 0xFF)};
        ar_bus_i2c_write_reg16(MLX_I2C_ADDR, 0x800D, wr, 2, 400000);
        s_mlx_init = true;
    }
    return true;
}

exp_mlx_frame_t ar_exp_mlx_read_frame(int16_t* out_temps_c10) {
    exp_mlx_frame_t res{};
    if (!out_temps_c10 || !ar_exp_mlx_probe()) return res;

    // Clear new-data bit & read status register 0x8000
    uint8_t st_b[2]{};
    if (!ar_bus_i2c_read_reg16(MLX_I2C_ADDR, 0x8000, st_b, 2, 400000)) return res;

    // Read PTAT ambient proxy from 0x0720
    uint8_t ptat_b[2]{};
    int16_t amb_c10 = 250; // 25.0 C nominal baseline
    if (ar_bus_i2c_read_reg16(MLX_I2C_ADDR, 0x0720, ptat_b, 2, 400000)) {
        int16_t ptat = static_cast<int16_t>((static_cast<uint16_t>(ptat_b[0]) << 8) | ptat_b[1]);
        // Fast approximate Ta from PTAT (keeps driver lightweight without 1664-byte EEPROM float table)
        amb_c10 = static_cast<int16_t>(250 + (ptat - 12000) / 45);
        if (amb_c10 < -100) amb_c10 = -100;
        if (amb_c10 > 850)  amb_c10 = 850;
    }

    // Read 768 raw 16-bit IR pixels in 12 chunks of 64 pixels (128 bytes per chunk) from 0x0400
    int16_t min_t = 3000, max_t = -1000;
    uint8_t row_buf[128];
    for (int chunk = 0; chunk < 12; ++chunk) {
        uint16_t reg_addr = static_cast<uint16_t>(0x0400 + chunk * 64);
        if (!ar_bus_i2c_read_reg16(MLX_I2C_ADDR, reg_addr, row_buf, sizeof(row_buf), 400000)) {
            return res;
        }
        for (int i = 0; i < 64; ++i) {
            int16_t raw = static_cast<int16_t>((static_cast<uint16_t>(row_buf[i * 2]) << 8) |
                                               row_buf[i * 2 + 1]);
            // Relative linearized radiant delta around Ta (tenths of deg C)
            int32_t t10 = amb_c10 + (static_cast<int32_t>(raw) * 10) / 140;
            if (t10 < -400) t10 = -400;
            if (t10 > 3000) t10 = 3000;
            int idx = chunk * 64 + i;
            out_temps_c10[idx] = static_cast<int16_t>(t10);
            if (t10 < min_t) min_t = static_cast<int16_t>(t10);
            if (t10 > max_t) max_t = static_cast<int16_t>(t10);
        }
    }

    // Reset data-ready flag in 0x8000 so sensor latches next subpage
    uint8_t clr[2] = {0x00, 0x30};
    ar_bus_i2c_write_reg16(MLX_I2C_ADDR, 0x8000, clr, 2, 400000);

    res.ok         = true;
    res.amb_c10    = amb_c10;
    res.min_c10    = min_t;
    res.max_c10    = max_t;
    res.center_c10 = out_temps_c10[12 * MLX_W + 16];
    return res;
}

void ar_exp_release_all() {
    ar_exp_lora_gps_stop();
    s_mlx_init = false;
    // Always leave EXT_5V safely OFF when an expansion cartridge exits
    ar_bus_set_ext_5v(false);
}

} // namespace stickos
