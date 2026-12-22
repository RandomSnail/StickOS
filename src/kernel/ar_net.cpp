#include "ar_net.h"

#include "bsp/stickos_bsp.h"
#include "kernel/ar_chameleon.h"
#include "kernel/ar_profile.h"
#include "kernel/ar_sticklink.h"
#include "vfs/ar_vfs.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

#include <esp_event.h>
#include <esp_http_client.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <dirent.h>
#include <esp_netif.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>
#include <mbedtls/md.h>

#include <host/ble_hs.h>
#include <host/util/util.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>

namespace stickos {

static const char* TAG = "ar_net";

enum class net_mode_t : uint8_t {
    OFF = 0,
    WIFI,
    WIFI_AP,
    WIFI_PCAP,
    BLE_SCAN,
    BLE_HID,
    BLE_MIDI,
    BLE_BRIDGE,
    BLE_GATT
};

static std::atomic<net_mode_t> s_mode{net_mode_t::OFF};
static portMUX_TYPE            s_mux = portMUX_INITIALIZER_UNLOCKED;

// --- Wi-Fi State ---
static bool            s_netif_ready = false;
static esp_netif_t*    s_sta_netif   = nullptr;
static esp_netif_t*    s_ap_netif    = nullptr;
static httpd_handle_t  s_httpd       = nullptr;
static std::atomic<uint32_t> s_ap_reqs{0};
static bool            s_wifi_conn   = false;
static char            s_wifi_ip[16] = "0.0.0.0";
static net_ap_t        s_aps[NET_MAX_APS]{};
static int             s_ap_count    = 0;
static esp_event_handler_instance_t s_ev_wifi = nullptr;
static esp_event_handler_instance_t s_ev_ip   = nullptr;

// --- BLE Scan State ---
static net_ble_dev_t   s_ble_devs[NET_MAX_BLE_DEVS]{};
static int             s_ble_cnt     = 0;

// --- BLE HID State ---
static uint16_t        s_hid_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t        s_hid_kbd_val_h   = 0;
static uint16_t        s_hid_con_val_h   = 0;
static bool            s_nimble_running  = false;

static void wifi_event_handler(void* arg, esp_event_base_t base, int32_t id, void* data) {
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_conn = false;
        std::snprintf(s_wifi_ip, sizeof(s_wifi_ip), "0.0.0.0");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        auto* ev = static_cast<ip_event_got_ip_t*>(data);
        std::snprintf(s_wifi_ip, sizeof(s_wifi_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        s_wifi_conn = true;
        ESP_LOGI(TAG, "Wi-Fi STA Got IP: %s", s_wifi_ip);
    }
}

static bool ensure_wifi_started() {
    if (s_mode.load() == net_mode_t::WIFI) return true;
    ar_net_stop();

    if (ar_chameleon_is_active()) ar_chameleon_stop();
    if (ar_sticklink_is_active()) ar_sticklink_stop();
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    if (!s_netif_ready) {
        esp_netif_init();
        esp_err_t ev = esp_event_loop_create_default();
        if (ev != ESP_OK && ev != ESP_ERR_INVALID_STATE) {
            ar_profile_release(profile_t::WIRELESS);
            return false;
        }
        s_sta_netif = esp_netif_create_default_wifi_sta();
        s_netif_ready = true;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) {
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, nullptr, &s_ev_wifi);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, nullptr, &s_ev_ip);

    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    if (esp_wifi_start() != ESP_OK) {
        esp_wifi_deinit();
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }

    s_wifi_conn = false;
    std::snprintf(s_wifi_ip, sizeof(s_wifi_ip), "0.0.0.0");
    s_mode.store(net_mode_t::WIFI);
    return true;
}

int ar_net_wifi_scan(int max_aps) {
    if (!ensure_wifi_started()) return 0;
    if (max_aps > NET_MAX_APS) max_aps = NET_MAX_APS;

    wifi_scan_config_t sc{};
    sc.show_hidden = true;
    sc.scan_type   = WIFI_SCAN_TYPE_ACTIVE;
    sc.scan_time.active.min = 40;
    sc.scan_time.active.max = 90;

    if (esp_wifi_scan_start(&sc, true) != ESP_OK) return 0;

    uint16_t num = static_cast<uint16_t>(max_aps);
    wifi_ap_record_t recs[NET_MAX_APS]{};
    if (esp_wifi_scan_get_ap_records(&num, recs) != ESP_OK) return 0;

    s_ap_count = static_cast<int>(num);
    for (int i = 0; i < s_ap_count; ++i) {
        std::snprintf(s_aps[i].ssid, sizeof(s_aps[i].ssid), "%s",
                      recs[i].ssid[0] ? reinterpret_cast<const char*>(recs[i].ssid) : "<hidden>");
        s_aps[i].channel  = recs[i].primary;
        s_aps[i].authmode = static_cast<uint8_t>(recs[i].authmode);
        s_aps[i].rssi     = recs[i].rssi;
    }
    ESP_LOGI(TAG, "Wi-Fi scan complete: %d AP(s)", s_ap_count);
    return s_ap_count;
}

bool ar_net_wifi_get_ap(int idx, net_ap_t* out) {
    if (!out || idx < 0 || idx >= s_ap_count) return false;
    *out = s_aps[idx];
    return true;
}

bool ar_net_wifi_connect(const char* ssid, const char* pass, uint32_t timeout_ms) {
    char saved_ssid[36]{}, saved_pass[68]{};
    const char* use_ssid = ssid;
    const char* use_pass = pass;
    if (!use_ssid || !use_ssid[0]) {
        if (!bsp_get_wifi_creds(saved_ssid, sizeof(saved_ssid), saved_pass, sizeof(saved_pass))) {
            return false;
        }
        use_ssid = saved_ssid;
        use_pass = saved_pass;
    }
    if (!ensure_wifi_started()) return false;

    wifi_config_t wc{};
    std::snprintf(reinterpret_cast<char*>(wc.sta.ssid), sizeof(wc.sta.ssid), "%s", use_ssid);
    if (use_pass) std::snprintf(reinterpret_cast<char*>(wc.sta.password), sizeof(wc.sta.password), "%s", use_pass);

    s_wifi_conn = false;
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (esp_wifi_connect() != ESP_OK) return false;

    int64_t end = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000LL;
    while (!s_wifi_conn && esp_timer_get_time() < end) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return s_wifi_conn;
}

bool ar_net_wifi_is_connected(char* out_ip16) {
    if (out_ip16) std::snprintf(out_ip16, 16, "%s", s_wifi_ip);
    return s_wifi_conn;
}

int ar_net_http_req(bool is_post, const char* url, const char* body, char* resp_out, size_t resp_max) {
    if (!s_wifi_conn || !url || !url[0]) return -1;

    esp_http_client_config_t cfg{};
    cfg.url        = url;
    cfg.timeout_ms = 4000;
    cfg.method     = is_post ? HTTP_METHOD_POST : HTTP_METHOD_GET;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return -1;

    if (is_post && body) {
        esp_http_client_set_header(client, "Content-Type", "application/json");
    }

    int status = -1;
    int body_len = (is_post && body) ? static_cast<int>(std::strlen(body)) : 0;
    if (esp_http_client_open(client, body_len) == ESP_OK) {
        if (body_len > 0) {
            esp_http_client_write(client, body, body_len);
        }
        esp_http_client_fetch_headers(client);
        status = esp_http_client_get_status_code(client);
        if (resp_out && resp_max > 1) {
            int r = esp_http_client_read(client, resp_out, static_cast<int>(resp_max - 1));
            resp_out[r > 0 ? r : 0] = '\0';
        }
        esp_http_client_close(client);
    }
    esp_http_client_cleanup(client);
    return status;
}

bool ar_net_wol(const char* mac_str) {
    if (!s_wifi_conn || !mac_str) return false;
    unsigned int m[6]{};
    if (std::sscanf(mac_str, "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) != 6) {
        return false;
    }

    uint8_t pkt[102];
    std::memset(pkt, 0xFF, 6);
    for (int i = 0; i < 16; ++i) {
        for (int j = 0; j < 6; ++j) pkt[6 + i * 6 + j] = static_cast<uint8_t>(m[j]);
    }

    int sock = lwip_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) return false;
    int bcast = 1;
    lwip_setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &bcast, sizeof(bcast));

