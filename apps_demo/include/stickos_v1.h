#pragma once
#include <stdint.h>

// Display dimensions (M5StickS3 ST7789P3 landscape)
#define STICKOS_FB_W 240
#define STICKOS_FB_H 135
#define STICKOS_FB_PIXELS (STICKOS_FB_W * STICKOS_FB_H)
#define STICKOS_FB_BYTES  (STICKOS_FB_PIXELS * 2)

// input_poll() bitmask
#define INPUT_KEY1_DOWN   (1u << 0)
#define INPUT_KEY2_DOWN   (1u << 1)
#define INPUT_KEY1_CLICK  (1u << 2)
#define INPUT_KEY2_CLICK  (1u << 3)
#define INPUT_KEY1_LONG   (1u << 4)
#define INPUT_KEY2_LONG   (1u << 5)

// Common RGB565 colors
#define COL_BLACK   0x0000u
#define COL_WHITE   0xFFFFu
#define COL_RED     0xF800u
#define COL_GREEN   0x07E0u
#define COL_BLUE    0x001Fu
#define COL_CYAN    0x07FFu
#define COL_YELLOW  0xFFE0u
#define COL_ORANGE  0xFD20u
#define COL_MAGENTA 0xF81Fu
#define COL_SLATE   0x18E3u
#define COL_DARKBG  0x0841u

#define STICKOS_IMPORT(name) \
    __attribute__((import_module("stickos_v1"), import_name(name)))

#define STICKOS_EXPORT(name) \
    __attribute__((export_name(name)))

// Graphics host API (pass bg565 = COL_TRANSPARENT for transparent scaled text)
#define COL_TRANSPARENT 0x10000u

STICKOS_IMPORT("gfx_fb_ptr")      uint32_t gfx_fb_ptr(void);
STICKOS_IMPORT("gfx_present")     void     gfx_present(void);
STICKOS_IMPORT("gfx_rect")        void     gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color565);
STICKOS_IMPORT("gfx_text")        void     gfx_text(int32_t x, int32_t y, const char* str, uint32_t fg565, uint32_t bg565);
STICKOS_IMPORT("gfx_text_scaled") void     gfx_text_scaled(int32_t x, int32_t y, const char* str, uint32_t fg565, uint32_t bg565, int32_t scale);
STICKOS_IMPORT("gfx_round_rect")  void     gfx_round_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color565);
STICKOS_IMPORT("gfx_line")        void     gfx_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color565);

// Input & IMU host API
STICKOS_IMPORT("input_poll")     uint32_t input_poll(void);
STICKOS_IMPORT("input_imu_read") void     input_imu_read(float* ax, float* ay, float* az,
                                                         float* gx, float* gy, float* gz);

// System host API
STICKOS_IMPORT("sys_millis")      uint32_t sys_millis(void);
STICKOS_IMPORT("sys_battery_pct") int32_t  sys_battery_pct(void);
STICKOS_IMPORT("sys_yield")       uint32_t sys_yield(void);
STICKOS_IMPORT("sys_log")         void     sys_log(const char* msg);

// Sandboxed VFS host API (/data/<app_id>/)
#define VFS_MODE_READ   0
#define VFS_MODE_WRITE  1
#define VFS_MODE_APPEND 2

STICKOS_IMPORT("vfs_open")   int32_t vfs_open(const char* rel_path, int32_t mode);
STICKOS_IMPORT("vfs_read")   int32_t vfs_read(int32_t fd, void* buf, uint32_t max_len);
STICKOS_IMPORT("vfs_write")  int32_t vfs_write(int32_t fd, const void* buf, uint32_t len);
STICKOS_IMPORT("vfs_close")  int32_t vfs_close(int32_t fd);
STICKOS_IMPORT("vfs_list")   int32_t vfs_list(char* buf, uint32_t max_len);
STICKOS_IMPORT("vfs_has_sd") int32_t vfs_has_sd(void);

// Phase 4: IR, Audio DSP, Logic Analyzer, and USB-HID Host APIs
#define IR_PROTO_RAW        0
#define IR_PROTO_NEC        1
#define IR_PROTO_NEC_REPEAT 2

STICKOS_IMPORT("ir_rx_start") int32_t ir_rx_start(void);
STICKOS_IMPORT("ir_rx_stop")  void    ir_rx_stop(void);
STICKOS_IMPORT("ir_rx_poll")     int32_t ir_rx_poll(uint32_t* proto, uint32_t* addr, uint32_t* cmd,
                                                    uint32_t* syms, uint32_t* dur_us);
STICKOS_IMPORT("ir_rx_copy_raw") int32_t ir_rx_copy_raw(uint16_t* out_us, uint32_t max_cnt);
STICKOS_IMPORT("ir_tx_nec")      int32_t ir_tx_nec(uint32_t addr, uint32_t cmd);
STICKOS_IMPORT("ir_tx_raw")      int32_t ir_tx_raw(const uint16_t* in_us, uint32_t cnt);

