#include "ar_usb.h"

#include "bsp/stickos_bsp.h"
#include "kernel/ar_logic.h"
#include "kernel/ar_profile.h"
#include "runtime/stickos_abi.h"
#include "runtime/wasm_cartridge.h"
#include "vfs/ar_vfs.h"

#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_rom_sys.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdmmc_cmd.h>
#include <soc/rtc_cntl_reg.h>
#include <tinyusb.h>
#include <tusb.h>
#include <tusb_cdc_acm.h>
#include <tusb_console.h>
#include <tusb_msc_storage.h>

namespace stickos {

static const char* TAG = "ar_usb";

// USB IDs (distinct PIDs per persona so Windows never caches stale descriptors!)
constexpr uint16_t USB_VID        = 0x303A;
constexpr uint16_t USB_PID_STUDIO = 0x4001;
constexpr uint16_t USB_PID_MSC    = 0x4002;
constexpr uint16_t USB_PID_HID    = 0x4003;

// Studio Binary Protocol Constants
constexpr uint8_t PKT_MAGIC_0 = 0x53; // 'S'
constexpr uint8_t PKT_MAGIC_1 = 0x54; // 'T'

enum : uint8_t {
    CMD_PING         = 0x01,
    CMD_INFO         = 0x02,
    CMD_LIST_APPS    = 0x03,
    CMD_UPLOAD_BEGIN = 0x04,
    CMD_UPLOAD_CHUNK = 0x05,
    CMD_UPLOAD_END   = 0x06,
    CMD_DELETE_APP   = 0x07,
    CMD_LAUNCH_APP   = 0x08,
    CMD_SCREENSHOT   = 0x09,
    CMD_SET_ROTATION = 0x0A,
    CMD_REBOOT_BOOT  = 0x0B,
    CMD_WRITE_DATA   = 0x0C,
    CMD_LOGIC_DUMP   = 0x0D,
    CMD_SET_WIFI     = 0x0E,
};

// WebUSB / MS OS 2.0 Vendor Request Codes
constexpr uint8_t VENDOR_REQUEST_WEBUSB    = 1;
constexpr uint8_t VENDOR_REQUEST_MICROSOFT = 2;

static usb_mode_t          s_mode = usb_mode_t::STUDIO;
static bool                s_initialized = false;
static usb_launch_cb_t     s_on_launch = nullptr;
static usb_screenshot_cb_t s_on_screenshot = nullptr;
static TaskHandle_t        s_studio_task = nullptr;

// --- USB Descriptors ---

static const tusb_desc_device_t s_dev_desc_studio = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0210, // USB 2.1 required for BOS / WebUSB / MS OS 2.0
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = USB_VID,
    .idProduct          = USB_PID_STUDIO,
    .bcdDevice          = 0x0100,
    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,
    .bNumConfigurations = 0x01,
};

static const tusb_desc_device_t s_dev_desc_msc = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = 0x00,
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = USB_VID,
    .idProduct          = USB_PID_MSC,
    .bcdDevice          = 0x0100,
    .iManufacturer      = 0x01,
    .iProduct           = 0x05,
    .iSerialNumber      = 0x03,
    .bNumConfigurations = 0x01,
};

static const tusb_desc_device_t s_dev_desc_hid = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = 0x00,
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = USB_VID,
    .idProduct          = USB_PID_HID,
    .bcdDevice          = 0x0100,
    .iManufacturer      = 0x01,
    .iProduct           = 0x07,
    .iSerialNumber      = 0x03,
    .bNumConfigurations = 0x01,
};

// Studio Composite Config: Interface 0+1 = CDC-ACM, Interface 2 = WebUSB Vendor Bulk
// Endpoints: EP1 IN (0x81) CDC Notif, EP2 OUT/IN (0x02/0x82) CDC Data, EP3 OUT/IN (0x03/0x83) Vendor
// Total IN EPs = 3 (+ EP0 = 4, exact fit on ESP32-S3!)
enum {
    ITF_STUDIO_CDC = 0,
    ITF_STUDIO_CDC_DATA,
    ITF_STUDIO_VENDOR,
    ITF_STUDIO_TOTAL
};

#define STUDIO_CFG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_VENDOR_DESC_LEN)