    struct sockaddr_in dst{};
    dst.sin_family      = AF_INET;
    dst.sin_port        = htons(9);
    dst.sin_addr.s_addr = INADDR_BROADCAST;

    int sent = lwip_sendto(sock, pkt, sizeof(pkt), 0, reinterpret_cast<struct sockaddr*>(&dst), sizeof(dst));
    lwip_close(sock);
    return sent == static_cast<int>(sizeof(pkt));
}

int ar_net_tcp_probe(const char* ip_str, uint16_t port, uint32_t timeout_ms) {
    if (!s_wifi_conn || !ip_str) return 0;

    int sock = lwip_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) return 0;

    int flags = lwip_fcntl(sock, F_GETFL, 0);
    lwip_fcntl(sock, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port   = htons(port);
    if (inet_aton(ip_str, &dst.sin_addr) == 0) {
        lwip_close(sock);
        return 0;
    }

    int rc = lwip_connect(sock, reinterpret_cast<struct sockaddr*>(&dst), sizeof(dst));
    bool open = (rc == 0);
    if (!open && errno == EINPROGRESS) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(sock, &wfds);
        struct timeval tv{};
        tv.tv_sec  = static_cast<long>(timeout_ms / 1000);
        tv.tv_usec = static_cast<long>((timeout_ms % 1000) * 1000);
        if (lwip_select(sock + 1, nullptr, &wfds, nullptr, &tv) > 0) {
            int err = 0;
            socklen_t elen = sizeof(err);
            lwip_getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &elen);
            open = (err == 0);
        }
    }
    lwip_close(sock);
    return open ? 1 : 0;
}

// ============================================================================
// NimBLE Passive Scanner & Beacon / AirTag Tracker + BLE HID Peripheral
// ============================================================================

