#include "ar_sticklink.h"

#include "bsp/stickos_bsp.h"
#include "kernel/ar_bus.h"
#include "kernel/ar_ir.h"
#include "kernel/ar_profile.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <sys/time.h>
#include <driver/uart.h>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_now.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace stickos {

static const char* TAG = "ar_sticklink";

constexpr uint16_t SL_MAGIC       = 0x534Cu; // "SL"
constexpr uint8_t  SL_VERSION     = 1;
constexpr uart_port_t GROVE_UART  = UART_NUM_1;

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

static const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static std::atomic<bool> s_active{false};
static bool              s_wifi_init_once = false;
static bool              s_grove_on       = false;
static bool              s_grove_swapped  = false;
static SemaphoreHandle_t s_peer_mux       = nullptr;
static sl_peer_t         s_peers[STICKLINK_MAX_PEERS]{};

static void upsert_peer(const uint8_t mac[6], bool is_wired, int8_t rssi, const sl_packet_t& pkt) {
    if (!s_peer_mux) return;
    if (xSemaphoreTake(s_peer_mux, pdMS_TO_TICKS(50)) != pdTRUE) return;

    int found = -1;
    int empty = -1;
    for (int i = 0; i < STICKLINK_MAX_PEERS; ++i) {
        if (s_peers[i].valid && s_peers[i].is_wired == is_wired &&
            std::memcmp(s_peers[i].mac, mac, 6) == 0) {
            found = i;
            break;
        }
        if (!s_peers[i].valid && empty < 0) empty = i;
    }

    int idx = (found >= 0) ? found : ((empty >= 0) ? empty : 0);
    auto& p = s_peers[idx];
    p.valid        = true;
    p.is_wired     = is_wired;
    std::memcpy(p.mac, mac, 6);
    std::snprintf(p.name, sizeof(p.name), "%s", pkt.name[0] ? pkt.name : "ESP32-Node");
    p.battery_pct  = pkt.battery_pct;
    p.rssi         = rssi;
    p.last_seen_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    if (pkt.text[0]) {
        std::snprintf(p.last_msg, sizeof(p.last_msg), "%s", pkt.text);
    }

    xSemaphoreGive(s_peer_mux);
}

static void handle_incoming_pkt(const uint8_t mac[6], bool is_wired, int8_t rssi, const sl_packet_t& pkt) {
    if (pkt.magic != SL_MAGIC || pkt.version != SL_VERSION) return;

    upsert_peer(mac, is_wired, rssi, pkt);

    auto cmd = static_cast<sl_cmd_t>(pkt.cmd);
    if (cmd == sl_cmd_t::PING) {
        ar_sticklink_send_cmd(-1, sl_cmd_t::PONG, 0, 0, "StickS3 Pong!");
    } else if (cmd == sl_cmd_t::BEEP) {
        bsp_speaker_chime();
    } else if (cmd == sl_cmd_t::IR_NEC) {
        ar_ir_tx_nec(static_cast<uint16_t>(pkt.arg1), static_cast<uint16_t>(pkt.arg2));
    } else if (cmd == sl_cmd_t::TIME_SYNC && pkt.arg1 > 1700000000u) {
        struct timeval tv{};
        tv.tv_sec = static_cast<time_t>(pkt.arg1);
        settimeofday(&tv, nullptr);
        ESP_LOGI(TAG, "Offline RTC synced from Plus2 BM8563: epoch=%lu",
                 static_cast<unsigned long>(pkt.arg1));
    } else if (cmd == sl_cmd_t::ALERT) {
        bsp_speaker_chime();
        ESP_LOGW(TAG, "[SENTRY ALERT from %s] %s", pkt.name, pkt.text);
    }
}

static void espnow_recv_cb(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
    if (!info || !data || len != static_cast<int>(sizeof(sl_packet_t))) return;
    sl_packet_t pkt{};
    std::memcpy(&pkt, data, sizeof(pkt));
    int8_t rssi = info->rx_ctrl ? static_cast<int8_t>(info->rx_ctrl->rssi) : -60;
    handle_incoming_pkt(info->src_addr, false, rssi, pkt);
}

static bool configure_grove_uart(bool swapped) {
    // CRITICAL SAFETY RULE (AGENTS.md & PLAN.md): NEVER drive EXT_5V on Grove-to-Grove Link!
    bsp_set_ext_5v(false);

    if (s_grove_on) {
        uart_driver_delete(GROVE_UART);
        s_grove_on = false;
    }

    uart_config_t ucfg{};
    ucfg.baud_rate  = 115200;
    ucfg.data_bits  = UART_DATA_8_BITS;
    ucfg.parity     = UART_PARITY_DISABLE;
    ucfg.stop_bits  = UART_STOP_BITS_1;
    ucfg.flow_ctrl  = UART_HW_FLOWCTRL_DISABLE;
    ucfg.source_clk = UART_SCLK_DEFAULT;

    if (uart_driver_install(GROVE_UART, 512, 256, 0, nullptr, 0) != ESP_OK) return false;
    uart_param_config(GROVE_UART, &ucfg);

    int tx_pin = swapped ? PIN_GROVE_SCL : PIN_GROVE_SDA; // G10 vs G9
    int rx_pin = swapped ? PIN_GROVE_SDA : PIN_GROVE_SCL; // G9  vs G10
    uart_set_pin(GROVE_UART, tx_pin, rx_pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

    s_grove_on      = true;
    s_grove_swapped = swapped;
    ESP_LOGI(TAG, "Grove-Link UART ready (EXT_5V=OFF, TX=G%d, RX=G%d, 115200)", tx_pin, rx_pin);
    return true;
}

bool ar_sticklink_start(bool enable_grove_uart) {
    if (s_active.load()) return true;
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    if (!s_peer_mux) s_peer_mux = xSemaphoreCreateMutex();
    std::memset(s_peers, 0, sizeof(s_peers));

    if (!s_wifi_init_once) {
        esp_netif_init();
        esp_err_t ev_err = esp_event_loop_create_default();
        (void)ev_err;
        s_wifi_init_once = true;
    }

    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&wcfg) != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init failed!");
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);

    if (esp_now_init() != ESP_OK) {
        ESP_LOGE(TAG, "esp_now_init failed!");
        esp_wifi_stop();
        esp_wifi_deinit();
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }
    esp_now_register_recv_cb(espnow_recv_cb);

    esp_now_peer_info_t bcast{};
    std::memcpy(bcast.peer_addr, BROADCAST_MAC, 6);
    bcast.channel = 1;
    bcast.encrypt = false;
    esp_now_add_peer(&bcast);

    if (enable_grove_uart) {
        ar_bus_i2c_release();
        configure_grove_uart(false);
    }

    s_active.store(true, std::memory_order_release);
    ar_sticklink_send_beacon();
    ESP_LOGI(TAG, "ar_sticklink active (ESP-NOW ch1 + Grove-Link EXT_5V=OFF)");
    return true;
}