static const uint8_t s_cfg_desc_studio[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_STUDIO_TOTAL, 0, STUDIO_CFG_TOTAL_LEN, 0x00, 250),
    TUD_CDC_DESCRIPTOR(ITF_STUDIO_CDC, 4, 0x81, 8, 0x02, 0x82, 64),
    TUD_VENDOR_DESCRIPTOR(ITF_STUDIO_VENDOR, 6, 0x03, 0x83, 64),
};

// MSC Config: Interface 0 = Mass Storage (SD Card Reader)
#define MSC_CFG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)

static const uint8_t s_cfg_desc_msc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, MSC_CFG_TOTAL_LEN, 0x00, 250),
    TUD_MSC_DESCRIPTOR(0, 5, 0x01, 0x81, 64),
};

// HID Keyboard Config: Interface 0 = Boot Keyboard
static const uint8_t s_hid_report_desc[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(1))
};

#define HID_CFG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN)

static const uint8_t s_cfg_desc_hid[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, HID_CFG_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_HID_DESCRIPTOR(0, 7, HID_ITF_PROTOCOL_KEYBOARD, sizeof(s_hid_report_desc), 0x81, 16, 10),
};

static const char* s_string_desc[] = {
    (const char[]){0x09, 0x04},       // 0: English (US)
    "M5StickS3 StickOS",              // 1: Manufacturer
    "StickOS Studio (CDC+WebUSB)",    // 2: Product (Studio)
    "STICKOS-S3-0001",                // 3: Serial
    "StickOS Serial Console",         // 4: CDC Interface
    "StickOS MicroSD Reader",         // 5: MSC Product / Interface
    "StickOS Studio WebUSB",          // 6: WebUSB Vendor Interface
    "StickOS HID Keyboard",           // 7: HID Product / Interface
};

// --- BOS + MS OS 2.0 WinUSB Descriptors (Zero-Driver Windows WebUSB on Interface 2!) ---

#define MS_OS_20_DESC_LEN 0xB2
#define BOS_TOTAL_LEN     (TUD_BOS_DESC_LEN + TUD_BOS_WEBUSB_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN)

static const uint8_t s_desc_bos[] = {
    TUD_BOS_DESCRIPTOR(BOS_TOTAL_LEN, 2),
    TUD_BOS_WEBUSB_DESCRIPTOR(VENDOR_REQUEST_WEBUSB, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_OS_20_DESC_LEN, VENDOR_REQUEST_MICROSOFT),
};

static const uint8_t s_desc_ms_os_20[] = {
    // Set header: length, type, Windows version (8.1+), total length
    U16_TO_U8S_LE(0x000A), U16_TO_U8S_LE(MS_OS_20_SET_HEADER_DESCRIPTOR),
    U32_TO_U8S_LE(0x06030000), U16_TO_U8S_LE(MS_OS_20_DESC_LEN),

    // Configuration subset header
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_CONFIGURATION),
    0, 0, U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A),

    // Function Subset header -> binds specifically to Interface 2 (ITF_STUDIO_VENDOR)!
    U16_TO_U8S_LE(0x0008), U16_TO_U8S_LE(MS_OS_20_SUBSET_HEADER_FUNCTION),
    ITF_STUDIO_VENDOR, 0, U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x08),

    // MS OS 2.0 Compatible ID descriptor: "WINUSB"
    U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID),
    'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,

    // MS OS 2.0 Registry property descriptor: DeviceInterfaceGUIDs (132 bytes)
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x08 - 0x08 - 0x14),
    U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY),
    U16_TO_U8S_LE(0x0007), // REG_MULTI_SZ
    U16_TO_U8S_LE(0x002A), // PropertyName length (42 bytes UTF-16LE)
    'D', 0, 'e', 0, 'v', 0, 'i', 0, 'c', 0, 'e', 0, 'I', 0, 'n', 0, 't', 0, 'e', 0,
    'r', 0, 'f', 0, 'a', 0, 'c', 0, 'e', 0, 'G', 0, 'U', 0, 'I', 0, 'D', 0, 's', 0, 0, 0,
    U16_TO_U8S_LE(0x0050), // PropertyData length (80 bytes UTF-16LE GUID)
    '{', 0, '9', 0, '7', 0, '5', 0, 'F', 0, '4', 0, '4', 0, 'D', 0, '9', 0, '-', 0,
    '0', 0, 'D', 0, '0', 0, '8', 0, '-', 0, '4', 0, '3', 0, 'F', 0, 'D', 0, '-', 0,
    '8', 0, 'B', 0, '3', 0, 'E', 0, '-', 0, '1', 0, '2', 0, '7', 0, 'C', 0, 'A', 0,
    '8', 0, 'A', 0, 'F', 0, 'F', 0, 'F', 0, '9', 0, 'D', 0, '}', 0, 0, 0, 0, 0,
};

