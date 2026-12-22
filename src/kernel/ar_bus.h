#pragma once

#include <cstddef>
#include <cstdint>
#include <driver/gpio.h>
#include <driver/spi_master.h>

namespace stickos {

// StickOS Standard Hat2 Pinout Convention (PLAN.md Section 6.1)
constexpr gpio_num_t PIN_HAT_SPI_MOSI = GPIO_NUM_4;
constexpr gpio_num_t PIN_HAT_SPI_SCK  = GPIO_NUM_5;
constexpr gpio_num_t PIN_HAT_SPI_MISO = GPIO_NUM_6;
constexpr gpio_num_t PIN_HAT_SPI_CS0  = GPIO_NUM_7;  // MicroSD Card CS
constexpr gpio_num_t PIN_HAT_SPI_CS1  = GPIO_NUM_1;  // Primary RF/Radio CS (CC1101 / SX1262 LoRa)
constexpr gpio_num_t PIN_HAT_SPI_CS2  = GPIO_NUM_2;  // Secondary CS (nRF24 / MCP2515 / PN532)
constexpr gpio_num_t PIN_HAT_IRQ0     = GPIO_NUM_3;  // CC1101 GDO0 / LoRa DIO1
constexpr gpio_num_t PIN_HAT_IRQ1     = GPIO_NUM_8;  // LoRa BUSY / nRF24 CE / Hat-ID ADC
constexpr gpio_num_t PIN_HAT_UART_TX  = GPIO_NUM_43; // GPS / RS-485 / Console TX
constexpr gpio_num_t PIN_HAT_UART_RX  = GPIO_NUM_44; // GPS / RS-485 / Console RX

// Minimum battery guard for EXT_5V boost rail (unless USB-C charging/mounted)
constexpr int32_t BUS_EXT5V_MIN_BAT_PCT = 15;
constexpr int32_t BUS_EXT5V_MIN_BAT_MV  = 3500;

constexpr int BUS_MAX_I2C_DEVICES = 16;

struct bus_i2c_dev_t {
    uint8_t addr;
    uint8_t whoami;
    char    name[28];
};

// Bitmask flags for bus_status_t
constexpr uint32_t BUS_FLAG_EXT5V_ON    = (1u << 0);
constexpr uint32_t BUS_FLAG_EXT5V_GUARD = (1u << 1); // Battery too low for EXT_5V (without USB)
constexpr uint32_t BUS_FLAG_SPI3_READY  = (1u << 2);
constexpr uint32_t BUS_FLAG_I2C_READY   = (1u << 3);
constexpr uint32_t BUS_FLAG_SD_MOUNTED  = (1u << 4);
constexpr uint32_t BUS_FLAG_CC1101_OK   = (1u << 5);
constexpr uint32_t BUS_FLAG_PN532_OK    = (1u << 6);
constexpr uint32_t BUS_FLAG_SX1262_OK   = (1u << 7);
constexpr uint32_t BUS_FLAG_MLX90640_OK = (1u << 8);
constexpr uint32_t BUS_FLAG_HAT_EEPROM  = (1u << 9);

struct bus_status_t {
    uint32_t flags;
    int32_t  battery_pct;
    int32_t  battery_mv;
    int32_t  i2c_count;
    char     hat_id_str[24];
};

bool ar_bus_init();

// Shared Hat2 SPI3 bus arbitration (safe coexistence with MicroSD CS0=G7)
bool ar_bus_spi_ensure();
bool ar_bus_spi_lock(uint32_t timeout_ms = 200);
void ar_bus_spi_unlock();

// CS slot: 1 = CS1 (G1), 2 = CS2 (G2)
bool ar_bus_spi_xfer(uint8_t cs_slot, uint32_t freq_hz, uint8_t spi_mode,
                     const uint8_t* tx, uint8_t* rx, size_t len);

// Grove Port.A I2C (G9/G10) with WHO_AM_I chip disambiguation
bool ar_bus_i2c_ensure();
void ar_bus_i2c_release(); // Call before Grove UART mode (ar_sticklink)
int  ar_bus_i2c_scan(bus_i2c_dev_t* out_devs, int max_devs);
bool ar_bus_i2c_xfer(uint8_t addr, const uint8_t* tx, size_t tx_len,
                     uint8_t* rx, size_t rx_len, uint32_t freq_hz = 100000);
bool ar_bus_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t* rx, size_t rx_len,
                         uint32_t freq_hz = 100000);
bool ar_bus_i2c_read_reg16(uint8_t addr, uint16_t reg16, uint8_t* rx, size_t rx_len,
                           uint32_t freq_hz = 400000);
bool ar_bus_i2c_write_reg16(uint8_t addr, uint16_t reg16, const uint8_t* tx, size_t tx_len,
                            uint32_t freq_hz = 400000);

// EXT_5V Battery-Guarded Rail Control
// Returns: 1 = turned ON, 0 = turned OFF, -1 = blocked by low-battery protection
int  ar_bus_set_ext_5v(bool enable);
bool ar_bus_is_ext_5v_blocked();

// Full bus probe (I2C scan + SPI CS1/CS2 + Hat EEPROM)
bus_status_t ar_bus_scan_all();
bus_status_t ar_bus_get_status();
int          ar_bus_get_cached_i2c(bus_i2c_dev_t* out_devs, int max_devs);

} // namespace stickos
