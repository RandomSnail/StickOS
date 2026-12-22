#include "ar_chameleon.h"

#include "kernel/ar_profile.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <host/ble_hs.h>
#include <host/util/util.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <services/gap/ble_svc_gap.h>

namespace stickos {

static const char* TAG = "ar_chameleon";

// Nordic UART Service (NUS) 128-bit UUIDs (little-endian byte order for NimBLE)
static const ble_uuid128_t NUS_SVC_UUID = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e
);
static const ble_uuid128_t NUS_RX_UUID = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e
);
static const ble_uuid128_t NUS_TX_UUID = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e
);

// Verified RfidResearchGroup ChameleonUltra opcodes
constexpr uint16_t CU_CMD_GET_APP_VERSION    = 1000;
constexpr uint16_t CU_CMD_CHANGE_DEVICE_MODE = 1001;
constexpr uint16_t CU_CMD_GET_DEVICE_MODE    = 1002;
constexpr uint16_t CU_CMD_SET_ACTIVE_SLOT    = 1003;
constexpr uint16_t CU_CMD_GET_SLOT_TAG_NICK  = 1008;
constexpr uint16_t CU_CMD_GET_ACTIVE_SLOT    = 1018;
constexpr uint16_t CU_CMD_GET_BATTERY_INFO   = 1025;
constexpr uint16_t CU_CMD_HF14A_SCAN         = 2000;
constexpr uint16_t CU_CMD_EM410X_SCAN        = 3000;

constexpr uint8_t  CU_SOF  = 0x11;
constexpr uint8_t  CU_LRC1 = 0xEF;

static std::atomic<bool> s_active{false};
static cu_status_t       s_status{};
static uint16_t          s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t          s_nus_svc_end = 0;
static uint16_t          s_rx_val_handle = 0;
static uint16_t          s_tx_val_handle = 0;

// Frame RX reassembly buffer (Chameleon frames max 522 bytes)
static SemaphoreHandle_t s_cmd_mutex  = nullptr;
static SemaphoreHandle_t s_resp_sem   = nullptr;
static uint8_t           s_rx_buf[560]{};
static size_t            s_rx_len = 0;
static uint16_t          s_resp_cmd    = 0;
static uint16_t          s_resp_status = 0xFFFF;
static uint8_t           s_resp_data[520]{};
static uint16_t          s_resp_len = 0;

static uint8_t calc_lrc(const uint8_t* data, size_t len) {
    uint32_t sum = 0;
    for (size_t i = 0; i < len; ++i) sum += data[i];
    return static_cast<uint8_t>((~sum + 1u) & 0xFFu);
}

static void start_ble_scan();

static int on_cccd_write_cb(uint16_t conn_handle, const struct ble_gatt_error* error,
                            struct ble_gatt_attr* attr, void* arg) {
    (void)conn_handle; (void)attr; (void)arg;
    if (error->status == 0) {
        s_status.state = cu_state_t::READY;
        ESP_LOGI(TAG, "ChameleonUltra NUS notifications enabled — READY!");
    } else {
        ESP_LOGE(TAG, "CCCD subscribe failed (status=%d)", error->status);
        s_status.state = cu_state_t::ERROR;
    }
    return 0;
}