static_assert(sizeof(s_desc_ms_os_20) == MS_OS_20_DESC_LEN, "MS OS 2.0 length mismatch");

static const uint8_t s_desc_webusb_url[] = {
    3 + 15, 3, 0, // http://localhost:8080/
    'l','o','c','a','l','h','o','s','t',':','8','0','8','0','/'
};

} // namespace stickos

// TinyUSB C callbacks for HID report descriptor, BOS & MS OS 2.0 WinUSB
extern "C" uint8_t const* tud_hid_descriptor_report_cb(uint8_t instance) {
    (void)instance;
    return stickos::s_hid_report_desc;
}

extern "C" uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                                          hid_report_type_t report_type,
                                          uint8_t* buffer, uint16_t reqlen) {
    (void)instance; (void)report_id; (void)report_type; (void)buffer; (void)reqlen;
    return 0;
}

extern "C" void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                                      hid_report_type_t report_type,
                                      uint8_t const* buffer, uint16_t bufsize) {
    (void)instance; (void)report_id; (void)report_type; (void)buffer; (void)bufsize;
}

// TinyUSB C callbacks for BOS & MS OS 2.0 WinUSB (linked by TinyUSB stack)
extern "C" uint8_t const* tud_descriptor_bos_cb(void) {
    return stickos::s_desc_bos;
}

extern "C" bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                           tusb_control_request_t const* request) {
    if (stage != CONTROL_STAGE_SETUP) return true;

    switch (request->bmRequestType_bit.type) {
        case TUSB_REQ_TYPE_VENDOR:
            switch (request->bRequest) {
                case stickos::VENDOR_REQUEST_WEBUSB:
                    return tud_control_xfer(rhport, request,
                                            (void*)(uintptr_t)stickos::s_desc_webusb_url,
                                            sizeof(stickos::s_desc_webusb_url));
                case stickos::VENDOR_REQUEST_MICROSOFT:
                    if (request->wIndex == 7) {
                        return tud_control_xfer(rhport, request,
                                                (void*)(uintptr_t)stickos::s_desc_ms_os_20,
                                                sizeof(stickos::s_desc_ms_os_20));
                    }
                    return false;
                default:
                    return false;
            }
        default:
            return false;
    }
}