static void nimble_host_task(void* param) {
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static uint8_t classify_ble_adv(const struct ble_hs_adv_fields& f, const char* name) {
    if (name && (std::strstr(name, "Chameleon") || std::strstr(name, "CHAMELEON"))) {
        return BLE_TAG_CHAMELEON;
    }
    if (name && (std::strstr(name, "M5") || std::strstr(name, "Stick") || std::strstr(name, "ESP"))) {
        return BLE_TAG_ESP32;
    }
    if (f.mfg_data && f.mfg_data_len >= 2) {
        uint16_t cid = static_cast<uint16_t>(f.mfg_data[0]) | (static_cast<uint16_t>(f.mfg_data[1]) << 8);
        if (cid == 0x004C) return BLE_TAG_APPLE;
        if (cid == 0x00E0) return BLE_TAG_GOOGLE;
    }
    for (int i = 0; i < f.num_uuids16; ++i) {
        uint16_t u = f.uuids16[i].value;
        if (u == 0xFEED) return BLE_TAG_TILE;
        if (u == 0xFEAA || u == 0xFE2C) return BLE_TAG_GOOGLE;
    }
    return BLE_TAG_GENERIC;
}

static int ble_scan_gap_cb(struct ble_gap_event* ev, void* arg) {
    (void)arg;
    if (ev->type != BLE_GAP_EVENT_DISC) return 0;

    struct ble_hs_adv_fields f{};
    ble_hs_adv_parse_fields(&f, ev->disc.data, ev->disc.length_data);

    char name[20]{};
    if (f.name && f.name_len > 0) {
        size_t n = f.name_len < 19 ? f.name_len : 19;
        std::memcpy(name, f.name, n);
        name[n] = '\0';
    }
    uint8_t ttype = classify_ble_adv(f, name);
    if (!name[0]) {
        if (ttype == BLE_TAG_APPLE)      std::snprintf(name, sizeof(name), "Apple/AirTag");
        else if (ttype == BLE_TAG_TILE)  std::snprintf(name, sizeof(name), "Tile Tracker");
        else if (ttype == BLE_TAG_GOOGLE)std::snprintf(name, sizeof(name), "Google Beacon");
        else                             std::snprintf(name, sizeof(name), "BLE Device");
    }

    uint32_t now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    const uint8_t* m = ev->disc.addr.val;

    portENTER_CRITICAL(&s_mux);
    int slot = -1;
    for (int i = 0; i < s_ble_cnt; ++i) {
        if (std::memcmp(s_ble_devs[i].mac, m, 6) == 0) { slot = i; break; }
    }
    if (slot < 0) {
        if (s_ble_cnt < NET_MAX_BLE_DEVS) {
            slot = s_ble_cnt++;
        } else {
            // Replace weakest RSSI entry
            int weakest = 0;
            for (int i = 1; i < NET_MAX_BLE_DEVS; ++i) {
                if (s_ble_devs[i].rssi < s_ble_devs[weakest].rssi) weakest = i;
            }
            if (ev->disc.rssi > s_ble_devs[weakest].rssi) slot = weakest;
        }
    }
    if (slot >= 0) {
        auto& d = s_ble_devs[slot];
        d.valid        = true;
        d.rssi         = ev->disc.rssi;
        d.tag_type     = ttype;
        d.last_seen_ms = now_ms;
        std::memcpy(d.mac, m, 6);
        std::snprintf(d.mac_str, sizeof(d.mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
                      m[5], m[4], m[3], m[2], m[1], m[0]);
        if (f.name && f.name_len > 0) {
            std::snprintf(d.name, sizeof(d.name), "%s", name);
        } else if (!d.name[0]) {
            std::snprintf(d.name, sizeof(d.name), "%s", name);
        }
    }
    portEXIT_CRITICAL(&s_mux);
    return 0;
}

static void ble_scan_on_sync() {
    uint8_t own_addr_type = 0;
    ble_hs_id_infer_auto(0, &own_addr_type);
    struct ble_gap_disc_params dp{};
    dp.passive           = 1;
    dp.filter_duplicates = 0; // Keep live RSSI updates for Hot/Cold tracker!
    dp.itvl              = 0x30;
    dp.window            = 0x20;
    ble_gap_disc(own_addr_type, BLE_HS_FOREVER, &dp, ble_scan_gap_cb, nullptr);
}

bool ar_net_ble_scan_start() {
    if (s_mode.load() == net_mode_t::BLE_SCAN) return true;
    ar_net_stop();

    if (ar_chameleon_is_active()) ar_chameleon_stop();
    if (ar_sticklink_is_active()) ar_sticklink_stop();
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    portENTER_CRITICAL(&s_mux);
    std::memset(s_ble_devs, 0, sizeof(s_ble_devs));
    s_ble_cnt = 0;
    portEXIT_CRITICAL(&s_mux);

    if (nimble_port_init() != ESP_OK) {
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }
    ble_hs_cfg.sync_cb = ble_scan_on_sync;
    nimble_port_freertos_init(nimble_host_task);
    s_nimble_running = true;
    s_mode.store(net_mode_t::BLE_SCAN);
    ESP_LOGI(TAG, "BLE Beacon & AirTag Scanner started");
    return true;
}

int ar_net_ble_get_count() {
    return s_ble_cnt;
}

bool ar_net_ble_get_dev(int idx, net_ble_dev_t* out) {
    if (!out || idx < 0) return false;
    net_ble_dev_t tmp[NET_MAX_BLE_DEVS]{};
    int cnt = 0;
    portENTER_CRITICAL(&s_mux);
    cnt = s_ble_cnt;
    if (cnt > 0) std::memcpy(tmp, s_ble_devs, static_cast<size_t>(cnt) * sizeof(net_ble_dev_t));
    portEXIT_CRITICAL(&s_mux);

    if (idx >= cnt) return false;
    std::sort(tmp, tmp + cnt, [](const net_ble_dev_t& a, const net_ble_dev_t& b) {
        return a.rssi > b.rssi;
    });
    *out = tmp[idx];
    return true;
}

// --- Minimal BLE HID-over-GATT (HOGP 0x1812) Keyboard + Consumer Remote ---
static const uint8_t HID_REPORT_MAP[] = {
    // Report ID 1: Standard Keyboard (8 bytes)
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07,
    0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0,
    // Report ID 2: Consumer Control (Volume Up=Shutter, Play/Pause)
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02,
    0x15, 0x00, 0x26, 0xFF, 0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03,
    0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0
};

static const uint8_t HID_INFO_VAL[4]   = {0x11, 0x01, 0x00, 0x02}; // HID v1.11, NormallyConnectable
static const uint8_t REF_KBD_IN[2]     = {0x01, 0x01};             // Report ID 1, Input
static const uint8_t REF_CON_IN[2]     = {0x02, 0x01};             // Report ID 2, Input
static uint8_t       s_hid_proto_mode  = 1;

static int hid_chr_access_cb(uint16_t conn_h, uint16_t attr_h, struct ble_gatt_access_ctxt* ctxt, void* arg) {
    (void)conn_h; (void)attr_h;
    intptr_t kind = reinterpret_cast<intptr_t>(arg);
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        if (kind == 1) return os_mbuf_append(ctxt->om, HID_INFO_VAL, sizeof(HID_INFO_VAL)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        if (kind == 2) return os_mbuf_append(ctxt->om, HID_REPORT_MAP, sizeof(HID_REPORT_MAP)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        if (kind == 3) return os_mbuf_append(ctxt->om, &s_hid_proto_mode, 1) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        uint8_t zero[8]{};
        return os_mbuf_append(ctxt->om, zero, 8) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    } else if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR && kind == 3) {
        uint16_t out_len = 0;
        ble_hs_mbuf_to_flat(ctxt->om, &s_hid_proto_mode, 1, &out_len);
        return 0;
    }
    return 0;
}

static int hid_dsc_access_cb(uint16_t conn_h, uint16_t attr_h, struct ble_gatt_access_ctxt* ctxt, void* arg) {
    (void)conn_h; (void)attr_h;
    const uint8_t* ref = static_cast<const uint8_t*>(arg);
    return os_mbuf_append(ctxt->om, ref, 2) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static const ble_uuid16_t UUID_SVC_HID   = BLE_UUID16_INIT(0x1812);
static const ble_uuid16_t UUID_CHR_INFO  = BLE_UUID16_INIT(0x2A4A);
static const ble_uuid16_t UUID_CHR_MAP   = BLE_UUID16_INIT(0x2A4B);
static const ble_uuid16_t UUID_CHR_CP    = BLE_UUID16_INIT(0x2A4C);
static const ble_uuid16_t UUID_CHR_RPT   = BLE_UUID16_INIT(0x2A4D);
static const ble_uuid16_t UUID_CHR_PM    = BLE_UUID16_INIT(0x2A4E);
static const ble_uuid16_t UUID_DSC_REF   = BLE_UUID16_INIT(0x2908);

static struct ble_gatt_dsc_def s_kbd_dscs[2] = {
    { &UUID_DSC_REF.u, BLE_ATT_F_READ, 0, hid_dsc_access_cb, const_cast<uint8_t*>(REF_KBD_IN) },
    { nullptr, 0, 0, nullptr, nullptr }
};
static struct ble_gatt_dsc_def s_con_dscs[2] = {
    { &UUID_DSC_REF.u, BLE_ATT_F_READ, 0, hid_dsc_access_cb, const_cast<uint8_t*>(REF_CON_IN) },
    { nullptr, 0, 0, nullptr, nullptr }
};

static struct ble_gatt_chr_def s_hid_chrs[7] = {
    { &UUID_CHR_INFO.u, hid_chr_access_cb, reinterpret_cast<void*>(1), nullptr, BLE_GATT_CHR_F_READ, 0, nullptr, nullptr },
    { &UUID_CHR_MAP.u,  hid_chr_access_cb, reinterpret_cast<void*>(2), nullptr, BLE_GATT_CHR_F_READ, 0, nullptr, nullptr },
    { &UUID_CHR_PM.u,   hid_chr_access_cb, reinterpret_cast<void*>(3), nullptr, BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP, 0, nullptr, nullptr },
    { &UUID_CHR_CP.u,   hid_chr_access_cb, reinterpret_cast<void*>(4), nullptr, BLE_GATT_CHR_F_WRITE_NO_RSP, 0, nullptr, nullptr },
    { &UUID_CHR_RPT.u,  hid_chr_access_cb, reinterpret_cast<void*>(5), s_kbd_dscs, BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY, 0, &s_hid_kbd_val_h, nullptr },
    { &UUID_CHR_RPT.u,  hid_chr_access_cb, reinterpret_cast<void*>(6), s_con_dscs, BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY, 0, &s_hid_con_val_h, nullptr },
    { nullptr, nullptr, nullptr, nullptr, 0, 0, nullptr, nullptr }
};

static const struct ble_gatt_svc_def s_hid_svcs[2] = {
    { BLE_GATT_SVC_TYPE_PRIMARY, &UUID_SVC_HID.u, nullptr, s_hid_chrs },
    { 0, nullptr, nullptr, nullptr }
};

static void hid_start_adv();

static int ble_hid_gap_cb(struct ble_gap_event* ev, void* arg) {
    (void)arg;
    if (ev->type == BLE_GAP_EVENT_CONNECT) {
        if (ev->connect.status == 0) {
            s_hid_conn_handle = ev->connect.conn_handle;
            ESP_LOGI(TAG, "BLE HID Remote connected (handle=%u)", s_hid_conn_handle);
        } else {
            hid_start_adv();
        }
    } else if (ev->type == BLE_GAP_EVENT_DISCONNECT) {
        s_hid_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        if (s_mode.load() == net_mode_t::BLE_HID) hid_start_adv();
    }
    return 0;
}

static void hid_start_adv() {
    uint8_t own_addr_type = 0;
    ble_hs_id_infer_auto(0, &own_addr_type);

    struct ble_hs_adv_fields f{};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    const char* name = "StickOS-Remote";
    f.name = reinterpret_cast<const uint8_t*>(name);
    f.name_len = static_cast<uint8_t>(std::strlen(name));
    f.name_is_complete = 1;
    f.appearance = 0x03C1; // HID Keyboard
    f.appearance_is_present = 1;
    static const ble_uuid16_t hid_u = BLE_UUID16_INIT(0x1812);
    f.uuids16 = const_cast<ble_uuid16_t*>(&hid_u);
    f.num_uuids16 = 1;
    f.uuids16_is_complete = 1;
    ble_gap_adv_set_fields(&f);

    struct ble_gap_adv_params ap{};
    ap.conn_mode = BLE_GAP_CONN_MODE_UND;
    ap.disc_mode = BLE_GAP_DISC_MODE_GEN;
    ble_gap_adv_start(own_addr_type, nullptr, BLE_HS_FOREVER, &ap, ble_hid_gap_cb, nullptr);
}

static void ble_hid_on_sync() {
    hid_start_adv();
}

bool ar_net_ble_hid_start() {
    if (s_mode.load() == net_mode_t::BLE_HID) return true;
    ar_net_stop();

    if (ar_chameleon_is_active()) ar_chameleon_stop();
    if (ar_sticklink_is_active()) ar_sticklink_stop();
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    s_hid_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    if (nimble_port_init() != ESP_OK) {
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("StickOS-Remote");
    ble_gatts_count_cfg(s_hid_svcs);
    ble_gatts_add_svcs(s_hid_svcs);

    ble_hs_cfg.sync_cb = ble_hid_on_sync;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_our_key_dist   = BLE_SM_PAIR_KEY_DIST_ENC;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC;

    nimble_port_freertos_init(nimble_host_task);
    s_nimble_running = true;
    s_mode.store(net_mode_t::BLE_HID);
    ESP_LOGI(TAG, "BLE HID Remote ('StickOS-Remote') advertising");
    return true;
}

bool ar_net_ble_hid_is_connected() {
    return (s_mode.load() == net_mode_t::BLE_HID && s_hid_conn_handle != BLE_HS_CONN_HANDLE_NONE);
}

bool ar_net_ble_hid_send(uint8_t usage_page, uint16_t code) {
    if (!ar_net_ble_hid_is_connected()) return false;
    if (usage_page == 0) {
        // Keyboard key press + release
        uint8_t down[8] = {0, 0, static_cast<uint8_t>(code & 0xFF), 0, 0, 0, 0, 0};
        uint8_t up[8]{};
        struct os_mbuf* om1 = ble_hs_mbuf_from_flat(down, sizeof(down));
        if (om1) ble_gatts_notify_custom(s_hid_conn_handle, s_hid_kbd_val_h, om1);
        vTaskDelay(pdMS_TO_TICKS(30));
        struct os_mbuf* om2 = ble_hs_mbuf_from_flat(up, sizeof(up));
        if (om2) ble_gatts_notify_custom(s_hid_conn_handle, s_hid_kbd_val_h, om2);
        return true;
    } else {
        // Consumer control (e.g. 0x00E9 Volume Up = Camera Shutter, 0x00CD Play/Pause)
        uint8_t down[2] = {static_cast<uint8_t>(code & 0xFF), static_cast<uint8_t>((code >> 8) & 0xFF)};
        uint8_t up[2]   = {0, 0};
        struct os_mbuf* om1 = ble_hs_mbuf_from_flat(down, sizeof(down));
        if (om1) ble_gatts_notify_custom(s_hid_conn_handle, s_hid_con_val_h, om1);
        vTaskDelay(pdMS_TO_TICKS(35));
        struct os_mbuf* om2 = ble_hs_mbuf_from_flat(up, sizeof(up));
        if (om2) ble_gatts_notify_custom(s_hid_conn_handle, s_hid_con_val_h, om2);
        return true;
    }
}

bool ar_net_is_active() {
    return s_mode.load() != net_mode_t::OFF;
}

void ar_net_stop() {
    net_mode_t cur = s_mode.exchange(net_mode_t::OFF);
    if (cur == net_mode_t::OFF) return;

    if (cur == net_mode_t::WIFI || cur == net_mode_t::WIFI_AP || cur == net_mode_t::WIFI_PCAP) {
        if (cur == net_mode_t::WIFI_PCAP) {
            esp_wifi_set_promiscuous(false);
            esp_wifi_set_promiscuous_rx_cb(nullptr);
            extern void ar_net_pcap_close_file_internal();
            ar_net_pcap_close_file_internal();
        }
        if (s_httpd) { httpd_stop(s_httpd); s_httpd = nullptr; }
        if (s_ev_wifi) { esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_ev_wifi); s_ev_wifi = nullptr; }
        if (s_ev_ip)   { esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_ev_ip); s_ev_ip = nullptr; }
        esp_wifi_disconnect();
        esp_wifi_stop();
        esp_wifi_deinit();
        s_wifi_conn = false;
    } else if (s_nimble_running) {
        ble_gap_disc_cancel();
        ble_gap_adv_stop();
        nimble_port_stop();
        nimble_port_deinit();
        s_nimble_running  = false;
        s_hid_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    }
    ar_profile_release(profile_t::WIRELESS);
    ESP_LOGI(TAG, "ar_net stopped & wireless DRAM released");
}

// ============================================================================
// Air-Gapped RFC 6238 TOTP (HMAC-SHA1 via mbedTLS) & Hardware TRNG
// ============================================================================

static int base32_decode(const char* in, uint8_t* out, size_t max_out) {
    if (!in || !out) return -1;
    uint32_t buf = 0;
    int bits = 0;
    size_t out_n = 0;
    for (const char* p = in; *p; ++p) {
        char c = static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
        if (c == ' ' || c == '-' || c == '=') continue;
        int val = -1;
        if (c >= 'A' && c <= 'Z')      val = c - 'A';
        else if (c >= '2' && c <= '7') val = 26 + (c - '2');
        else return -1;
        buf = (buf << 5) | static_cast<uint32_t>(val);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            if (out_n < max_out) out[out_n++] = static_cast<uint8_t>((buf >> bits) & 0xFF);
        }
    }
    return static_cast<int>(out_n);
}

int32_t ar_net_totp_calc(const char* base32_secret, uint64_t epoch_sec) {
    uint8_t key[64]{};
    int key_len = base32_decode(base32_secret, key, sizeof(key));
    if (key_len <= 0) return -1;

    uint64_t step = epoch_sec / 30ULL;
    uint8_t msg[8];
    for (int i = 7; i >= 0; --i) {
        msg[i] = static_cast<uint8_t>(step & 0xFF);
        step >>= 8;
    }

    uint8_t digest[20]{};
    const mbedtls_md_info_t* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA1);
    if (!md) return -1;
    if (mbedtls_md_hmac(md, key, static_cast<size_t>(key_len), msg, 8, digest) != 0) return -1;

    int off = digest[19] & 0x0F;
    uint32_t bin = (static_cast<uint32_t>(digest[off] & 0x7F) << 24) |
                   (static_cast<uint32_t>(digest[off + 1]) << 16) |
                   (static_cast<uint32_t>(digest[off + 2]) << 8) |
                   static_cast<uint32_t>(digest[off + 3]);
    return static_cast<int32_t>(bin % 1000000u);
}