void ar_sticklink_stop() {
    if (!s_active.exchange(false)) return;
    esp_now_deinit();
    esp_wifi_stop();
    esp_wifi_deinit();
    if (s_grove_on) {
        uart_driver_delete(GROVE_UART);
        s_grove_on = false;
    }
    ar_profile_release(profile_t::WIRELESS);
    ESP_LOGI(TAG, "ar_sticklink stopped & Wi-Fi/ESP-NOW DRAM released");
}

bool ar_sticklink_is_active() {
    return s_active.load();
}

bool ar_sticklink_toggle_grove_swap() {
    if (!s_active.load()) return false;
    return configure_grove_uart(!s_grove_swapped);
}

bool ar_sticklink_is_grove_swapped() {
    return s_grove_swapped;
}

bool ar_sticklink_send_cmd(int peer_idx, sl_cmd_t cmd, uint32_t arg1, uint32_t arg2, const char* text) {
    if (!s_active.load()) return false;

    sl_packet_t pkt{};
    pkt.magic       = SL_MAGIC;
    pkt.version     = SL_VERSION;
    pkt.cmd         = static_cast<uint8_t>(cmd);
    pkt.battery_pct = static_cast<uint8_t>(bsp_read_power().battery_pct);
    pkt.arg1        = arg1;
    pkt.arg2        = arg2;
    std::snprintf(pkt.name, sizeof(pkt.name), "M5StickS3");
    if (text) std::snprintf(pkt.text, sizeof(pkt.text), "%s", text);

    bool sent_rf = false;
    bool sent_wire = false;

    if (peer_idx >= 0 && peer_idx < STICKLINK_MAX_PEERS && s_peers[peer_idx].valid) {
        if (s_peers[peer_idx].is_wired) {
            if (s_grove_on) {
                uart_write_bytes(GROVE_UART, reinterpret_cast<const char*>(&pkt), sizeof(pkt));
                sent_wire = true;
            }
        } else {
            // Ensure unicast peer is registered
            if (!esp_now_is_peer_exist(s_peers[peer_idx].mac)) {
                esp_now_peer_info_t pi{};
                std::memcpy(pi.peer_addr, s_peers[peer_idx].mac, 6);
                pi.channel = 1;
                pi.encrypt = false;
                esp_now_add_peer(&pi);
            }
            sent_rf = (esp_now_send(s_peers[peer_idx].mac,
                                    reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt)) == ESP_OK);
        }
    } else {
        sent_rf = (esp_now_send(BROADCAST_MAC,
                                reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt)) == ESP_OK);
        if (s_grove_on) {
            uart_write_bytes(GROVE_UART, reinterpret_cast<const char*>(&pkt), sizeof(pkt));
            sent_wire = true;
        }
    }
    return sent_rf || sent_wire;
}

bool ar_sticklink_send_beacon() {
    return ar_sticklink_send_cmd(-1, sl_cmd_t::BEACON, 0, 0, "StickOS v0.5 Hub");
}

void ar_sticklink_poll_wired() {
    if (!s_active.load() || !s_grove_on) return;
    size_t avail = 0;
    uart_get_buffered_data_len(GROVE_UART, &avail);
    if (avail < sizeof(sl_packet_t)) return;

    uint8_t buf[sizeof(sl_packet_t)];
    int n = uart_read_bytes(GROVE_UART, buf, sizeof(buf), 0);
    if (n == static_cast<int>(sizeof(sl_packet_t))) {
        sl_packet_t pkt{};
        std::memcpy(&pkt, buf, sizeof(pkt));
        if (pkt.magic == SL_MAGIC && pkt.version == SL_VERSION) {
            const uint8_t wired_mac[6] = {0x60, 0x07, 0xE0, 0x00, 0x00, 0x01};
            handle_incoming_pkt(wired_mac, true, 0, pkt);
        }
    }
}

int ar_sticklink_get_peers(sl_peer_t* out_arr, int max_peers) {
    if (!out_arr || max_peers <= 0 || !s_peer_mux) return 0;
    int count = 0;
    if (xSemaphoreTake(s_peer_mux, pdMS_TO_TICKS(50)) == pdTRUE) {
        for (int i = 0; i < STICKLINK_MAX_PEERS && count < max_peers; ++i) {
            if (s_peers[i].valid) {
                out_arr[count++] = s_peers[i];
            }
        }
        xSemaphoreGive(s_peer_mux);
    }
    return count;
}

} // namespace stickos
