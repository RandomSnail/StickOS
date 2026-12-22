#include "ar_bus.h"

#include "bsp/stickos_bsp.h"
#include "kernel/ar_usb.h"
#include "vfs/ar_vfs.h"

#include <cstdio>
#include <cstring>

#include <M5Unified.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace stickos {

static const char* TAG = "ar_bus";

static SemaphoreHandle_t   s_spi_mutex    = nullptr;
static SemaphoreHandle_t   s_i2c_mutex    = nullptr;
static bool                s_spi_ready    = false;
static bool                s_i2c_ready    = false;
static spi_device_handle_t s_spi_dev[3]{}; // index 1 = CS1, index 2 = CS2
static uint32_t            s_spi_freq[3]{};
static uint8_t             s_spi_mode[3]{};

static bus_i2c_dev_t       s_cached_i2c[BUS_MAX_I2C_DEVICES]{};
static int                 s_cached_i2c_cnt = 0;
static bus_status_t        s_last_status{};

bool ar_bus_init() {
    if (!s_spi_mutex) s_spi_mutex = xSemaphoreCreateMutex();
    if (!s_i2c_mutex) s_i2c_mutex = xSemaphoreCreateMutex();

    // Ensure Hat2 CS pins idle HIGH so no unconfigured radio floats LOW on shared SPI3
    gpio_config_t cs_cfg{};
    cs_cfg.pin_bit_mask = (1ULL << PIN_HAT_SPI_CS1) | (1ULL << PIN_HAT_SPI_CS2);
    cs_cfg.mode         = GPIO_MODE_OUTPUT;
    cs_cfg.pull_up_en   = GPIO_PULLUP_ENABLE;
    gpio_config(&cs_cfg);
    gpio_set_level(PIN_HAT_SPI_CS1, 1);
    gpio_set_level(PIN_HAT_SPI_CS2, 1);

    // Keep EXT_5V safely OFF at boot
    bsp_set_ext_5v(false);

    s_last_status = {};
    std::snprintf(s_last_status.hat_id_str, sizeof(s_last_status.hat_id_str), "None");
    ESP_LOGI(TAG, "ar_bus initialized (Hat2 SPI3 G4/G5/G6 + CS0=G7 CS1=G1 CS2=G2, Grove I2C G9/G10)");
    return true;
}

bool ar_bus_spi_ensure() {
    if (s_spi_ready) return true;

    spi_bus_config_t bus_cfg{};
    bus_cfg.mosi_io_num     = PIN_HAT_SPI_MOSI;
    bus_cfg.miso_io_num     = PIN_HAT_SPI_MISO;
    bus_cfg.sclk_io_num     = PIN_HAT_SPI_SCK;
    bus_cfg.quadwp_io_num   = -1;
    bus_cfg.quadhd_io_num   = -1;
    bus_cfg.max_transfer_sz = 16384;

    esp_err_t err = spi_bus_initialize(SPI3_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
        // ESP_ERR_INVALID_STATE means ar_vfs already initialized SPI3_HOST for MicroSD
        s_spi_ready = true;
        return true;
    }
    ESP_LOGW(TAG, "SPI3 init failed: %s", esp_err_to_name(err));
    return false;
}