uint32_t ar_net_trng() {
    return esp_random();
}

// ============================================================================
// Local Wi-Fi SoftAP File Share Server (http://192.168.4.1/)
// ============================================================================

static esp_err_t ap_root_handler(httpd_req_t* req) {
    s_ap_reqs.fetch_add(1, std::memory_order_relaxed);
    httpd_resp_set_type(req, "text/html");
    httpd_resp_sendstr_chunk(req,
        "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>StickOS File Share</title>"
        "<style>body{background:#0b1017;color:#e6eef8;font-family:sans-serif;padding:18px;}"
        "h2{color:#22d3ee}li{margin:8px 0}a{color:#34d399}</style></head><body>"
        "<h2>StickOS Pocket File Share</h2><p>Connected to M5StickS3 (192.168.4.1)</p><ul>");

    const char* roots[2] = {"/sd", "/flash/apps"};
    for (int r = 0; r < 2; ++r) {
        DIR* d = opendir(roots[r]);
        if (!d) continue;
        while (struct dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            char row[160];
            std::snprintf(row, sizeof(row), "<li><strong>%s/</strong>%s</li>", roots[r], e->d_name);
            httpd_resp_sendstr_chunk(req, row);
        }
        closedir(d);
    }
    httpd_resp_sendstr_chunk(req, "</ul><p><a href='/stats'>Live /stats JSON</a></p></body></html>");
    httpd_resp_sendstr_chunk(req, nullptr);
    return ESP_OK;
}

