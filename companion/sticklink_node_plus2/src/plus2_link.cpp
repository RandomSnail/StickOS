#include "plus2_link.h"
#include "plus2_hw.h"

#include <cstdio>
#include <cstring>

#include <M5Unified.h>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>

namespace plus2 {

static const char* TAG = "plus2_link";
static const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static bool s_wifi_inited   = false;
static bool s_espnow_active = false;
static bool s_paused        = false;

static portMUX_TYPE s_rx_mux = portMUX_INITIALIZER_UNLOCKED;
static sl_packet_t  s_rx_q[8]{};
static int8_t       s_rx_rssi_q[8]{};
static volatile int s_rx_head = 0, s_rx_tail = 0;

static link_stats_t     s_st{};
static plus2_hud_card_t s_hud{};
static link_peer_t      s_peers[6]{};
static uint8_t          s_uart_buf[128]{};
static size_t           s_uart_len = 0;

static void record_peer(const sl_packet_t& pkt, bool via_wire, int8_t rssi) {
    const char* nm = pkt.name[0] ? pkt.name : "StickS3";
    int free_idx = -1, oldest_idx = 0;
    uint32_t oldest_ms = 0xFFFFFFFFu;
    for (int i = 0; i < 6; ++i) {
        if (s_peers[i].valid && std::strcmp(s_peers[i].name, nm) == 0) {
            free_idx = i;
            break;
        }
        if (!s_peers[i].valid && free_idx < 0) free_idx = i;
        if (s_peers[i].valid && s_peers[i].last_seen_ms < oldest_ms) {
            oldest_ms = s_peers[i].last_seen_ms;
            oldest_idx = i;
        }
    }
    int idx = (free_idx >= 0) ? free_idx : oldest_idx;
    auto& p = s_peers[idx];
    p.valid        = true;
    p.battery_pct  = pkt.battery_pct;
    p.rssi         = rssi;
    p.via_wire     = via_wire;
    p.last_seen_ms = hw_millis();
    std::snprintf(p.name,     sizeof(p.name),     "%s", nm);
    std::snprintf(p.last_msg, sizeof(p.last_msg), "%s", pkt.text);
}

void link_push_chat(const char* from, const char* msg) {
    std::snprintf(s_st.chat_inbox[0], 32, "%s", s_st.chat_inbox[1]);
    std::snprintf(s_st.chat_inbox[1], 32, "%s", s_st.chat_inbox[2]);
    std::snprintf(s_st.chat_inbox[2], 32, "%.8s: %.20s", from, msg);
}

static void handle_pkt(const sl_packet_t& pkt, const char* via, int8_t rssi, bool range_geiger_on) {
    if (pkt.magic != SL_MAGIC || pkt.version != SL_VERSION) return;
    s_st.rx_count++;
    s_st.last_rssi = rssi;
    std::snprintf(s_st.last_via, sizeof(s_st.last_via), "%s", via);
    std::snprintf(s_st.last_hub, sizeof(s_st.last_hub), "%s", pkt.name[0] ? pkt.name : "StickS3");
    record_peer(pkt, std::strcmp(via, "WIRE") == 0, rssi);

    switch (pkt.cmd) {
        case SL_CMD_PING:
            std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "PING -> Sent PONG!");
            link_send(SL_CMD_PONG, 0, 0, "Plus2 Pong!");
            break;
        case SL_CMD_PONG:
            s_st.pong_rx++;
            s_st.rssi_hist[s_st.rssi_pos] = rssi;
            s_st.rssi_pos = (s_st.rssi_pos + 1) % 36;
            std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "PONG RSSI:%ddBm", (int)rssi);
            if (range_geiger_on) {
                int hz = 700 + (rssi + 95) * 18;
                if (hz < 500) hz = 500;
                if (hz > 2200) hz = 2200;
                hw_tone(static_cast<uint32_t>(hz), 25);
            }
            break;
        case SL_CMD_BEEP:
            std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "BEEP Triggered!");
            hw_tone(1320, 80);
            break;
        case SL_CMD_IR_NEC:
            std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "IR NEC 0x%02lX/0x%02lX",
                          (unsigned long)(pkt.arg1 & 0xFFu), (unsigned long)(pkt.arg2 & 0xFFu));
            hw_ir_send_nec(static_cast<uint8_t>(pkt.arg1 & 0xFFu),
                           static_cast<uint8_t>(pkt.arg2 & 0xFFu));
            hw_tone(980, 50);
            break;
        case SL_CMD_TEXT:
            std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "%.34s", pkt.text);
            link_push_chat(s_st.last_hub, pkt.text);
            hw_tone(1100, 40);
            break;
        case SL_CMD_TIME_SYNC:
            if (pkt.arg1 > 1700000000u) {
                hw_rtc_set_epoch(pkt.arg1);
                std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "RTC Synced!");
            }
            break;
        case SL_CMD_HUD_PUSH:
            s_hud.valid   = true;
            s_hud.metric1 = pkt.arg1;
            s_hud.metric2 = pkt.arg2;
            std::snprintf(s_hud.title, sizeof(s_hud.title), "%s", pkt.text[0] ? pkt.text : "StickS3 HUD");
            std::snprintf(s_hud.hub,   sizeof(s_hud.hub),   "%s", s_st.last_hub);
            s_hud.rx_ms = hw_millis();
            std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "HUD: %.28s", s_hud.title);
            break;
        case SL_CMD_DAC_SET: {
            uint8_t pin  = ((pkt.arg1 >> 16) == 26) ? PLUS2_PIN_DAC2 : PLUS2_PIN_DAC1;
            uint8_t wave = static_cast<uint8_t>(pkt.arg1 & 0xFFu);
            uint32_t val = pkt.arg2 ? pkt.arg2 : 100;
            hw_dac_set(pin, wave, val, true);
            std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "DAC G%u W%u %lu",
                          pin, wave, (unsigned long)val);
            hw_tone(1250, 45);
            break;
        }
        case SL_CMD_BEACON:
            std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "Hub: %.26s", pkt.text);
            break;
        default:
            break;
    }
}