STICKOS_IMPORT("audio_mic_start")    int32_t audio_mic_start(void);
STICKOS_IMPORT("audio_mic_stop")     void    audio_mic_stop(void);
STICKOS_IMPORT("audio_fft_read")     int32_t audio_fft_read(uint8_t* bins32, uint32_t* peak_hz, uint32_t* db_x10);
STICKOS_IMPORT("audio_pitch_read")   int32_t audio_pitch_read(float* freq_hz, int32_t* cents, int32_t* midi, uint32_t* rms);
STICKOS_IMPORT("audio_cadence_poll") int32_t audio_cadence_poll(uint32_t thresh_rms, uint32_t* rms, int8_t* wave64);
STICKOS_IMPORT("audio_tone")         void    audio_tone(uint32_t freq_hz, uint32_t dur_ms);

STICKOS_IMPORT("logic_live_mask") uint32_t logic_live_mask(void);
STICKOS_IMPORT("logic_capture")   int32_t  logic_capture(uint32_t rate_hz, uint32_t count,
                                                         uint32_t wait_edge, uint8_t* trace,
                                                         uint32_t trace_max, uint32_t* transitions);

#define USB_MODE_STUDIO 0
#define USB_MODE_MSC    1
#define USB_MODE_HID    2

#define HID_KEY_ENTER   0x28
#define HID_KEY_TAB     0x2B
#define HID_MOD_LCTRL   0x01
#define HID_MOD_LSHIFT  0x02
#define HID_MOD_LALT    0x04
#define HID_MOD_LGUI    0x08

STICKOS_IMPORT("usb_set_mode")   int32_t usb_set_mode(uint32_t mode);
STICKOS_IMPORT("usb_is_mounted") int32_t usb_is_mounted(void);
STICKOS_IMPORT("usb_hid_key")    int32_t usb_hid_key(uint32_t keycode, uint32_t modifier);
STICKOS_IMPORT("usb_hid_type")   int32_t usb_hid_type(const char* ascii_str);

// Phase 5: ChameleonUltra BLE NUS & StickLink (ESP-NOW / Grove-Link) Host APIs
#define CU_STATE_OFF         0
#define CU_STATE_SCANNING    1
#define CU_STATE_CONNECTING  2
#define CU_STATE_DISCOVERING 3
#define CU_STATE_READY       4
#define CU_STATE_ERROR       5

STICKOS_IMPORT("cu_start")      int32_t cu_start(void);
STICKOS_IMPORT("cu_stop")       void    cu_stop(void);
STICKOS_IMPORT("cu_get_status") int32_t cu_get_status(uint32_t* state, uint32_t* slot, uint32_t* mode,
                                                      uint32_t* bat_packed, char* name24, char* nick24);
STICKOS_IMPORT("cu_refresh")    int32_t cu_refresh(void);
STICKOS_IMPORT("cu_set_slot")   int32_t cu_set_slot(uint32_t slot);
STICKOS_IMPORT("cu_set_mode")   int32_t cu_set_mode(uint32_t reader_mode);
STICKOS_IMPORT("cu_scan_tag")   int32_t cu_scan_tag(uint32_t scan_lf, uint8_t* uid10,
                                                    uint32_t* uid_len, uint32_t* meta);

#define SL_CMD_BEACON 1
#define SL_CMD_PING   2
#define SL_CMD_PONG   3
#define SL_CMD_BEEP   4
#define SL_CMD_IR_NEC 5
#define SL_CMD_TEXT   6

STICKOS_IMPORT("sl_start")       int32_t sl_start(uint32_t enable_grove);
STICKOS_IMPORT("sl_stop")        void    sl_stop(void);
STICKOS_IMPORT("sl_poll_peers")  int32_t sl_poll_peers(uint32_t idx, char* name16, char* msg32, uint32_t* meta);
STICKOS_IMPORT("sl_send")        int32_t sl_send(int32_t peer_idx, uint32_t cmd, uint32_t arg1, uint32_t arg2, const char* text);
STICKOS_IMPORT("sl_toggle_swap") int32_t sl_toggle_swap(void);

// Phase 6: Expansion Bus (ar_bus) & Hardware Driver Host APIs
#define BUS_FLAG_EXT5V_ON    (1u << 0)
#define BUS_FLAG_EXT5V_GUARD (1u << 1)
#define BUS_FLAG_SPI3_READY  (1u << 2)
#define BUS_FLAG_I2C_READY   (1u << 3)
#define BUS_FLAG_SD_MOUNTED  (1u << 4)
#define BUS_FLAG_CC1101_OK   (1u << 5)
#define BUS_FLAG_PN532_OK    (1u << 6)
#define BUS_FLAG_SX1262_OK   (1u << 7)
#define BUS_FLAG_MLX90640_OK (1u << 8)
#define BUS_FLAG_HAT_EEPROM  (1u << 9)