static esp_err_t ap_stats_handler(httpd_req_t* req) {
    s_ap_reqs.fetch_add(1, std::memory_order_relaxed);
    auto pwr = bsp_read_power();
    auto mem = ar_profile_get_mem();
    char json[256];
    std::snprintf(json, sizeof(json),
                  "{\"device\":\"M5StickS3\",\"fw\":\"StickOS v2.1\","
                  "\"battery_pct\":%ld,\"battery_mv\":%ld,\"charging\":%s,"
                  "\"sram_free\":%u,\"psram_free\":%u,\"uptime_s\":%lu}",
                  static_cast<long>(pwr.battery_pct), static_cast<long>(pwr.battery_mv),
                  pwr.is_charging ? "true" : "false",
                  static_cast<unsigned>(mem.sram_free), static_cast<unsigned>(mem.psram_free),
                  static_cast<unsigned long>(esp_timer_get_time() / 1000000LL));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, json);
}

bool ar_net_ap_share_start(const char* ssid, uint32_t* out_reqs) {
    if (out_reqs) *out_reqs = s_ap_reqs.load();
    if (s_mode.load() == net_mode_t::WIFI_AP) return true;
    ar_net_stop();

    if (ar_chameleon_is_active()) ar_chameleon_stop();
    if (ar_sticklink_is_active()) ar_sticklink_stop();
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    if (!s_netif_ready) {
        esp_netif_init();
        esp_event_loop_create_default();
        s_sta_netif = esp_netif_create_default_wifi_sta();
        s_netif_ready = true;
    }
    if (!s_ap_netif) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) {
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }

    wifi_config_t ap_cfg{};
    const char* name = (ssid && ssid[0]) ? ssid : "StickOS-Share";
    std::snprintf(reinterpret_cast<char*>(ap_cfg.ap.ssid), sizeof(ap_cfg.ap.ssid), "%s", name);
    ap_cfg.ap.ssid_len       = static_cast<uint8_t>(std::strlen(name));
    ap_cfg.ap.channel        = 6;
    ap_cfg.ap.max_connection = 4;
    ap_cfg.ap.authmode       = WIFI_AUTH_OPEN;

    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    if (esp_wifi_start() != ESP_OK) {
        esp_wifi_deinit();
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }

    s_ap_reqs.store(0);
    httpd_config_t hcfg = HTTPD_DEFAULT_CONFIG();
    hcfg.lru_purge_enable = true;
    if (httpd_start(&s_httpd, &hcfg) == ESP_OK) {
        httpd_uri_t root_uri{};
        root_uri.uri     = "/";
        root_uri.method  = HTTP_GET;
        root_uri.handler = ap_root_handler;
        httpd_register_uri_handler(s_httpd, &root_uri);

        httpd_uri_t stats_uri{};
        stats_uri.uri     = "/stats";
        stats_uri.method  = HTTP_GET;
        stats_uri.handler = ap_stats_handler;
        httpd_register_uri_handler(s_httpd, &stats_uri);
    }

    s_mode.store(net_mode_t::WIFI_AP);
    ESP_LOGI(TAG, "SoftAP File Share '%s' live at http://192.168.4.1/", name);
    return true;
}

uint32_t ar_net_ap_share_get_reqs() {
    return s_ap_reqs.load();
}

// ============================================================================
// v2.1: Wi-Fi Promiscuous Packet Monitor & Standard libpcap (.pcap) Logger
// ============================================================================

static std::atomic<uint32_t> s_pcap_beacons{0};
static std::atomic<uint32_t> s_pcap_probes{0};
static std::atomic<uint32_t> s_pcap_data{0};
static std::atomic<uint32_t> s_pcap_deauths{0};
static FILE*                 s_pcap_fp    = nullptr;
static uint32_t              s_pcap_bytes = 0;
static uint32_t              s_pcap_cap   = 0;

// Small lock-free single-slot staging buffer from Wi-Fi RX callback -> main poll
static uint8_t  s_pcap_pkt_buf[256]{};
static uint16_t s_pcap_pkt_len = 0;
static bool     s_pcap_pkt_rdy = false;

void ar_net_pcap_close_file_internal() {
    if (s_pcap_fp) {
        std::fclose(s_pcap_fp);
        s_pcap_fp = nullptr;
    }
}