static void on_espnow_recv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
    if (!data || len != static_cast<int>(sizeof(sl_packet_t))) return;
    int8_t rssi = (info && info->rx_ctrl) ? static_cast<int8_t>(info->rx_ctrl->rssi) : -60;
    portENTER_CRITICAL(&s_rx_mux);
    int next = (s_rx_head + 1) & 7;
    if (next != s_rx_tail) {
        std::memcpy(&s_rx_q[s_rx_head], data, sizeof(sl_packet_t));
        s_rx_rssi_q[s_rx_head] = rssi;
        s_rx_head = next;
    }
    portEXIT_CRITICAL(&s_rx_mux);
}

static bool start_espnow_sta() {
    if (s_espnow_active) return true;
    esp_wifi_stop();
    esp_wifi_set_mode(WIFI_MODE_STA);
    if (esp_wifi_start() != ESP_OK) return false;
    esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);

    if (esp_now_init() != ESP_OK) return false;
    esp_now_register_recv_cb(on_espnow_recv);

    esp_now_peer_info_t peer{};
    std::memcpy(peer.peer_addr, BROADCAST_MAC, 6);
    peer.channel = 1;
    peer.encrypt = false;
    esp_now_add_peer(&peer);

    s_espnow_active   = true;
    s_paused          = false;
    s_st.espnow_paused = false;
    return true;
}

bool link_init() {
    std::snprintf(s_st.last_hub, sizeof(s_st.last_hub), "Waiting...");
    std::snprintf(s_st.last_cmd, sizeof(s_st.last_cmd), "ESP-NOW Ch1 + Grove Ready");
    std::snprintf(s_st.last_via, sizeof(s_st.last_via), "--");
    std::snprintf(s_st.chat_inbox[0], 32, "StickLink Chat Ready");
    s_st.last_rssi = -60;

    if (!s_wifi_inited) {
        esp_err_t e = esp_netif_init();
        (void)e;
        e = esp_event_loop_create_default();
        (void)e;
        esp_netif_create_default_wifi_sta();
        esp_netif_create_default_wifi_ap();

        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        if (esp_wifi_init(&cfg) != ESP_OK) {
            ESP_LOGE(TAG, "esp_wifi_init failed");
            return false;
        }
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        s_wifi_inited = true;
    }
    return start_espnow_sta();
}