STICKOS_IMPORT("bus_scan_all")       int32_t bus_scan_all(uint32_t* flags, uint32_t* bat_pct, uint32_t* bat_mv, char* hat24);
STICKOS_IMPORT("bus_i2c_get")        int32_t bus_i2c_get(uint32_t idx, uint32_t* addr, uint32_t* whoami, char* name28);
STICKOS_IMPORT("bus_i2c_read")       int32_t bus_i2c_read(uint32_t addr, uint32_t reg, uint8_t* rx, uint32_t len);
STICKOS_IMPORT("bus_i2c_xfer")       int32_t bus_i2c_xfer(uint32_t addr, const uint8_t* tx, uint32_t tx_len, uint8_t* rx, uint32_t rx_len);
STICKOS_IMPORT("bus_spi_xfer")       int32_t bus_spi_xfer(uint32_t cs_slot, uint32_t freq_hz, const uint8_t* tx, uint8_t* rx, uint32_t len);
STICKOS_IMPORT("bus_rail_ext5v")     int32_t bus_rail_ext5v(uint32_t enable);

STICKOS_IMPORT("exp_cc1101_probe")   int32_t exp_cc1101_probe(uint32_t* ver_packed);
STICKOS_IMPORT("exp_cc1101_sweep")   int32_t exp_cc1101_sweep(uint32_t band_idx, int8_t* bins32, uint32_t* peak_khz, int32_t* peak_dbm);
STICKOS_IMPORT("exp_cc1101_capture") int32_t exp_cc1101_capture(uint32_t band_idx, uint16_t* out_us, uint32_t max_edges, uint32_t timeout_ms);

STICKOS_IMPORT("exp_pn532_probe")    int32_t exp_pn532_probe(uint32_t* fw_packed);
STICKOS_IMPORT("exp_pn532_poll")     int32_t exp_pn532_poll(uint8_t* uid10, uint32_t* len, uint32_t* meta);

STICKOS_IMPORT("exp_lora_gps_start") int32_t exp_lora_gps_start(uint32_t gps_baud, uint32_t lora_mhz);
STICKOS_IMPORT("exp_lora_gps_stop")  void    exp_lora_gps_stop(void);
STICKOS_IMPORT("exp_lora_gps_poll")  int32_t exp_lora_gps_poll(float* gps_f4, uint32_t* gps_u32, uint32_t* lora_u32, char* rx32);
STICKOS_IMPORT("exp_lora_send")      int32_t exp_lora_send(const char* text);

STICKOS_IMPORT("exp_mlx_probe")      int32_t exp_mlx_probe(void);
STICKOS_IMPORT("exp_mlx_read")       int32_t exp_mlx_read(int16_t* temps768, int16_t* stats4);

// Phase 9: Wireless (Wi-Fi / BLE / BLE-HID), Hardware TRNG & Air-Gapped RFC 6238 TOTP
#define BLE_TAG_GENERIC   0
#define BLE_TAG_APPLE     1
#define BLE_TAG_TILE      2
#define BLE_TAG_GOOGLE    3
#define BLE_TAG_CHAMELEON 4
#define BLE_TAG_ESP32     5

#define BLE_HID_PAGE_KBD  0
#define BLE_HID_PAGE_CON  1
#define BLE_KEY_RIGHT     0x4F
#define BLE_KEY_LEFT      0x50
#define BLE_KEY_SPACE     0x2C
#define BLE_CON_VOL_UP    0x00E9
#define BLE_CON_PLAY      0x00CD

STICKOS_IMPORT("net_stop")           void     net_stop(void);
STICKOS_IMPORT("net_wifi_scan")      int32_t  net_wifi_scan(uint32_t max_aps);
STICKOS_IMPORT("net_wifi_get_ap")    int32_t  net_wifi_get_ap(uint32_t idx, char* ssid24, uint32_t* meta);
STICKOS_IMPORT("net_wifi_connect")   int32_t  net_wifi_connect(const char* ssid, const char* pass);
STICKOS_IMPORT("net_wifi_status")    int32_t  net_wifi_status(char* ip16);
STICKOS_IMPORT("net_http_req")       int32_t  net_http_req(uint32_t is_post, const char* url, const char* body, char* resp, uint32_t resp_max);
STICKOS_IMPORT("net_wol")            int32_t  net_wol(const char* mac_str);
STICKOS_IMPORT("net_tcp_probe")      int32_t  net_tcp_probe(const char* ip_str, uint32_t port);
STICKOS_IMPORT("net_ble_scan_start") int32_t  net_ble_scan_start(void);
STICKOS_IMPORT("net_ble_get_dev")    int32_t  net_ble_get_dev(uint32_t idx, char* name20, char* mac18, uint32_t* meta);
STICKOS_IMPORT("net_ble_hid_start")  int32_t  net_ble_hid_start(void);
STICKOS_IMPORT("net_ble_hid_conn")   int32_t  net_ble_hid_conn(void);
STICKOS_IMPORT("net_ble_hid_send")   int32_t  net_ble_hid_send(uint32_t page, uint32_t code);
STICKOS_IMPORT("crypto_totp")        int32_t  crypto_totp(const char* secret_b32, uint32_t epoch_sec);
STICKOS_IMPORT("sys_trng")           uint32_t sys_trng(void);