static void wifi_promisc_cb(void* buf, wifi_promiscuous_pkt_type_t type) {
    if (!buf) return;
    auto* ppkt = static_cast<wifi_promiscuous_pkt_t*>(buf);
    const uint8_t* pl = ppkt->payload;
    uint16_t len = static_cast<uint16_t>(ppkt->rx_ctrl.sig_len);
    if (len < 2) return;

    uint8_t fc0 = pl[0];
    uint8_t ftype = (fc0 >> 2) & 0x03;
    uint8_t fsub  = (fc0 >> 4) & 0x0F;

    if (ftype == 0) { // Management
        if (fsub == 8)      s_pcap_beacons.fetch_add(1, std::memory_order_relaxed);
        else if (fsub == 4) s_pcap_probes.fetch_add(1, std::memory_order_relaxed);
        else if (fsub == 12 || fsub == 10) s_pcap_deauths.fetch_add(1, std::memory_order_relaxed);
    } else if (type == WIFI_PKT_DATA || ftype == 2) {
        s_pcap_data.fetch_add(1, std::memory_order_relaxed);
    }

    if (s_pcap_fp && s_pcap_bytes < s_pcap_cap && !s_pcap_pkt_rdy) {
        uint16_t cap_n = len > sizeof(s_pcap_pkt_buf) ? static_cast<uint16_t>(sizeof(s_pcap_pkt_buf)) : len;
        portENTER_CRITICAL(&s_mux);
        if (!s_pcap_pkt_rdy) {
            std::memcpy(s_pcap_pkt_buf, pl, cap_n);
            s_pcap_pkt_len = cap_n;
            s_pcap_pkt_rdy = true;
        }
        portEXIT_CRITICAL(&s_mux);
    }
}

bool ar_net_pcap_start(uint8_t channel, bool save_file) {
    if (s_mode.load() == net_mode_t::WIFI_PCAP) {
        if (channel >= 1 && channel <= 13) esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
        return true;
    }
    ar_net_stop();
    if (ar_chameleon_is_active()) ar_chameleon_stop();
    if (ar_sticklink_is_active()) ar_sticklink_stop();
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    if (!s_netif_ready) {
        esp_netif_init();
        esp_event_loop_create_default();
        s_sta_netif = esp_netif_create_default_wifi_sta();
        s_netif_ready = true;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) {
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    if (esp_wifi_start() != ESP_OK) {
        esp_wifi_deinit();
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }

    s_pcap_beacons.store(0);
    s_pcap_probes.store(0);
    s_pcap_data.store(0);
    s_pcap_deauths.store(0);
    s_pcap_bytes   = 0;
    s_pcap_pkt_rdy = false;

    if (save_file) {
        auto vinfo = ar_vfs_get_info();
        const char* root = vinfo.sd_mounted ? "/sd/data" : "/flash/data";
        char dir[96], path[144];
        mkdir(root, 0775);
        std::snprintf(dir, sizeof(dir), "%s/wifi_pcap", root);
        mkdir(dir, 0775);
        std::snprintf(path, sizeof(path), "%s/capture.pcap", dir);
        s_pcap_fp = std::fopen(path, "wb");
        if (s_pcap_fp) {
            // Standard libpcap global header (little-endian, LINKTYPE_IEEE802_11 = 105)
            uint32_t gh[6] = {0xA1B2C3D4u, 0x00040002u, 0u, 0u, 256u, 105u};
            std::fwrite(gh, 1, sizeof(gh), s_pcap_fp);
            s_pcap_bytes = sizeof(gh);
            s_pcap_cap   = vinfo.sd_mounted ? (512u * 1024u) : (64u * 1024u);
        }
    }

    uint8_t ch = (channel >= 1 && channel <= 13) ? channel : 1;
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
    esp_wifi_set_promiscuous_rx_cb(wifi_promisc_cb);
    esp_wifi_set_promiscuous(true);
    s_mode.store(net_mode_t::WIFI_PCAP);
    ESP_LOGI(TAG, "Wi-Fi Promiscuous PCAP started on ch %u", static_cast<unsigned>(ch));
    return true;
}

void ar_net_pcap_set_channel(uint8_t channel) {
    if (s_mode.load() == net_mode_t::WIFI_PCAP && channel >= 1 && channel <= 13) {
        esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    }
}

bool ar_net_pcap_poll(uint32_t out5[5]) {
    if (s_mode.load() != net_mode_t::WIFI_PCAP) return false;
    // Flush staged packet to .pcap file safely from main Wasm thread (not Wi-Fi ISR!)
    if (s_pcap_fp && s_pcap_pkt_rdy && s_pcap_bytes < s_pcap_cap) {
        uint8_t local[256];
        uint16_t len = 0;
        portENTER_CRITICAL(&s_mux);
        if (s_pcap_pkt_rdy) {
            len = s_pcap_pkt_len;
            std::memcpy(local, s_pcap_pkt_buf, len);
            s_pcap_pkt_rdy = false;
        }
        portEXIT_CRITICAL(&s_mux);
        if (len > 0) {
            int64_t us = esp_timer_get_time();
            uint32_t rh[4] = {
                static_cast<uint32_t>(us / 1000000LL),
                static_cast<uint32_t>(us % 1000000LL),
                len, len
            };
            std::fwrite(rh, 1, sizeof(rh), s_pcap_fp);
            std::fwrite(local, 1, len, s_pcap_fp);
            s_pcap_bytes += static_cast<uint32_t>(sizeof(rh) + len);
        }
    }
    if (out5) {
        out5[0] = s_pcap_beacons.load();
        out5[1] = s_pcap_probes.load();
        out5[2] = s_pcap_data.load();
        out5[3] = s_pcap_deauths.load();
        out5[4] = s_pcap_bytes;
    }
    return true;
}

// ============================================================================
// v2.1: BLE MIDI Peripheral ("StickOS-MIDI") — Apple/MMA BLE-MIDI 1.0
// ============================================================================

static const ble_uuid128_t UUID_SVC_MIDI = BLE_UUID128_INIT(
    0x00, 0xC7, 0xC4, 0x4E, 0xE3, 0x6C, 0x51, 0xA7,
    0x33, 0x4B, 0xE8, 0xED, 0x5A, 0x0E, 0xB8, 0x03
);
static const ble_uuid128_t UUID_CHR_MIDI = BLE_UUID128_INIT(
    0xF3, 0x6B, 0x10, 0x9D, 0x66, 0xF2, 0xA9, 0xA1,
    0x12, 0x41, 0x68, 0x38, 0xDB, 0xE5, 0x72, 0x77
);

static uint16_t s_midi_conn_h = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_midi_val_h  = 0;

static int midi_chr_cb(uint16_t ch, uint16_t ah, struct ble_gatt_access_ctxt* ctxt, void* arg) {
    (void)ch; (void)ah; (void)ctxt; (void)arg;
    return 0;
}

static struct ble_gatt_chr_def s_midi_chrs[2] = {
    { &UUID_CHR_MIDI.u, midi_chr_cb, nullptr, nullptr,
      BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_NOTIFY, 0, &s_midi_val_h, nullptr },
    { nullptr, nullptr, nullptr, nullptr, 0, 0, nullptr, nullptr }
};
static const struct ble_gatt_svc_def s_midi_svcs[2] = {
    { BLE_GATT_SVC_TYPE_PRIMARY, &UUID_SVC_MIDI.u, nullptr, s_midi_chrs },
    { 0, nullptr, nullptr, nullptr }
};

static void midi_start_adv();
static int ble_midi_gap_cb(struct ble_gap_event* ev, void* arg) {
    (void)arg;
    if (ev->type == BLE_GAP_EVENT_CONNECT) {
        if (ev->connect.status == 0) s_midi_conn_h = ev->connect.conn_handle;
        else midi_start_adv();
    } else if (ev->type == BLE_GAP_EVENT_DISCONNECT) {
        s_midi_conn_h = BLE_HS_CONN_HANDLE_NONE;
        if (s_mode.load() == net_mode_t::BLE_MIDI) midi_start_adv();
    }
    return 0;
}

static void midi_start_adv() {
    uint8_t own_addr_type = 0;
    ble_hs_id_infer_auto(0, &own_addr_type);
    struct ble_hs_adv_fields f{};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.uuids128 = const_cast<ble_uuid128_t*>(&UUID_SVC_MIDI);
    f.num_uuids128 = 1;
    f.uuids128_is_complete = 1;
    ble_gap_adv_set_fields(&f);

    struct ble_hs_adv_fields sr{};
    const char* name = "StickOS-MIDI";
    sr.name = reinterpret_cast<const uint8_t*>(name);
    sr.name_len = static_cast<uint8_t>(std::strlen(name));
    sr.name_is_complete = 1;
    ble_gap_adv_rsp_set_fields(&sr);

    struct ble_gap_adv_params ap{};
    ap.conn_mode = BLE_GAP_CONN_MODE_UND;
    ap.disc_mode = BLE_GAP_DISC_MODE_GEN;
    ble_gap_adv_start(own_addr_type, nullptr, BLE_HS_FOREVER, &ap, ble_midi_gap_cb, nullptr);
}

static void ble_midi_on_sync() { midi_start_adv(); }

bool ar_net_ble_midi_start() {
    if (s_mode.load() == net_mode_t::BLE_MIDI) return true;
    ar_net_stop();
    if (ar_chameleon_is_active()) ar_chameleon_stop();
    if (ar_sticklink_is_active()) ar_sticklink_stop();
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    s_midi_conn_h = BLE_HS_CONN_HANDLE_NONE;
    if (nimble_port_init() != ESP_OK) {
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("StickOS-MIDI");
    ble_gatts_count_cfg(s_midi_svcs);
    ble_gatts_add_svcs(s_midi_svcs);
    ble_hs_cfg.sync_cb = ble_midi_on_sync;
    nimble_port_freertos_init(nimble_host_task);
    s_nimble_running = true;
    s_mode.store(net_mode_t::BLE_MIDI);
    ESP_LOGI(TAG, "BLE MIDI Peripheral ('StickOS-MIDI') advertising");
    return true;
}

bool ar_net_ble_midi_is_connected() {
    return (s_mode.load() == net_mode_t::BLE_MIDI && s_midi_conn_h != BLE_HS_CONN_HANDLE_NONE);
}

bool ar_net_ble_midi_send(uint8_t status, uint8_t data1, uint8_t data2) {
    if (!ar_net_ble_midi_is_connected()) return false;
    uint32_t ms = static_cast<uint32_t>(esp_timer_get_time() / 1000) & 0x1FFFu;
    uint8_t pkt[5] = {
        static_cast<uint8_t>(0x80u | ((ms >> 7) & 0x3Fu)),
        static_cast<uint8_t>(0x80u | (ms & 0x7Fu)),
        status, data1, data2
    };
    struct os_mbuf* om = ble_hs_mbuf_from_flat(pkt, sizeof(pkt));
    if (!om) return false;
    return ble_gatts_notify_custom(s_midi_conn_h, s_midi_val_h, om) == 0;
}

// ============================================================================
// v2.1: BLE NUS -> USB HID Bridge Peripheral ("StickOS-Bridge")
// ============================================================================

static const ble_uuid128_t UUID_SVC_NUS = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e
);
static const ble_uuid128_t UUID_CHR_NUS_RX = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e
);
static const ble_uuid128_t UUID_CHR_NUS_TX = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e
);

