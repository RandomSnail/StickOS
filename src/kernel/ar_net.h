#pragma once

#include <cstddef>
#include <cstdint>

namespace stickos {

constexpr int NET_MAX_APS      = 16;
constexpr int NET_MAX_BLE_DEVS = 16;

struct net_ap_t {
    char    ssid[24];
    uint8_t channel;
    uint8_t authmode; // 0=OPEN, 1+=WPA/WPA2/WPA3
    int8_t  rssi;
};

enum : uint8_t {
    BLE_TAG_GENERIC   = 0,
    BLE_TAG_APPLE     = 1, // Apple / AirTag / FindMy (0x004C)
    BLE_TAG_TILE      = 2, // Tile Tracker (0xFEED)
    BLE_TAG_GOOGLE    = 3, // Google / Eddystone (0xFEAA / 0x00E0)
    BLE_TAG_CHAMELEON = 4, // ChameleonUltra
    BLE_TAG_ESP32     = 5  // M5 / ESP32
};

struct net_ble_dev_t {
    bool     valid;
    char     name[20];
    char     mac_str[18];
    uint8_t  mac[6];
    uint8_t  tag_type;
    int8_t   rssi;
    uint32_t last_seen_ms;
};

// Lifecycle & cleanup
bool ar_net_is_active();
void ar_net_stop();

// Wi-Fi Survey, STA, HTTP REST, Wake-on-LAN & TCP Port Probe
int  ar_net_wifi_scan(int max_aps = NET_MAX_APS);
bool ar_net_wifi_get_ap(int idx, net_ap_t* out);
bool ar_net_wifi_connect(const char* ssid, const char* pass, uint32_t timeout_ms = 9000);
bool ar_net_wifi_is_connected(char* out_ip16 = nullptr);
int  ar_net_http_req(bool is_post, const char* url, const char* body, char* resp_out, size_t resp_max);
bool ar_net_wol(const char* mac_str);
int  ar_net_tcp_probe(const char* ip_str, uint16_t port, uint32_t timeout_ms = 650);

// BLE Passive Scanner & Beacon / AirTag Tracker
bool ar_net_ble_scan_start();
int  ar_net_ble_get_count();
bool ar_net_ble_get_dev(int idx, net_ble_dev_t* out);

// BLE HID Keyboard / Consumer Remote Peripheral ("StickOS-Remote")
bool ar_net_ble_hid_start();
bool ar_net_ble_hid_is_connected();
bool ar_net_ble_hid_send(uint8_t usage_page, uint16_t code); // 0=HID Keycode, 1=Consumer Usage

// Air-Gapped Hardware Crypto & TRNG (Zero radio needed!)
int32_t  ar_net_totp_calc(const char* base32_secret, uint64_t epoch_sec);
uint32_t ar_net_trng();

// Captive / Local Wi-Fi AP File Share Server (http://192.168.4.1/)
bool     ar_net_ap_share_start(const char* ssid, uint32_t* out_reqs = nullptr);
uint32_t ar_net_ap_share_get_reqs();

// v2.1: Wi-Fi Promiscuous Packet Monitor & libpcap Logger (/sd or /flash)
bool     ar_net_pcap_start(uint8_t channel, bool save_file);
void     ar_net_pcap_set_channel(uint8_t channel);
bool     ar_net_pcap_poll(uint32_t out5[5]); // [beacons, probes, data, deauths, pcap_bytes]

// v2.1: BLE MIDI Peripheral ("StickOS-MIDI")
bool     ar_net_ble_midi_start();
bool     ar_net_ble_midi_is_connected();
bool     ar_net_ble_midi_send(uint8_t status, uint8_t data1, uint8_t data2);

// v2.1: BLE NUS -> USB HID Bridge Peripheral ("StickOS-Bridge")
bool     ar_net_ble_bridge_start();
bool     ar_net_ble_bridge_is_connected();
int32_t  ar_net_ble_bridge_poll(char* out_buf, size_t max_len);

// v2.1: Universal BLE GATT / NUS Central Explorer
bool     ar_net_ble_gatt_connect(const char* mac_str);
int32_t  ar_net_ble_gatt_info(char* out_buf, size_t max_len);
bool     ar_net_ble_gatt_write(const uint8_t* data, size_t len);

} // namespace stickos