// Phase 10: Hardware Bench Syscalls (ADC Scope, PWM/Servo, Freq Counter, WS2812, UART2, SPI Flash)
STICKOS_IMPORT("hw_adc_mv")          int32_t  hw_adc_mv(uint32_t gpio);
STICKOS_IMPORT("hw_adc_burst")       int32_t  hw_adc_burst(uint32_t gpio, uint16_t* out_mv, uint32_t count, uint32_t delay_us);
STICKOS_IMPORT("hw_pwm_set")         int32_t  hw_pwm_set(uint32_t gpio, uint32_t freq_hz, uint32_t duty_permille);
STICKOS_IMPORT("hw_freq_measure")    uint32_t hw_freq_measure(uint32_t gpio, uint32_t window_ms, uint32_t* duty_pct);
STICKOS_IMPORT("hw_ws2812_send")     int32_t  hw_ws2812_send(uint32_t gpio, const uint8_t* rgb_bytes, uint32_t num_leds);
STICKOS_IMPORT("hw_uart_open")       int32_t  hw_uart_open(uint32_t baud);
STICKOS_IMPORT("hw_uart_read")       int32_t  hw_uart_read(uint8_t* buf, uint32_t max_len);
STICKOS_IMPORT("hw_uart_write")      int32_t  hw_uart_write(const uint8_t* buf, uint32_t len);
STICKOS_IMPORT("hw_uart_close")      void     hw_uart_close(void);
STICKOS_IMPORT("hw_spiflash_read")   int32_t  hw_spiflash_read(uint8_t* jedec3, uint32_t addr, uint8_t* out_buf, uint32_t len);
STICKOS_IMPORT("net_ap_share_start") int32_t  net_ap_share_start(const char* ssid);
STICKOS_IMPORT("net_ap_share_reqs")  uint32_t net_ap_share_reqs(void);

// StickOS v2.1: WAV Memo, Chameleon Raw, Wi-Fi PCAP, BLE-MIDI, BLE-USB Bridge, BLE GATT
STICKOS_IMPORT("audio_wav_start")    int32_t  audio_wav_start(const char* app_id, const char* filename);
STICKOS_IMPORT("audio_wav_pump")     int32_t  audio_wav_pump(uint32_t* out_rms);
STICKOS_IMPORT("audio_wav_stop")     uint32_t audio_wav_stop(void);
STICKOS_IMPORT("cu_raw_cmd")         int32_t  cu_raw_cmd(uint32_t cmd_id, const uint8_t* tx, uint32_t tx_len, uint8_t* rx, uint32_t rx_max, uint32_t* out_status);
STICKOS_IMPORT("net_pcap_start")     int32_t  net_pcap_start(uint32_t ch, uint32_t save_file);
STICKOS_IMPORT("net_pcap_set_ch")    void     net_pcap_set_ch(uint32_t ch);
STICKOS_IMPORT("net_pcap_poll")      int32_t  net_pcap_poll(uint32_t* out5);
STICKOS_IMPORT("net_ble_midi_start") int32_t  net_ble_midi_start(void);
STICKOS_IMPORT("net_ble_midi_conn")  int32_t  net_ble_midi_conn(void);
STICKOS_IMPORT("net_ble_midi_send")  int32_t  net_ble_midi_send(uint32_t status, uint32_t d1, uint32_t d2);
STICKOS_IMPORT("net_ble_bridge_start") int32_t net_ble_bridge_start(void);
STICKOS_IMPORT("net_ble_bridge_conn")  int32_t net_ble_bridge_conn(void);
STICKOS_IMPORT("net_ble_bridge_poll")  int32_t net_ble_bridge_poll(char* buf, uint32_t max_len);
STICKOS_IMPORT("net_ble_gatt_conn")  int32_t  net_ble_gatt_conn(const char* mac_str);
STICKOS_IMPORT("net_ble_gatt_info")  int32_t  net_ble_gatt_info(char* buf, uint32_t max_len);
STICKOS_IMPORT("net_ble_gatt_write") int32_t  net_ble_gatt_write(const uint8_t* buf, uint32_t len);

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}