static uint16_t s_br_conn_h = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_br_tx_h   = 0;
static char     s_br_rx_buf[256]{};
static size_t   s_br_rx_len = 0;

static int bridge_rx_cb(uint16_t ch, uint16_t ah, struct ble_gatt_access_ctxt* ctxt, void* arg) {
    (void)ch; (void)ah; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR && ctxt->om) {
        uint8_t tmp[64];
        uint16_t n = OS_MBUF_PKTLEN(ctxt->om);
        if (n > sizeof(tmp)) n = sizeof(tmp);
        ble_hs_mbuf_to_flat(ctxt->om, tmp, n, nullptr);
        portENTER_CRITICAL(&s_mux);
        size_t space = sizeof(s_br_rx_buf) - 1 - s_br_rx_len;
        size_t copy = n < space ? n : space;
        if (copy > 0) {
            std::memcpy(s_br_rx_buf + s_br_rx_len, tmp, copy);
            s_br_rx_len += copy;
            s_br_rx_buf[s_br_rx_len] = '\0';
        }
        portEXIT_CRITICAL(&s_mux);
    }
    return 0;
}

static struct ble_gatt_chr_def s_br_chrs[3] = {
    { &UUID_CHR_NUS_RX.u, bridge_rx_cb, nullptr, nullptr,
      BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP, 0, nullptr, nullptr },
    { &UUID_CHR_NUS_TX.u, bridge_rx_cb, nullptr, nullptr,
      BLE_GATT_CHR_F_NOTIFY, 0, &s_br_tx_h, nullptr },
    { nullptr, nullptr, nullptr, nullptr, 0, 0, nullptr, nullptr }
};
static const struct ble_gatt_svc_def s_br_svcs[2] = {
    { BLE_GATT_SVC_TYPE_PRIMARY, &UUID_SVC_NUS.u, nullptr, s_br_chrs },
    { 0, nullptr, nullptr, nullptr }
};

static void bridge_start_adv();
static int ble_bridge_gap_cb(struct ble_gap_event* ev, void* arg) {
    (void)arg;
    if (ev->type == BLE_GAP_EVENT_CONNECT) {
        if (ev->connect.status == 0) s_br_conn_h = ev->connect.conn_handle;
        else bridge_start_adv();
    } else if (ev->type == BLE_GAP_EVENT_DISCONNECT) {
        s_br_conn_h = BLE_HS_CONN_HANDLE_NONE;
        if (s_mode.load() == net_mode_t::BLE_BRIDGE) bridge_start_adv();
    }
    return 0;
}

static void bridge_start_adv() {
    uint8_t own_addr_type = 0;
    ble_hs_id_infer_auto(0, &own_addr_type);
    struct ble_hs_adv_fields f{};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    const char* name = "StickOS-Bridge";
    f.name = reinterpret_cast<const uint8_t*>(name);
    f.name_len = static_cast<uint8_t>(std::strlen(name));
    f.name_is_complete = 1;
    ble_gap_adv_set_fields(&f);

    struct ble_hs_adv_fields sr{};
    sr.uuids128 = const_cast<ble_uuid128_t*>(&UUID_SVC_NUS);
    sr.num_uuids128 = 1;
    sr.uuids128_is_complete = 1;
    ble_gap_adv_rsp_set_fields(&sr);

    struct ble_gap_adv_params ap{};
    ap.conn_mode = BLE_GAP_CONN_MODE_UND;
    ap.disc_mode = BLE_GAP_DISC_MODE_GEN;
    ble_gap_adv_start(own_addr_type, nullptr, BLE_HS_FOREVER, &ap, ble_bridge_gap_cb, nullptr);
}

static void ble_bridge_on_sync() { bridge_start_adv(); }