static int on_dsc_disc_cb(uint16_t conn_handle, const struct ble_gatt_error* error,
                          uint16_t chr_val_handle, const struct ble_gatt_dsc* dsc, void* arg) {
    (void)chr_val_handle; (void)arg;
    if (error->status == 0 && dsc) {
        if (ble_uuid_u16(&dsc->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) {
            uint8_t val[2] = {0x01, 0x00}; // Enable Notify
            ble_gattc_write_flat(conn_handle, dsc->handle, val, sizeof(val), on_cccd_write_cb, nullptr);
        }
    }
    return 0;
}

static int on_chr_disc_cb(uint16_t conn_handle, const struct ble_gatt_error* error,
                          const struct ble_gatt_chr* chr, void* arg) {
    (void)arg;
    if (error->status == 0 && chr) {
        if (ble_uuid_cmp(&chr->uuid.u, &NUS_RX_UUID.u) == 0) {
            s_rx_val_handle = chr->val_handle;
        } else if (ble_uuid_cmp(&chr->uuid.u, &NUS_TX_UUID.u) == 0) {
            s_tx_val_handle = chr->val_handle;
        }
    } else if (error->status == BLE_HS_EDONE) {
        if (s_rx_val_handle && s_tx_val_handle) {
            ESP_LOGI(TAG, "Found NUS handles RX=0x%04X TX=0x%04X — subscribing...",
                     s_rx_val_handle, s_tx_val_handle);
            ble_gattc_disc_all_dscs(conn_handle, s_tx_val_handle, s_nus_svc_end, on_dsc_disc_cb, nullptr);
        } else {
            ESP_LOGE(TAG, "NUS characteristics not found on device");
            s_status.state = cu_state_t::ERROR;
        }
    }
    return 0;
}

static int on_svc_disc_cb(uint16_t conn_handle, const struct ble_gatt_error* error,
                          const struct ble_gatt_svc* svc, void* arg) {
    (void)arg;
    if (error->status == 0 && svc) {
        s_nus_svc_end = svc->end_handle;
        ble_gattc_disc_all_chrs(conn_handle, svc->start_handle, svc->end_handle, on_chr_disc_cb, nullptr);
    } else if (error->status != BLE_HS_EDONE) {
        ESP_LOGE(TAG, "NUS service discovery failed (%d)", error->status);
        s_status.state = cu_state_t::ERROR;
    }
    return 0;
}

static void on_nus_rx_bytes(const uint8_t* data, size_t len) {
    if (!data || len == 0) return;
    if (s_rx_len + len > sizeof(s_rx_buf)) {
        s_rx_len = 0;
    }
    std::memcpy(s_rx_buf + s_rx_len, data, len);
    s_rx_len += len;

    // Resync to SOF=0x11, LRC1=0xEF
    while (s_rx_len >= 2 && !(s_rx_buf[0] == CU_SOF && s_rx_buf[1] == CU_LRC1)) {
        std::memmove(s_rx_buf, s_rx_buf + 1, --s_rx_len);
    }
    if (s_rx_len < 10) return;

    uint16_t cmd    = static_cast<uint16_t>((s_rx_buf[2] << 8) | s_rx_buf[3]);
    uint16_t status = static_cast<uint16_t>((s_rx_buf[4] << 8) | s_rx_buf[5]);
    uint16_t dlen   = static_cast<uint16_t>((s_rx_buf[6] << 8) | s_rx_buf[7]);
    uint8_t  lrc2   = s_rx_buf[8];

    if (dlen > 512 || calc_lrc(s_rx_buf + 2, 6) != lrc2) {
        s_rx_len = 0;
        return;
    }

    size_t total = static_cast<size_t>(dlen) + 10u;
    if (s_rx_len < total) return; // Wait for remaining BLE notification chunks

    uint8_t lrc3 = s_rx_buf[9 + dlen];
    if (dlen == 0 || calc_lrc(s_rx_buf + 9, dlen) == lrc3) {
        s_resp_cmd    = cmd;
        s_resp_status = status;
        s_resp_len    = dlen;
        if (dlen > 0) std::memcpy(s_resp_data, s_rx_buf + 9, dlen);
        if (s_resp_sem) xSemaphoreGive(s_resp_sem);
    }

    // Consume frame
    size_t rem = s_rx_len - total;
    if (rem > 0) std::memmove(s_rx_buf, s_rx_buf + total, rem);
    s_rx_len = rem;
}

static bool adv_is_chameleon(const struct ble_gap_disc_desc* desc, char* out_name, size_t nlen) {
    struct ble_hs_adv_fields f{};
    if (ble_hs_adv_parse_fields(&f, desc->data, desc->length_data) != 0) return false;

    out_name[0] = '\0';
    if (f.name && f.name_len > 0) {
        size_t c = f.name_len < (nlen - 1) ? f.name_len : (nlen - 1);
        std::memcpy(out_name, f.name, c);
        out_name[c] = '\0';
        if (std::strstr(out_name, "Chameleon") || std::strstr(out_name, "chameleon")) {
            return true;
        }
    }
    for (int i = 0; i < f.num_uuids128; ++i) {
        if (ble_uuid_cmp(&f.uuids128[i].u, &NUS_SVC_UUID.u) == 0) {
            if (!out_name[0]) std::snprintf(out_name, nlen, "Chameleon-NUS");
            return true;
        }
    }
    return false;
}

static int gap_event_cb(struct ble_gap_event* ev, void* arg) {
    (void)arg;
    switch (ev->type) {
        case BLE_GAP_EVENT_DISC: {
            char name[24]{};
            if (adv_is_chameleon(&ev->disc, name, sizeof(name))) {
                ESP_LOGI(TAG, "Found ChameleonUltra: '%s' (RSSI=%d) — connecting...",
                         name, ev->disc.rssi);
                ble_gap_disc_cancel();
                std::snprintf(s_status.device_name, sizeof(s_status.device_name), "%s", name);
                s_status.state = cu_state_t::CONNECTING;
                ble_gap_connect(BLE_OWN_ADDR_PUBLIC, &ev->disc.addr, 8000, nullptr, gap_event_cb, nullptr);
            }
            return 0;
        }
        case BLE_GAP_EVENT_DISC_COMPLETE:
            if (s_active.load() && s_status.state == cu_state_t::SCANNING) {
                start_ble_scan(); // Keep scanning cleanly until found
            }
            return 0;
        case BLE_GAP_EVENT_CONNECT:
            if (ev->connect.status == 0) {
                s_conn_handle   = ev->connect.conn_handle;
                s_rx_val_handle = 0;
                s_tx_val_handle = 0;
                s_rx_len        = 0;
                s_status.state  = cu_state_t::DISCOVERING;
                ESP_LOGI(TAG, "Connected (handle=%u), discovering NUS...", s_conn_handle);
                ble_gattc_disc_svc_by_uuid(s_conn_handle, &NUS_SVC_UUID.u, on_svc_disc_cb, nullptr);
            } else {
                ESP_LOGW(TAG, "BLE connect failed (%d), rescanning", ev->connect.status);
                s_status.state = cu_state_t::SCANNING;
                start_ble_scan();
            }
            return 0;
        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGW(TAG, "ChameleonUltra disconnected (reason=%d)", ev->disconnect.reason);
            s_conn_handle   = BLE_HS_CONN_HANDLE_NONE;
            s_rx_val_handle = 0;
            s_tx_val_handle = 0;
            if (s_active.load()) {
                s_status.state = cu_state_t::SCANNING;
                start_ble_scan();
            }
            return 0;
        case BLE_GAP_EVENT_NOTIFY_RX: {
            if (ev->notify_rx.attr_handle == s_tx_val_handle) {
                uint8_t tmp[256];
                uint16_t om_len = OS_MBUF_PKTLEN(ev->notify_rx.om);
                if (om_len > sizeof(tmp)) om_len = sizeof(tmp);
                ble_hs_mbuf_to_flat(ev->notify_rx.om, tmp, om_len, nullptr);
                on_nus_rx_bytes(tmp, om_len);
            }
            return 0;
        }
        default:
            return 0;
    }
}

static void start_ble_scan() {
    if (!s_active.load()) return;
    struct ble_gap_disc_params params{};
    params.passive           = 0; // Active scan to receive Scan Response device names
    params.filter_duplicates = 1;
    params.itvl              = 0x0050;
    params.window            = 0x0030;
    s_status.state = cu_state_t::SCANNING;
    ble_gap_disc(BLE_OWN_ADDR_PUBLIC, 10000, &params, gap_event_cb, nullptr);
}

static void nimble_on_sync() {
    uint8_t addr_type = 0;
    ble_hs_id_infer_auto(0, &addr_type);
    ESP_LOGI(TAG, "NimBLE synced — scanning for ChameleonUltra...");
    start_ble_scan();
}

static void nimble_host_task(void* arg) {
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static bool send_cu_cmd(uint16_t cmd, const uint8_t* payload, uint16_t plen,
                        uint16_t* out_status, uint8_t* out_data, uint16_t* out_len,
                        uint32_t timeout_ms = 1200) {
    if (s_status.state != cu_state_t::READY || s_conn_handle == BLE_HS_CONN_HANDLE_NONE || !s_rx_val_handle) {
        return false;
    }
    if (!s_cmd_mutex || xSemaphoreTake(s_cmd_mutex, pdMS_TO_TICKS(1500)) != pdTRUE) return false;

    uint8_t frame[532];
    if (plen > 512) { xSemaphoreGive(s_cmd_mutex); return false; }
    frame[0] = CU_SOF;
    frame[1] = CU_LRC1;
    frame[2] = static_cast<uint8_t>((cmd >> 8) & 0xFF);
    frame[3] = static_cast<uint8_t>(cmd & 0xFF);
    frame[4] = 0x00;
    frame[5] = 0x00;
    frame[6] = static_cast<uint8_t>((plen >> 8) & 0xFF);
    frame[7] = static_cast<uint8_t>(plen & 0xFF);
    frame[8] = calc_lrc(frame + 2, 6);
    if (plen > 0 && payload) std::memcpy(frame + 9, payload, plen);
    frame[9 + plen] = (plen > 0) ? calc_lrc(payload, plen) : 0x00;

    xSemaphoreTake(s_resp_sem, 0); // Clear stale signal
    s_rx_len = 0;

    // Write in safe 20-byte BLE ATT chunks
    size_t total = static_cast<size_t>(plen) + 10u;
    int rc = 0;
    for (size_t off = 0; off < total; off += 20) {
        size_t chunk = (total - off) < 20 ? (total - off) : 20;
        rc = ble_gattc_write_no_rsp_flat(s_conn_handle, s_rx_val_handle, frame + off, chunk);
        if (rc != 0) break;
    }

    bool ok = false;
    if (rc == 0 && xSemaphoreTake(s_resp_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        if (s_resp_cmd == cmd) {
            if (out_status) *out_status = s_resp_status;
            if (out_len) {
                uint16_t copy = (*out_len < s_resp_len) ? *out_len : s_resp_len;
                if (out_data && copy > 0) std::memcpy(out_data, s_resp_data, copy);
                *out_len = s_resp_len;
            }
            ok = true;
        }
    }

    xSemaphoreGive(s_cmd_mutex);
    return ok;
}

bool ar_chameleon_start() {
    if (s_active.load()) return true;
    if (!ar_profile_acquire(profile_t::WIRELESS)) return false;

    if (!s_cmd_mutex) s_cmd_mutex = xSemaphoreCreateMutex();
    if (!s_resp_sem)  s_resp_sem  = xSemaphoreCreateBinary();

    s_status = {};
    s_status.state = cu_state_t::SCANNING;
    std::snprintf(s_status.device_name, sizeof(s_status.device_name), "Scanning...");
    std::snprintf(s_status.slot_nick,   sizeof(s_status.slot_nick),   "--");

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        ar_profile_release(profile_t::WIRELESS);
        return false;
    }

    ble_hs_cfg.sync_cb = nimble_on_sync;
    s_active.store(true, std::memory_order_release);
    nimble_port_freertos_init(nimble_host_task);
    ESP_LOGI(TAG, "ar_chameleon BLE Central started");
    return true;
}

void ar_chameleon_stop() {
    if (!s_active.exchange(false)) return;
    if (s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(s_conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        vTaskDelay(pdMS_TO_TICKS(80));
    }
    ble_gap_disc_cancel();
    nimble_port_stop();
    vTaskDelay(pdMS_TO_TICKS(60));
    nimble_port_deinit();
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    s_status.state = cu_state_t::OFF;
    ar_profile_release(profile_t::WIRELESS);
    ESP_LOGI(TAG, "ar_chameleon stopped & BLE DRAM released");
}

bool ar_chameleon_is_active() {
    return s_active.load();
}

cu_status_t ar_chameleon_get_status() {
    return s_status;
}

bool ar_chameleon_refresh_info() {
    if (s_status.state != cu_state_t::READY) return false;
    uint16_t st = 0, len = 0;
    uint8_t buf[64]{};

    len = sizeof(buf);
    if (send_cu_cmd(CU_CMD_GET_APP_VERSION, nullptr, 0, &st, buf, &len) && len >= 2) {
        s_status.fw_major = buf[0];
        s_status.fw_minor = buf[1];
    }

    len = sizeof(buf);
    if (send_cu_cmd(CU_CMD_GET_BATTERY_INFO, nullptr, 0, &st, buf, &len) && len >= 3) {
        s_status.battery_mv  = static_cast<uint16_t>((buf[0] << 8) | buf[1]);
        s_status.battery_pct = buf[2];
    }

    len = sizeof(buf);
    if (send_cu_cmd(CU_CMD_GET_DEVICE_MODE, nullptr, 0, &st, buf, &len) && len >= 1) {
        s_status.is_reader_mode = (buf[0] == 1);
    }

    len = sizeof(buf);
    if (send_cu_cmd(CU_CMD_GET_ACTIVE_SLOT, nullptr, 0, &st, buf, &len) && len >= 1) {
        s_status.active_slot = buf[0] & 0x07;
    }

    // Fetch UTF-8 slot nickname (sense_type 2 = HF, fallback 1 = LF)
    uint8_t nick_req[2] = {s_status.active_slot, 2};
    len = sizeof(buf);
    std::memset(buf, 0, sizeof(buf));
    if (send_cu_cmd(CU_CMD_GET_SLOT_TAG_NICK, nick_req, 2, &st, buf, &len) && st == 0 && len > 0) {
        size_t c = len < 23 ? len : 23;
        std::memcpy(s_status.slot_nick, buf, c);
        s_status.slot_nick[c] = '\0';
    } else {
        std::snprintf(s_status.slot_nick, sizeof(s_status.slot_nick), "Slot %u",
                      static_cast<unsigned>(s_status.active_slot + 1));
    }
    return true;
}

bool ar_chameleon_set_slot(uint8_t slot_0_to_7) {
    uint8_t s = slot_0_to_7 & 0x07;
    uint16_t st = 0xFFFF, len = 0;
    if (!send_cu_cmd(CU_CMD_SET_ACTIVE_SLOT, &s, 1, &st, nullptr, &len) || st != 0) {
        return false;
    }
    s_status.active_slot = s;
    ar_chameleon_refresh_info();
    return true;
}

bool ar_chameleon_set_mode(bool reader_mode) {
    uint8_t m = reader_mode ? 1 : 0;
    uint16_t st = 0xFFFF, len = 0;
    if (!send_cu_cmd(CU_CMD_CHANGE_DEVICE_MODE, &m, 1, &st, nullptr, &len) || st != 0) {
        return false;
    }
    s_status.is_reader_mode = reader_mode;
    return true;
}

bool ar_chameleon_scan_hf(cu_tag_scan_t* out) {
    if (!out) return false;
    *out = {};
    if (!s_status.is_reader_mode) {
        ar_chameleon_set_mode(true);
    }
    uint16_t st = 0xFFFF, len = 64;
    uint8_t buf[64]{};
    if (!send_cu_cmd(CU_CMD_HF14A_SCAN, nullptr, 0, &st, buf, &len, 2000)) return false;
    if (st == 0 && len >= 5) {
        uint8_t ulen = buf[0];
        if (ulen > 10) ulen = 10;
        if (static_cast<uint16_t>(1 + ulen + 3) <= len) {
            out->found   = true;
            out->is_lf   = false;
            out->uid_len = ulen;
            std::memcpy(out->uid, buf + 1, ulen);
            out->atqa = static_cast<uint16_t>((buf[1 + ulen] << 8) | buf[2 + ulen]);
            out->sak  = buf[3 + ulen];
            return true;
        }
    }
    return false;
}

bool ar_chameleon_scan_lf(cu_tag_scan_t* out) {
    if (!out) return false;
    *out = {};
    if (!s_status.is_reader_mode) {
        ar_chameleon_set_mode(true);
    }
    uint16_t st = 0xFFFF, len = 32;
    uint8_t buf[32]{};
    if (!send_cu_cmd(CU_CMD_EM410X_SCAN, nullptr, 0, &st, buf, &len, 2000)) return false;
    if (st == 0 && len >= 5) {
        out->found   = true;
        out->is_lf   = true;
        out->uid_len = 5;
        std::memcpy(out->uid, buf, 5);
        return true;
    }
    return false;
}

int32_t ar_chameleon_raw_cmd(uint16_t cmd_id, const uint8_t* tx, uint16_t tx_len,
                             uint8_t* rx_out, uint16_t rx_max, uint16_t* out_status) {
    uint16_t st = 0xFFFF;
    uint16_t len = rx_max;
    if (!send_cu_cmd(cmd_id, tx, tx_len, &st, rx_out, &len, 2000)) {
        if (out_status) *out_status = 0xFFFF;
        return -1;
    }
    if (out_status) *out_status = st;
    return static_cast<int32_t>(len);
}

} // namespace stickos