namespace stickos {

// CDC 1200-baud touch -> drop into ROM download mode cleanly for hands-free flashing!
static void cdc_line_coding_cb(int itf, cdcacm_event_t* event) {
    (void)itf;
    if (event->type == CDC_EVENT_LINE_CODING_CHANGED) {
        auto baud = event->line_coding_changed_data.p_line_coding->bit_rate;
        if (baud == 1200) {
            ESP_LOGW(TAG, "1200-baud bootloader touch -> entering ROM download mode...");
            // Schedule reboot slightly later so USB SET_LINE_CODING ACK completes cleanly
            vTaskDelay(pdMS_TO_TICKS(150));
            tud_disconnect();
            vTaskDelay(pdMS_TO_TICKS(50));
            REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
            esp_rom_software_reset_system();
        }
    }
}

// --- Studio Bulk Binary Protocol Helpers ---

static bool vendor_write_all(const uint8_t* data, size_t len) {
    size_t sent = 0;
    uint32_t retries = 0;
    while (sent < len) {
        if (!tud_mounted() || s_mode != usb_mode_t::STUDIO) return false;
        uint32_t avail = tud_vendor_write_available();
        if (avail > 0) {
            uint32_t chunk = static_cast<uint32_t>((len - sent) < avail ? (len - sent) : avail);
            uint32_t w = tud_vendor_write(data + sent, chunk);
            sent += w;
            tud_vendor_write_flush();
            retries = 0;
        } else {
            tud_vendor_write_flush();
            vTaskDelay(1);
            if (++retries > 3000) return false;
        }
    }
    return true;
}

static void send_response(uint8_t cmd, uint8_t status, const uint8_t* payload, uint32_t len) {
    uint8_t hdr[8];
    hdr[0] = PKT_MAGIC_0;
    hdr[1] = PKT_MAGIC_1;
    hdr[2] = cmd;
    hdr[3] = status;
    hdr[4] = static_cast<uint8_t>(len & 0xFF);
    hdr[5] = static_cast<uint8_t>((len >> 8) & 0xFF);
    hdr[6] = static_cast<uint8_t>((len >> 16) & 0xFF);
    hdr[7] = static_cast<uint8_t>((len >> 24) & 0xFF);
    if (!vendor_write_all(hdr, sizeof(hdr))) return;
    if (len > 0 && payload) {
        vendor_write_all(payload, len);
    }
}

static bool vendor_read_exact(uint8_t* dst, size_t len, uint32_t timeout_ms) {
    size_t got = 0;
    uint32_t waited = 0;
    while (got < len) {
        if (!tud_mounted() || s_mode != usb_mode_t::STUDIO) return false;
        uint32_t avail = tud_vendor_available();
        if (avail > 0) {
            uint32_t want = static_cast<uint32_t>((len - got) < avail ? (len - got) : avail);
            got += tud_vendor_read(dst + got, want);
            waited = 0;
        } else {
            vTaskDelay(1);
            if (++waited > timeout_ms) return false;
        }
    }
    return true;
}

static void handle_studio_cmd(uint8_t cmd, const uint8_t* pl, uint32_t len) {
    switch (cmd) {
        case CMD_PING: {
            const char* pong = "StickOS v0.3 (M5StickS3)";
            send_response(cmd, 0, reinterpret_cast<const uint8_t*>(pong),
                          static_cast<uint32_t>(std::strlen(pong)));
            break;
        }
        case CMD_INFO: {
            auto mem  = ar_profile_get_mem();
            auto vfs  = ar_vfs_get_info();
            auto rt   = wasm_cartridge_get_status();
            auto pwr  = bsp_read_power();
            char wssid[36]{};
            bsp_get_wifi_creds(wssid, sizeof(wssid), nullptr, 0);
            char json[576];
            int n = std::snprintf(
                json, sizeof(json),
                "{\"chip\":\"ESP32-S3-PICO-1\",\"flash_mb\":8,"
                "\"sram_free\":%u,\"sram_total\":%u,"
                "\"psram_free\":%u,\"psram_total\":%u,"
                "\"flash_used\":%u,\"flash_total\":%u,"
                "\"sd_mounted\":%s,\"sd_total_mb\":%llu,"
                "\"slot_a\":\"%s\",\"slot_b\":\"%s\",\"running\":%s,"
                "\"battery_pct\":%ld,\"battery_mv\":%ld,\"charging\":%s,\"rotation\":%u,\"wifi_ssid\":\"%s\"}",
                static_cast<unsigned>(mem.sram_free),
                static_cast<unsigned>(mem.sram_total),
                static_cast<unsigned>(mem.psram_free),
                static_cast<unsigned>(mem.psram_total),
                static_cast<unsigned>(vfs.flash_used_bytes),
                static_cast<unsigned>(vfs.flash_total_bytes),
                vfs.sd_mounted ? "true" : "false",
                static_cast<unsigned long long>(vfs.sd_total_bytes / (1024ULL * 1024ULL)),
                rt.slot_name[0], rt.slot_name[1],
                rt.app_running ? "true" : "false",
                static_cast<long>(pwr.battery_pct),
                static_cast<long>(pwr.battery_mv),
                pwr.is_charging ? "true" : "false",
                static_cast<unsigned>(bsp_get_rotation()),
                wssid
            );
            send_response(cmd, 0, reinterpret_cast<const uint8_t*>(json), static_cast<uint32_t>(n));
            break;
        }
        case CMD_LIST_APPS: {
            ar_vfs_refresh_apps();
            const auto& apps = ar_vfs_get_apps();
            auto* jbuf = static_cast<char*>(heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (!jbuf) { send_response(cmd, 1, nullptr, 0); break; }
            size_t pos = 0;
            jbuf[pos++] = '[';
            for (size_t i = 0; i < apps.size(); ++i) {
                const auto& a = apps[i];
                int w = std::snprintf(
                    jbuf + pos, 4096 - pos - 2,
                    "%s{\"id\":\"%s\",\"name\":\"%s\",\"profile\":\"%s\",\"source\":\"%s\",\"size\":%u}",
                    (i > 0) ? "," : "",
                    a.id, a.name, a.profile,
                    (a.source == app_source_t::SD) ? "SD" : "FLASH",
                    static_cast<unsigned>(a.wasm_size)
                );
                if (w > 0 && pos + static_cast<size_t>(w) < 4094) pos += static_cast<size_t>(w);
            }
            jbuf[pos++] = ']';
            send_response(cmd, 0, reinterpret_cast<const uint8_t*>(jbuf), static_cast<uint32_t>(pos));
            heap_caps_free(jbuf);
            break;
        }
        case CMD_UPLOAD_BEGIN: {
            if (len < 4) { send_response(cmd, 2, nullptr, 0); break; }
            bool target_sd = (pl[0] != 0);
            uint8_t id_len = pl[1];
            if (static_cast<uint32_t>(2 + id_len + 1) > len || id_len == 0 || id_len >= 32) {
                send_response(cmd, 2, nullptr, 0); break;
            }
            char app_id[32]{};
            std::memcpy(app_id, pl + 2, id_len);
            uint8_t fn_len = pl[2 + id_len];
            if (static_cast<uint32_t>(3 + id_len + fn_len) > len || fn_len == 0 || fn_len >= 48) {
                send_response(cmd, 2, nullptr, 0); break;
            }
            char fname[48]{};
            std::memcpy(fname, pl + 3 + id_len, fn_len);

            wasm_cartridge_unload_if_loaded(app_id);
            bool ok = ar_vfs_upload_begin(target_sd, app_id, fname);
            send_response(cmd, ok ? 0 : 3, nullptr, 0);
            break;
        }
        case CMD_UPLOAD_CHUNK: {
            bool ok = ar_vfs_upload_chunk(pl, len);
            send_response(cmd, ok ? 0 : 4, nullptr, 0);
            break;
        }
        case CMD_UPLOAD_END: {
            bool commit = (len >= 1) ? (pl[0] != 0) : true;
            bool ok = ar_vfs_upload_end(commit);
            send_response(cmd, ok ? 0 : 5, nullptr, 0);
            break;
        }
        case CMD_DELETE_APP: {
            if (len < 3) { send_response(cmd, 2, nullptr, 0); break; }
            bool target_sd = (pl[0] != 0);
            uint8_t id_len = pl[1];
            if (static_cast<uint32_t>(2 + id_len) > len || id_len == 0 || id_len >= 32) {
                send_response(cmd, 2, nullptr, 0); break;
            }
            char app_id[32]{};
            std::memcpy(app_id, pl + 2, id_len);
            wasm_cartridge_unload_if_loaded(app_id);
            bool ok = ar_vfs_delete_app(target_sd, app_id);
            send_response(cmd, ok ? 0 : 6, nullptr, 0);
            break;
        }
        case CMD_LAUNCH_APP: {
            if (len < 2) { send_response(cmd, 2, nullptr, 0); break; }
            uint8_t id_len = pl[0];
            if (static_cast<uint32_t>(1 + id_len) > len || id_len == 0 || id_len >= 32) {
                send_response(cmd, 2, nullptr, 0); break;
            }
            char app_id[32]{};
            std::memcpy(app_id, pl + 1, id_len);
            bool ok = s_on_launch ? s_on_launch(app_id) : false;
            send_response(cmd, ok ? 0 : 7, nullptr, 0);
            break;
        }
        case CMD_SCREENSHOT: {
            auto* fb = static_cast<uint16_t*>(
                heap_caps_malloc(STICKOS_FB_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
            );
            if (!fb) { send_response(cmd, 1, nullptr, 0); break; }
            bool ok = s_on_screenshot ? s_on_screenshot(fb) : false;
            if (ok) {
                send_response(cmd, 0, reinterpret_cast<const uint8_t*>(fb), STICKOS_FB_BYTES);
            } else {
                send_response(cmd, 8, nullptr, 0);
            }
            heap_caps_free(fb);
            break;
        }
        case CMD_SET_ROTATION: {
            if (len >= 1) {
                bsp_set_rotation(pl[0]);
                send_response(cmd, 0, nullptr, 0);
            } else {
                send_response(cmd, 2, nullptr, 0);
            }
            break;
        }
        case CMD_REBOOT_BOOT: {
            send_response(cmd, 0, nullptr, 0);
            vTaskDelay(pdMS_TO_TICKS(150));
            tud_disconnect();
            vTaskDelay(pdMS_TO_TICKS(50));
            REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
            esp_rom_software_reset_system();
            break;
        }
        case CMD_WRITE_DATA: {
            // Payload: [id_len][id][fn_len][fn][data...]
            if (len < 3) { send_response(cmd, 2, nullptr, 0); break; }
            uint8_t id_len = pl[0];
            if (id_len == 0 || id_len >= 32 || static_cast<uint32_t>(2 + id_len) > len) {
                send_response(cmd, 2, nullptr, 0); break;
            }
            uint8_t fn_len = pl[1 + id_len];
            if (fn_len == 0 || fn_len >= 48 || static_cast<uint32_t>(2 + id_len + fn_len) > len) {
                send_response(cmd, 2, nullptr, 0); break;
            }
            char app_id[32]{}, fname[48]{};
            std::memcpy(app_id, pl + 1, id_len);
            std::memcpy(fname, pl + 2 + id_len, fn_len);
            const uint8_t* fdata = pl + 2 + id_len + fn_len;
            size_t flen = len - (2 + id_len + fn_len);
            bool ok = ar_vfs_write_data_file(app_id, fname, fdata, flen);
            send_response(cmd, ok ? 0 : 9, nullptr, 0);
            break;
        }
        case CMD_LOGIC_DUMP: {
            // Fresh 512-sample live capture on Hat2 G1-G8 (50 kHz) and return [rate_u32][cnt_u32][samples...]
            logic_capture_info_t info{};
            ar_logic_capture(50000, 512, false, 60, &info);
            uint8_t buf[8 + 512]{};
            uint32_t rate = info.sample_rate_hz ? info.sample_rate_hz : 50000u;
            size_t got = ar_logic_get_trace(buf + 8, 512, 0);
            uint32_t cnt = static_cast<uint32_t>(got);
            std::memcpy(buf + 0, &rate, 4);
            std::memcpy(buf + 4, &cnt, 4);
            send_response(cmd, 0, buf, static_cast<uint32_t>(8 + got));
            break;
        }
        case CMD_SET_WIFI: {
            // Payload: [ssid_len][ssid][pass_len][pass]
            if (len < 2) { send_response(cmd, 2, nullptr, 0); break; }
            uint8_t slen = pl[0];
            if (slen >= 35 || static_cast<uint32_t>(2 + slen) > len) {
                send_response(cmd, 2, nullptr, 0); break;
            }
            uint8_t plen = pl[1 + slen];
            if (plen >= 67 || static_cast<uint32_t>(2 + slen + plen) > len) {
                send_response(cmd, 2, nullptr, 0); break;
            }
            char sbuf[36]{}, pbuf[68]{};
            if (slen > 0) std::memcpy(sbuf, pl + 1, slen);
            if (plen > 0) std::memcpy(pbuf, pl + 2 + slen, plen);
            bsp_set_wifi_creds(sbuf, pbuf);
            send_response(cmd, 0, nullptr, 0);
            break;
        }
        default:
            send_response(cmd, 0xFF, nullptr, 0);
            break;
    }
}

static void studio_protocol_task(void* arg) {
    (void)arg;
    // 4 KB receive buffer in PSRAM (zero internal DRAM footprint!)
    constexpr size_t MAX_RX_PAYLOAD = 4096;
    auto* rx_buf = static_cast<uint8_t*>(
        heap_caps_malloc(MAX_RX_PAYLOAD, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );

    ESP_LOGI(TAG, "Core %d Studio WebUSB protocol task started", xPortGetCoreID());

    while (true) {
        if (s_mode != usb_mode_t::STUDIO || !tud_mounted()) {
            vTaskDelay(pdMS_TO_TICKS(25));
            continue;
        }

        if (tud_vendor_available() < 1) {
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }

        uint8_t b0 = 0;
        if (tud_vendor_read(&b0, 1) != 1 || b0 != PKT_MAGIC_0) continue;

        uint8_t rest[7]{};
        if (!vendor_read_exact(rest, sizeof(rest), 200)) continue;
        if (rest[0] != PKT_MAGIC_1) continue;

        uint8_t  cmd = rest[1];
        uint32_t len = static_cast<uint32_t>(rest[3]) |
                       (static_cast<uint32_t>(rest[4]) << 8) |
                       (static_cast<uint32_t>(rest[5]) << 16) |
                       (static_cast<uint32_t>(rest[6]) << 24);

        if (len > MAX_RX_PAYLOAD) {
            send_response(cmd, 0xFE, nullptr, 0);
            continue;
        }
        if (len > 0 && !vendor_read_exact(rx_buf, len, 1000)) {
            continue;
        }

        handle_studio_cmd(cmd, rx_buf, len);
    }
}

static bool install_tinyusb_for_mode(usb_mode_t mode) {
    tinyusb_config_t cfg{};
    cfg.string_descriptor       = s_string_desc;
    cfg.string_descriptor_count = sizeof(s_string_desc) / sizeof(s_string_desc[0]);
    cfg.external_phy            = false;
    cfg.self_powered            = false;
    cfg.vbus_monitor_io         = -1;

    if (mode == usb_mode_t::STUDIO) {
        cfg.device_descriptor        = &s_dev_desc_studio;
        cfg.configuration_descriptor = s_cfg_desc_studio;
    } else if (mode == usb_mode_t::MSC) {
        cfg.device_descriptor        = &s_dev_desc_msc;
        cfg.configuration_descriptor = s_cfg_desc_msc;
    } else {
        cfg.device_descriptor        = &s_dev_desc_hid;
        cfg.configuration_descriptor = s_cfg_desc_hid;
    }

    esp_err_t err = tinyusb_driver_install(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_install failed: %s", esp_err_to_name(err));
        return false;
    }

    if (mode == usb_mode_t::STUDIO) {
        tinyusb_config_cdcacm_t acm_cfg{};
        acm_cfg.usb_dev                      = TINYUSB_USBDEV_0;
        acm_cfg.cdc_port                     = TINYUSB_CDC_ACM_0;
        acm_cfg.callback_line_coding_changed = cdc_line_coding_cb;
        tusb_cdc_acm_init(&acm_cfg);
        esp_tusb_init_console(TINYUSB_CDC_ACM_0);
    }
    return true;
}

bool ar_usb_init(usb_launch_cb_t on_launch, usb_screenshot_cb_t on_screenshot) {
    if (s_initialized) return true;
    s_on_launch     = on_launch;
    s_on_screenshot = on_screenshot;
    s_mode          = usb_mode_t::STUDIO;

    if (!install_tinyusb_for_mode(usb_mode_t::STUDIO)) {
        return false;
    }

    // Pin Studio protocol task to Core 0 (PRO_CPU) per AGENTS.md
    xTaskCreatePinnedToCore(
        studio_protocol_task,
        "usb_studio",
        6144,
        nullptr,
        4,
        &s_studio_task,
        0
    );

    s_initialized = true;
    ESP_LOGI(TAG, "ar_usb ready in USB_MODE_STUDIO (Composite CDC + WebUSB WinUSB PID 0x4001)");
    return true;
}

bool ar_usb_set_mode(usb_mode_t target) {
    if (!s_initialized) return false;
    if (target == s_mode) return true;

    if (target == usb_mode_t::MSC && !ar_vfs_has_sd()) {
        ESP_LOGW(TAG, "Cannot enter USB_MODE_MSC: no MicroSD detected");
        return false;
    }

    ESP_LOGI(TAG, "ar_usb soft-switching: %s -> %s",
             ar_usb_mode_name(s_mode), ar_usb_mode_name(target));

    // 1. Clean soft-disconnect
    if (s_mode == usb_mode_t::STUDIO) {
        esp_tusb_deinit_console(TINYUSB_CDC_ACM_0);
    }
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(150));

    tinyusb_driver_uninstall();

    // 2. Release old storage / acquire new storage
    if (s_mode == usb_mode_t::MSC) {
        tinyusb_msc_storage_deinit();
        ar_vfs_sd_release_from_msc();
    }

    if (target == usb_mode_t::MSC) {
        auto* card = static_cast<sdmmc_card_t*>(ar_vfs_sd_acquire_raw_for_msc());
        if (!card) {
            ESP_LOGE(TAG, "Failed to acquire raw SD card for MSC; reverting to STUDIO");
            s_mode = usb_mode_t::STUDIO;
            install_tinyusb_for_mode(usb_mode_t::STUDIO);
            tud_connect();
            return false;
        }
        const tinyusb_msc_sdmmc_config_t msc_cfg = {
            .card = card,
            .callback_mount_changed = nullptr,
            .callback_premount_changed = nullptr,
            .mount_config = {}
        };
        if (tinyusb_msc_storage_init_sdmmc(&msc_cfg) != ESP_OK) {
            ESP_LOGE(TAG, "tinyusb_msc_storage_init_sdmmc failed; reverting to STUDIO");
            ar_vfs_sd_release_from_msc();
            s_mode = usb_mode_t::STUDIO;
            install_tinyusb_for_mode(usb_mode_t::STUDIO);
            tud_connect();
            return false;
        }
    }

    // 3. Re-install TinyUSB with new persona descriptors & soft-connect
    s_mode = target;
    bool ok = install_tinyusb_for_mode(target);
    vTaskDelay(pdMS_TO_TICKS(60));
    tud_connect();

    ESP_LOGI(TAG, "ar_usb switched cleanly to %s (no reboot)", ar_usb_mode_name(s_mode));
    return ok;
}

usb_mode_t ar_usb_get_mode() {
    return s_mode;
}

const char* ar_usb_mode_name(usb_mode_t m) {
    if (m == usb_mode_t::MSC) return "MSC (SD)";
    if (m == usb_mode_t::HID) return "HID (KBD)";
    return "STUDIO";
}

bool ar_usb_is_mounted() {
    return s_initialized && tud_mounted();
}

static uint8_t ascii_to_hid(char c, uint8_t* mod) {
    *mod = 0;
    if (c >= 'a' && c <= 'z') return static_cast<uint8_t>(HID_KEY_A + (c - 'a'));
    if (c >= 'A' && c <= 'Z') { *mod = KEYBOARD_MODIFIER_LEFTSHIFT; return static_cast<uint8_t>(HID_KEY_A + (c - 'A')); }
    if (c >= '1' && c <= '9') return static_cast<uint8_t>(HID_KEY_1 + (c - '1'));
    if (c == '0')  return HID_KEY_0;
    if (c == '\n') return HID_KEY_ENTER;
    if (c == '\t') return HID_KEY_TAB;
    if (c == ' ')  return HID_KEY_SPACE;
    if (c == '-')  return HID_KEY_MINUS;
    if (c == '_')  { *mod = KEYBOARD_MODIFIER_LEFTSHIFT; return HID_KEY_MINUS; }
    if (c == '=')  return HID_KEY_EQUAL;
    if (c == '+')  { *mod = KEYBOARD_MODIFIER_LEFTSHIFT; return HID_KEY_EQUAL; }
    if (c == '.')  return HID_KEY_PERIOD;
    if (c == ',')  return HID_KEY_COMMA;
    if (c == '/')  return HID_KEY_SLASH;
    if (c == ':')  { *mod = KEYBOARD_MODIFIER_LEFTSHIFT; return HID_KEY_SEMICOLON; }
    if (c == ';')  return HID_KEY_SEMICOLON;
    if (c == '!')  { *mod = KEYBOARD_MODIFIER_LEFTSHIFT; return HID_KEY_1; }
    if (c == '?')  { *mod = KEYBOARD_MODIFIER_LEFTSHIFT; return HID_KEY_SLASH; }
    if (c == '(')  { *mod = KEYBOARD_MODIFIER_LEFTSHIFT; return HID_KEY_9; }
    if (c == ')')  { *mod = KEYBOARD_MODIFIER_LEFTSHIFT; return HID_KEY_0; }
    if (c == '[')  return HID_KEY_BRACKET_LEFT;
    if (c == ']')  return HID_KEY_BRACKET_RIGHT;
    if (c == '"')  { *mod = KEYBOARD_MODIFIER_LEFTSHIFT; return HID_KEY_APOSTROPHE; }
    if (c == '\'') return HID_KEY_APOSTROPHE;
    return 0;
}

bool ar_usb_hid_key(uint8_t keycode, uint8_t modifier) {
    if (s_mode != usb_mode_t::HID || !tud_mounted()) return false;
    uint32_t wait = 0;
    while (!tud_hid_ready() && wait++ < 100) vTaskDelay(1);
    if (!tud_hid_ready()) return false;

    uint8_t keys[6] = {keycode, 0, 0, 0, 0, 0};
    tud_hid_keyboard_report(1, modifier, keys);
    vTaskDelay(pdMS_TO_TICKS(18));

    wait = 0;
    while (!tud_hid_ready() && wait++ < 100) vTaskDelay(1);
    tud_hid_keyboard_report(1, 0, nullptr);
    vTaskDelay(pdMS_TO_TICKS(14));
    return true;
}

bool ar_usb_hid_type(const char* ascii_str) {
    if (!ascii_str || s_mode != usb_mode_t::HID || !tud_mounted()) return false;
    for (const char* p = ascii_str; *p; ++p) {
        uint8_t mod = 0;
        uint8_t kc  = ascii_to_hid(*p, &mod);
        if (kc != 0) {
            if (!ar_usb_hid_key(kc, mod)) return false;
        }
    }
    return true;
}

} // namespace stickos