bool ar_net_ble_bridge_start() {
    if (s_mode.load() == net_mode_t::BLE_BRIDGE) return true;
    ar_net_stop();
    if (ar_chameleon_is_active()) ar_chameleon_stop();
    if (ar_sticklink_is_active()) ar_sticklink_stop();
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    s_br_conn_h = BLE_HS_CONN_HANDLE_NONE;
    s_br_rx_len = 0;
    if (nimble_port_init() != ESP_OK) {
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("StickOS-Bridge");
    ble_gatts_count_cfg(s_br_svcs);
    ble_gatts_add_svcs(s_br_svcs);
    ble_hs_cfg.sync_cb = ble_bridge_on_sync;
    nimble_port_freertos_init(nimble_host_task);
    s_nimble_running = true;
    s_mode.store(net_mode_t::BLE_BRIDGE);
    ESP_LOGI(TAG, "BLE-to-USB HID Bridge ('StickOS-Bridge') advertising");
    return true;
}

bool ar_net_ble_bridge_is_connected() {
    return (s_mode.load() == net_mode_t::BLE_BRIDGE && s_br_conn_h != BLE_HS_CONN_HANDLE_NONE);
}

int32_t ar_net_ble_bridge_poll(char* out_buf, size_t max_len) {
    if (!out_buf || max_len < 2) return 0;
    size_t n = 0;
    portENTER_CRITICAL(&s_mux);
    n = s_br_rx_len < (max_len - 1) ? s_br_rx_len : (max_len - 1);
    if (n > 0) {
        std::memcpy(out_buf, s_br_rx_buf, n);
        out_buf[n] = '\0';
        size_t rem = s_br_rx_len - n;
        if (rem > 0) std::memmove(s_br_rx_buf, s_br_rx_buf + n, rem);
        s_br_rx_len = rem;
        s_br_rx_buf[s_br_rx_len] = '\0';
    }
    portEXIT_CRITICAL(&s_mux);
    return static_cast<int32_t>(n);
}

// ============================================================================
// v2.1: Universal BLE GATT / NUS Central Explorer
// ============================================================================

static uint16_t s_ge_conn_h  = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_ge_write_h = 0;
static int      s_ge_svcs    = 0;
static int      s_ge_chrs    = 0;
static char     s_ge_info[192] = "IDLE";
static ble_addr_t s_ge_target{};

static int ge_chr_cb(uint16_t ch, const struct ble_gatt_error* err,
                     const struct ble_gatt_chr* chr, void* arg) {
    (void)ch; (void)arg;
    if (err->status == 0 && chr) {
        s_ge_chrs++;
        if ((chr->properties & (BLE_GATT_CHR_PROP_WRITE | BLE_GATT_CHR_PROP_WRITE_NO_RSP)) && !s_ge_write_h) {
            s_ge_write_h = chr->val_handle;
        }
    } else if (err->status == BLE_HS_EDONE) {
        std::snprintf(s_ge_info, sizeof(s_ge_info), "READY svcs=%d chrs=%d wr=0x%04X",
                      s_ge_svcs, s_ge_chrs, s_ge_write_h);
    }
    return 0;
}

static int ge_svc_cb(uint16_t ch, const struct ble_gatt_error* err,
                     const struct ble_gatt_svc* svc, void* arg) {
    (void)arg;
    if (err->status == 0 && svc) {
        s_ge_svcs++;
    } else if (err->status == BLE_HS_EDONE) {
        std::snprintf(s_ge_info, sizeof(s_ge_info), "DISCOVERED %d svcs...", s_ge_svcs);
        ble_gattc_disc_all_chrs(ch, 1, 0xFFFF, ge_chr_cb, nullptr);
    }
    return 0;
}

static int ge_gap_cb(struct ble_gap_event* ev, void* arg) {
    (void)arg;
    if (ev->type == BLE_GAP_EVENT_CONNECT) {
        if (ev->connect.status == 0) {
            s_ge_conn_h  = ev->connect.conn_handle;
            s_ge_svcs    = 0;
            s_ge_chrs    = 0;
            s_ge_write_h = 0;
            std::snprintf(s_ge_info, sizeof(s_ge_info), "CONNECTED — discovering...");
            ble_gattc_disc_all_svcs(s_ge_conn_h, ge_svc_cb, nullptr);
        } else {
            std::snprintf(s_ge_info, sizeof(s_ge_info), "CONN ERR (%d)", ev->connect.status);
        }
    } else if (ev->type == BLE_GAP_EVENT_DISCONNECT) {
        s_ge_conn_h = BLE_HS_CONN_HANDLE_NONE;
        std::snprintf(s_ge_info, sizeof(s_ge_info), "DISCONNECTED");
    } else if (ev->type == BLE_GAP_EVENT_NOTIFY_RX && ev->notify_rx.om) {
        uint8_t tmp[48]{};
        uint16_t n = OS_MBUF_PKTLEN(ev->notify_rx.om);
        if (n > 47) n = 47;
        ble_hs_mbuf_to_flat(ev->notify_rx.om, tmp, n, nullptr);
        std::snprintf(s_ge_info, sizeof(s_ge_info), "RX(%u): %.36s", n, reinterpret_cast<char*>(tmp));
    }
    return 0;
}

static void ge_on_sync() {
    uint8_t own_addr_type = 0;
    ble_hs_id_infer_auto(0, &own_addr_type);
    std::snprintf(s_ge_info, sizeof(s_ge_info), "CONNECTING...");
    ble_gap_connect(own_addr_type, &s_ge_target, 6000, nullptr, ge_gap_cb, nullptr);
}

bool ar_net_ble_gatt_connect(const char* mac_str) {
    if (!mac_str) return false;
    unsigned b[6]{};
    if (std::sscanf(mac_str, "%x:%x:%x:%x:%x:%x", &b[5], &b[4], &b[3], &b[2], &b[1], &b[0]) != 6) {
        return false;
    }
    for (int i = 0; i < 6; ++i) s_ge_target.val[i] = static_cast<uint8_t>(b[i]);
    s_ge_target.type = BLE_ADDR_PUBLIC;

    ar_net_stop();
    if (ar_chameleon_is_active()) ar_chameleon_stop();
    if (ar_sticklink_is_active()) ar_sticklink_stop();
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    s_ge_conn_h = BLE_HS_CONN_HANDLE_NONE;
    if (nimble_port_init() != ESP_OK) {
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }
    ble_hs_cfg.sync_cb = ge_on_sync;
    nimble_port_freertos_init(nimble_host_task);
    s_nimble_running = true;
    s_mode.store(net_mode_t::BLE_GATT);
    return true;
}

int32_t ar_net_ble_gatt_info(char* out_buf, size_t max_len) {
    if (out_buf && max_len > 0) {
        std::snprintf(out_buf, max_len, "%s", s_ge_info);
    }
    return (s_ge_conn_h != BLE_HS_CONN_HANDLE_NONE) ? 1 : 0;
}

bool ar_net_ble_gatt_write(const uint8_t* data, size_t len) {
    if (s_ge_conn_h == BLE_HS_CONN_HANDLE_NONE || !s_ge_write_h || !data || len == 0) return false;
    return ble_gattc_write_no_rsp_flat(s_ge_conn_h, s_ge_write_h, data, len) == 0;
}

} // namespace stickos