bool ar_bus_spi_lock(uint32_t timeout_ms) {
    if (!s_spi_mutex) s_spi_mutex = xSemaphoreCreateMutex();
    return xSemaphoreTake(s_spi_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void ar_bus_spi_unlock() {
    if (s_spi_mutex) xSemaphoreGive(s_spi_mutex);
}

static spi_device_handle_t get_or_add_spi_dev(uint8_t cs_slot, uint32_t freq_hz, uint8_t spi_mode) {
    if (cs_slot != 1 && cs_slot != 2) return nullptr;
    if (!ar_bus_spi_ensure()) return nullptr;

    if (freq_hz < 100000)   freq_hz = 100000;
    if (freq_hz > 10000000) freq_hz = 10000000;
    spi_mode &= 3;

    if (s_spi_dev[cs_slot]) {
        if (s_spi_freq[cs_slot] == freq_hz && s_spi_mode[cs_slot] == spi_mode) {
            return s_spi_dev[cs_slot];
        }
        spi_bus_remove_device(s_spi_dev[cs_slot]);
        s_spi_dev[cs_slot] = nullptr;
    }

    spi_device_interface_config_t dev_cfg{};
    dev_cfg.clock_speed_hz = static_cast<int>(freq_hz);
    dev_cfg.mode           = spi_mode;
    dev_cfg.spics_io_num   = (cs_slot == 1) ? PIN_HAT_SPI_CS1 : PIN_HAT_SPI_CS2;
    dev_cfg.queue_size     = 2;

    if (spi_bus_add_device(SPI3_HOST, &dev_cfg, &s_spi_dev[cs_slot]) != ESP_OK) {
        s_spi_dev[cs_slot] = nullptr;
        return nullptr;
    }
    s_spi_freq[cs_slot] = freq_hz;
    s_spi_mode[cs_slot] = spi_mode;
    return s_spi_dev[cs_slot];
}

bool ar_bus_spi_xfer(uint8_t cs_slot, uint32_t freq_hz, uint8_t spi_mode,
                     const uint8_t* tx, uint8_t* rx, size_t len) {
    if (len == 0 || len > 512) return false;
    if (!ar_bus_spi_lock(250)) return false;

    spi_device_handle_t dev = get_or_add_spi_dev(cs_slot, freq_hz, spi_mode);
    if (!dev) {
        ar_bus_spi_unlock();
        return false;
    }

    spi_transaction_t t{};
    t.length    = len * 8;
    t.tx_buffer = tx;
    t.rx_buffer = rx;

    esp_err_t err = spi_device_polling_transmit(dev, &t);
    ar_bus_spi_unlock();
    return (err == ESP_OK);
}

bool ar_bus_i2c_ensure() {
    if (s_i2c_ready) return true;
    // M5Unified maps Ex_I2C to I2C_NUM_1 on Grove Port.A (G9=SDA, G10=SCL)
    if (!M5.Ex_I2C.isEnabled()) {
        M5.Ex_I2C.setPort(I2C_NUM_1, PIN_GROVE_SDA, PIN_GROVE_SCL);
    }
    if (!M5.Ex_I2C.begin(I2C_NUM_1, PIN_GROVE_SDA, PIN_GROVE_SCL)) {
        ESP_LOGW(TAG, "Grove Ex_I2C begin failed on G9/G10");
        return false;
    }
    s_i2c_ready = true;
    return true;
}

void ar_bus_i2c_release() {
    if (s_i2c_ready) {
        M5.Ex_I2C.release();
        s_i2c_ready = false;
    }
}

bool ar_bus_i2c_xfer(uint8_t addr, const uint8_t* tx, size_t tx_len,
                     uint8_t* rx, size_t rx_len, uint32_t freq_hz) {
    if (!s_i2c_mutex) s_i2c_mutex = xSemaphoreCreateMutex();
    if (xSemaphoreTake(s_i2c_mutex, pdMS_TO_TICKS(250)) != pdTRUE) return false;

    bool ok = false;
    if (ar_bus_i2c_ensure()) {
        if (tx && tx_len > 0 && rx && rx_len > 0) {
            ok = M5.Ex_I2C.start(addr, false, freq_hz) &&
                 M5.Ex_I2C.write(tx, tx_len) &&
                 M5.Ex_I2C.restart(addr, true, freq_hz) &&
                 M5.Ex_I2C.read(rx, rx_len, true) &&
                 M5.Ex_I2C.stop();
            if (!ok) M5.Ex_I2C.stop();
        } else if (tx && tx_len > 0) {
            ok = M5.Ex_I2C.start(addr, false, freq_hz) &&
                 M5.Ex_I2C.write(tx, tx_len) &&
                 M5.Ex_I2C.stop();
            if (!ok) M5.Ex_I2C.stop();
        } else if (rx && rx_len > 0) {
            ok = M5.Ex_I2C.start(addr, true, freq_hz) &&
                 M5.Ex_I2C.read(rx, rx_len, true) &&
                 M5.Ex_I2C.stop();
            if (!ok) M5.Ex_I2C.stop();
        } else {
            ok = M5.Ex_I2C.scanID(addr, freq_hz);
        }
    }

    xSemaphoreGive(s_i2c_mutex);
    return ok;
}

bool ar_bus_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t* rx, size_t rx_len, uint32_t freq_hz) {
    return ar_bus_i2c_xfer(addr, &reg, 1, rx, rx_len, freq_hz);
}

bool ar_bus_i2c_read_reg16(uint8_t addr, uint16_t reg16, uint8_t* rx, size_t rx_len, uint32_t freq_hz) {
    uint8_t tx[2] = {static_cast<uint8_t>(reg16 >> 8), static_cast<uint8_t>(reg16 & 0xFF)};
    return ar_bus_i2c_xfer(addr, tx, 2, rx, rx_len, freq_hz);
}

bool ar_bus_i2c_write_reg16(uint8_t addr, uint16_t reg16, const uint8_t* tx, size_t tx_len, uint32_t freq_hz) {
    if (tx_len > 32) return false;
    uint8_t buf[34];
    buf[0] = static_cast<uint8_t>(reg16 >> 8);
    buf[1] = static_cast<uint8_t>(reg16 & 0xFF);
    if (tx && tx_len > 0) std::memcpy(buf + 2, tx, tx_len);
    return ar_bus_i2c_xfer(addr, buf, 2 + tx_len, nullptr, 0, freq_hz);
}

// Disambiguate colliding I2C addresses via WHO_AM_I register probes (PLAN.md Section 4.4)
static void identify_i2c_chip(uint8_t addr, bus_i2c_dev_t& dev) {
    dev.addr   = addr;
    dev.whoami = 0;
    std::snprintf(dev.name, sizeof(dev.name), "I2C 0x%02X", addr);

    uint8_t b = 0, b2[2]{};
    switch (addr) {
        case 0x24:
            std::snprintf(dev.name, sizeof(dev.name), "PN532 NFC 13.56MHz");
            break;
        case 0x29:
            if (ar_bus_i2c_read_reg16(addr, 0x010F, &b, 1, 100000) && b == 0xEA) {
                dev.whoami = b;
                std::snprintf(dev.name, sizeof(dev.name), "VL53L1X ToF Laser");
            } else if (ar_bus_i2c_read_reg(addr, 0xC0, &b, 1, 100000) && b == 0xEE) {
                dev.whoami = b;
                std::snprintf(dev.name, sizeof(dev.name), "VL53L0X ToF Laser");
            } else {
                std::snprintf(dev.name, sizeof(dev.name), "VL53xx / TCS3472");
            }
            break;
        case 0x33:
            if (ar_bus_i2c_read_reg16(addr, 0x800D, b2, 2, 100000)) {
                dev.whoami = b2[0];
                std::snprintf(dev.name, sizeof(dev.name), "MLX90640 Thermal");
            } else {
                std::snprintf(dev.name, sizeof(dev.name), "Thermal/I2C 0x33");
            }
            break;
        case 0x38:
            std::snprintf(dev.name, sizeof(dev.name), "AHT20 / FT6336");
            break;
        case 0x3C:
        case 0x3D:
            std::snprintf(dev.name, sizeof(dev.name), "OLED SSD1306/SH1107");
            break;
        case 0x40:
        case 0x41:
            if (ar_bus_i2c_read_reg(addr, 0xFE, b2, 2, 100000) && b2[0] == 0x54 && b2[1] == 0x49) {
                dev.whoami = 0x54;
                std::snprintf(dev.name, sizeof(dev.name), "INA226 Power Meter");
            } else {
                std::snprintf(dev.name, sizeof(dev.name), "INA219 / SHT3x/PCA9685");
            }
            break;
        case 0x44:
        case 0x45:
            std::snprintf(dev.name, sizeof(dev.name), "SHT3x/SHT4x Env");
            break;
        case 0x50:
        case 0x51:
            std::snprintf(dev.name, sizeof(dev.name), "Hat2 ID EEPROM 24Cxx");
            break;
        case 0x5A:
            std::snprintf(dev.name, sizeof(dev.name), "MLX90614 / MPR121");
            break;
        case 0x60:
            std::snprintf(dev.name, sizeof(dev.name), "ATECC608B SecElem");
            break;
        case 0x62:
            std::snprintf(dev.name, sizeof(dev.name), "SCD41 CO2 Sensor");
            break;
        case 0x68:
        case 0x69:
            if (ar_bus_i2c_read_reg(addr, 0x75, &b, 1, 100000) && (b == 0x19 || b == 0x68 || b == 0x71)) {
                dev.whoami = b;
                std::snprintf(dev.name, sizeof(dev.name),
                              b == 0x19 ? "MPU6886 IMU" : (b == 0x71 ? "MPU9250 IMU" : "MPU6050 IMU"));
            } else if (ar_bus_i2c_read_reg(addr, 0x00, &b, 1, 100000) && b == 0x24) {
                dev.whoami = b;
                std::snprintf(dev.name, sizeof(dev.name), "BMI270 IMU");
            } else {
                std::snprintf(dev.name, sizeof(dev.name), "DS3231 RTC / IMU");
            }
            break;
        case 0x76:
        case 0x77:
            if (ar_bus_i2c_read_reg(addr, 0xD0, &b, 1, 100000)) {
                dev.whoami = b;
                if (b == 0x58)      std::snprintf(dev.name, sizeof(dev.name), "BMP280 Barometer");
                else if (b == 0x60) std::snprintf(dev.name, sizeof(dev.name), "BME280 Env Sensor");
                else if (b == 0x61) std::snprintf(dev.name, sizeof(dev.name), "BME680/688 AirQual");
                else                std::snprintf(dev.name, sizeof(dev.name), "Env Sensor 0x%02X", b);
            }
            break;
        default:
            break;
    }
}

int ar_bus_i2c_scan(bus_i2c_dev_t* out_devs, int max_devs) {
    if (!s_i2c_mutex) s_i2c_mutex = xSemaphoreCreateMutex();
    if (xSemaphoreTake(s_i2c_mutex, pdMS_TO_TICKS(400)) != pdTRUE) return 0;

    bool found[120]{};
    bool ok = ar_bus_i2c_ensure();
    if (ok) {
        M5.Ex_I2C.scanID(found, 100000);
    }
    xSemaphoreGive(s_i2c_mutex);

    if (!ok) {
        s_cached_i2c_cnt = 0;
        return 0;
    }

    int count = 0;
    for (uint8_t addr = 0x08; addr <= 0x77 && count < BUS_MAX_I2C_DEVICES; ++addr) {
        if (found[addr]) {
            identify_i2c_chip(addr, s_cached_i2c[count]);
            count++;
        }
    }
    s_cached_i2c_cnt = count;

    if (out_devs && max_devs > 0) {
        int n = count < max_devs ? count : max_devs;
        std::memcpy(out_devs, s_cached_i2c, static_cast<size_t>(n) * sizeof(bus_i2c_dev_t));
    }
    ESP_LOGI(TAG, "Grove I2C scan complete: %d device(s)", count);
    return count;
}

bool ar_bus_is_ext_5v_blocked() {
    auto pwr = bsp_read_power();
    if (pwr.is_charging || ar_usb_is_mounted()) return false;
    if (pwr.battery_pct >= 0 && pwr.battery_pct < BUS_EXT5V_MIN_BAT_PCT) return true;
    if (pwr.battery_mv > 0 && pwr.battery_mv < BUS_EXT5V_MIN_BAT_MV) return true;
    return false;
}

int ar_bus_set_ext_5v(bool enable) {
    if (!enable) {
        bsp_set_ext_5v(false);
        return 0;
    }
    if (ar_bus_is_ext_5v_blocked()) {
        bsp_set_ext_5v(false);
        ESP_LOGW(TAG, "EXT_5V BLOCKED by battery guard (<%d%% / <%dmV and no USB)",
                 BUS_EXT5V_MIN_BAT_PCT, BUS_EXT5V_MIN_BAT_MV);
        return -1;
    }
    bsp_set_ext_5v(true);
    return 1;
}

static bool probe_cc1101_quick() {
    // CC1101 status register read: PARTNUM (0x30 | 0xC0) = 0x00, VERSION (0x31 | 0xC0) = 0x14 or 0x04
    uint8_t tx1[2] = {0xF0, 0x00}, rx1[2]{};
    uint8_t tx2[2] = {0xF1, 0x00}, rx2[2]{};
    if (!ar_bus_spi_xfer(1, 2000000, 0, tx1, rx1, 2)) return false;
    if (!ar_bus_spi_xfer(1, 2000000, 0, tx2, rx2, 2)) return false;
    return (rx1[1] == 0x00 && (rx2[1] == 0x14 || rx2[1] == 0x04 || rx2[1] == 0x17));
}

static bool probe_sx1262_quick() {
    // SX1262 GetStatus (0xC0, 0x00): status byte bits [6:4] chip mode in 2..6 and not 0x00/0xFF
    uint8_t tx[2] = {0xC0, 0x00}, rx[2]{};
    if (!ar_bus_spi_xfer(1, 2000000, 0, tx, rx, 2)) return false;
    uint8_t st = rx[1];
    if (st == 0x00 || st == 0xFF) return false;
    uint8_t mode = (st >> 4) & 0x07;
    return (mode >= 2 && mode <= 6);
}

bus_status_t ar_bus_scan_all() {
    bus_status_t st{};
    auto pwr = bsp_read_power();
    st.battery_pct = pwr.battery_pct;
    st.battery_mv  = pwr.battery_mv;
    std::snprintf(st.hat_id_str, sizeof(st.hat_id_str), "None");

    if (pwr.ext_5v_on)             st.flags |= BUS_FLAG_EXT5V_ON;
    if (ar_bus_is_ext_5v_blocked()) st.flags |= BUS_FLAG_EXT5V_GUARD;
    if (ar_bus_spi_ensure())       st.flags |= BUS_FLAG_SPI3_READY;
    if (ar_vfs_has_sd())           st.flags |= BUS_FLAG_SD_MOUNTED;

    // 1. Grove Port.A I2C scan + WHO_AM_I identification
    st.i2c_count = ar_bus_i2c_scan(nullptr, 0);
    if (s_i2c_ready) st.flags |= BUS_FLAG_I2C_READY;

    for (int i = 0; i < s_cached_i2c_cnt; ++i) {
        if (s_cached_i2c[i].addr == 0x24) st.flags |= BUS_FLAG_PN532_OK;
        if (s_cached_i2c[i].addr == 0x33) st.flags |= BUS_FLAG_MLX90640_OK;
        if (s_cached_i2c[i].addr == 0x50) {
            st.flags |= BUS_FLAG_HAT_EEPROM;
            // Read optional 16-byte StickOS Hat ID tag from EEPROM offset 0x00
            uint8_t hdr[17]{};
            if (ar_bus_i2c_read_reg(0x50, 0x00, hdr, 16, 100000)) {
                hdr[16] = '\0';
                bool printable = (hdr[0] >= 0x20 && hdr[0] <= 0x7E);
                if (printable) {
                    std::snprintf(st.hat_id_str, sizeof(st.hat_id_str), "%.16s",
                                  reinterpret_cast<const char*>(hdr));
                } else {
                    std::snprintf(st.hat_id_str, sizeof(st.hat_id_str), "EEPROM@0x50");
                }
            }
        }
    }

    // 2. Hat2 SPI CS1 radio probe (CC1101 first, then SX1262 LoRa)
    if (probe_cc1101_quick()) {
        st.flags |= BUS_FLAG_CC1101_OK;
        std::snprintf(st.hat_id_str, sizeof(st.hat_id_str), "CC1101 Sub-GHz");
    } else if (probe_sx1262_quick()) {
        st.flags |= BUS_FLAG_SX1262_OK;
        std::snprintf(st.hat_id_str, sizeof(st.hat_id_str), "SX1262 LoRa");
    }

    s_last_status = st;
    return st;
}

bus_status_t ar_bus_get_status() {
    auto pwr = bsp_read_power();
    s_last_status.battery_pct = pwr.battery_pct;
    s_last_status.battery_mv  = pwr.battery_mv;
    if (pwr.ext_5v_on) s_last_status.flags |= BUS_FLAG_EXT5V_ON;
    else               s_last_status.flags &= ~BUS_FLAG_EXT5V_ON;
    if (ar_bus_is_ext_5v_blocked()) s_last_status.flags |= BUS_FLAG_EXT5V_GUARD;
    else                            s_last_status.flags &= ~BUS_FLAG_EXT5V_GUARD;
    if (ar_vfs_has_sd()) s_last_status.flags |= BUS_FLAG_SD_MOUNTED;
    else                 s_last_status.flags &= ~BUS_FLAG_SD_MOUNTED;
    return s_last_status;
}

int ar_bus_get_cached_i2c(bus_i2c_dev_t* out_devs, int max_devs) {
    int n = s_cached_i2c_cnt < max_devs ? s_cached_i2c_cnt : max_devs;
    if (out_devs && n > 0) {
        std::memcpy(out_devs, s_cached_i2c, static_cast<size_t>(n) * sizeof(bus_i2c_dev_t));
    }
    return s_cached_i2c_cnt;
}

} // namespace stickos