void link_pause_for_wifi() {
    if (s_espnow_active) {
        esp_now_deinit();
        s_espnow_active = false;
    }
    s_paused          = true;
    s_st.espnow_paused = true;
}

void link_resume_espnow() {
    if (!s_wifi_inited) return;
    start_espnow_sta();
}

bool link_is_paused() { return s_paused; }

void link_send(uint8_t cmd, uint32_t arg1, uint32_t arg2, const char* msg) {
    if (s_paused) return;
    sl_packet_t pkt{};
    pkt.magic   = SL_MAGIC;
    pkt.version = SL_VERSION;
    pkt.cmd     = cmd;
    int bat = static_cast<int>(hw_battery_pct());
    pkt.battery_pct = static_cast<uint8_t>(bat < 0 ? 0 : (bat > 100 ? 100 : bat));
    pkt.arg1    = arg1;
    pkt.arg2    = arg2;
    std::snprintf(pkt.name, sizeof(pkt.name), "%s", hw_prefs().node_name);
    if (msg) std::snprintf(pkt.text, sizeof(pkt.text), "%s", msg);

    if (s_espnow_active) {
        esp_now_send(BROADCAST_MAC, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt));
    }
    if (!hw_grove_is_i2c_mode()) {
        hw_grove_uart_write(reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt));
    }
    if (cmd == SL_CMD_PING) s_st.ping_sent++;
    s_st.tx_count++;
}

void link_poll(bool range_geiger_on) {
    // Drain ESP-NOW queue
    while (!s_paused) {
        sl_packet_t pkt{};
        int8_t rssi = -60;
        bool got = false;
        portENTER_CRITICAL(&s_rx_mux);
        if (s_rx_tail != s_rx_head) {
            pkt  = s_rx_q[s_rx_tail];
            rssi = s_rx_rssi_q[s_rx_tail];
            s_rx_tail = (s_rx_tail + 1) & 7;
            got = true;
        }
        portEXIT_CRITICAL(&s_rx_mux);
        if (!got) break;
        handle_pkt(pkt, "RF", rssi, range_geiger_on);
    }

    // Drain Grove UART2 framed 60-byte packets
    if (!hw_grove_is_i2c_mode()) {
        uint8_t tmp[64];
        int n = hw_grove_uart_read(tmp, sizeof(tmp), 0);
        if (n > 0) {
            if (s_uart_len + static_cast<size_t>(n) > sizeof(s_uart_buf)) s_uart_len = 0;
            std::memcpy(s_uart_buf + s_uart_len, tmp, static_cast<size_t>(n));
            s_uart_len += static_cast<size_t>(n);

            while (s_uart_len >= sizeof(sl_packet_t)) {
                if (s_uart_buf[0] != (SL_MAGIC & 0xFFu) || s_uart_buf[1] != ((SL_MAGIC >> 8) & 0xFFu)) {
                    std::memmove(s_uart_buf, s_uart_buf + 1, --s_uart_len);
                    continue;
                }
                sl_packet_t pkt{};
                std::memcpy(&pkt, s_uart_buf, sizeof(sl_packet_t));
                std::memmove(s_uart_buf, s_uart_buf + sizeof(sl_packet_t), s_uart_len - sizeof(sl_packet_t));
                s_uart_len -= sizeof(sl_packet_t);
                handle_pkt(pkt, "WIRE", 0, range_geiger_on);
            }
        }
    }
}

void link_reset_range_stats() {
    s_st.ping_sent = 0;
    s_st.pong_rx   = 0;
    std::memset(s_st.rssi_hist, 0, sizeof(s_st.rssi_hist));
}

const link_stats_t&     link_get_stats() { return s_st; }
const plus2_hud_card_t& link_get_hud()   { return s_hud; }

int link_get_peer_count() {
    int c = 0;
    for (int i = 0; i < 6; ++i) if (s_peers[i].valid) c++;
    return c;
}

bool link_get_peer(int idx, link_peer_t* out) {
    if (!out || idx < 0) return false;
    int seen = 0;
    for (int i = 0; i < 6; ++i) {
        if (!s_peers[i].valid) continue;
        if (seen == idx) { *out = s_peers[i]; return true; }
        seen++;
    }
    return false;
}

} // namespace plus2
