/**
 * StickLink Plus2 Companion OS v2.1 (M5StickC Plus2 / ESP32-PICO-V3-02, 8 MB Flash + LittleFS)
 * Features:
 *   - Dynamic Web App Manager (`Plus2-Setup` @ http://192.168.4.1):
 *       * Enable/Disable (Add/Remove) any of the 12 built-in apps on the Launcher (persisted in NVS)
 *       * Upload / Delete custom `.txt` / `.ir` data packs on 1.4 MB LittleFS (`/packs/`)
 *       * Live `/stats` JSON telemetry (Battery, mV, Heap, LittleFS, Uptime, Active Apps)
 *       * 1-Click BM8563 RTC Browser Sync + Cable-Free Wi-Fi `.bin` OTA
 *   - Always-on background StickLink v2 daemon (ESP-NOW Ch1 + Grove UART G33/G32, EXT_5V=OFF)
 *   - 12 Modular Built-In Apps + Custom Pack Viewer
 */

#include "link_proto.h"

#include <LittleFS.h>
#include <Update.h>
#include <WebServer.h>
#include <Wire.h>
#include <cmath>

namespace {

constexpr int APP_COUNT = 12;
const char* APP_TITLES[APP_COUNT] = {
    "StickLink Dashboard",
    "BM8563 Clock & Beacon",
    "Tripwire Sentry",
    "IR Universal (12+)",
    "Pager & RF Range Test",
    "True Analog DAC Gen",
    "Telemetry & Bus Probe",
    "Spirit Level & dB",
    "Motion & Gyro Scope",
    "Shake Coin Toss",
    "StickCast HUD & Fob",
    "Settings & App Mgr"
};

enum AppId : int {
    APP_LAUNCHER  = -1,
    APP_LINK      = 0,
    APP_CLOCK     = 1,
    APP_SENTRY    = 2,
    APP_IR        = 3,
    APP_RANGE     = 4,
    APP_DAC       = 5,
    APP_TELEMETRY = 6,
    APP_LEVEL_DB  = 7,
    APP_MOTION    = 8,
    APP_COIN      = 9,
    APP_STICKCAST = 10,
    APP_SETTINGS  = 11
};

// Display canvas (flicker-free 240x135)
M5Canvas    s_fb(&M5.Display);
Preferences s_nvs;
WebServer   s_web(80);
bool        s_fs_ok = false;

// Preferences & Dynamic App Visibility Mask (bit i = app i enabled; bit 11 Settings always ON)
plus2_prefs_t s_prefs{1, 180, 150, "StickC-Plus2", 1.75f, 74};
uint32_t      s_app_mask   = 0x0FFFu; // All 12 enabled by default
int           s_vis_apps[APP_COUNT];
int           s_vis_count  = APP_COUNT;
int           s_active_app = APP_LAUNCHER;
int           s_menu_idx   = 0;
bool          s_portal_on  = false;

// Always-on StickLink v2 State
const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
portMUX_TYPE  s_rx_mux         = portMUX_INITIALIZER_UNLOCKED;
sl_packet_t   s_rx_queue[8];
int8_t        s_rx_rssi_q[8];
volatile int  s_rx_head = 0, s_rx_tail = 0;

uint32_t s_rx_count = 0, s_tx_count = 0;
int8_t   s_last_rssi = -60;
char     s_last_hub[20] = "Waiting...";
char     s_last_cmd[36] = "ESP-NOW Ch1 + Grove Ready";
char     s_last_via[8]  = "--";
uint32_t s_last_beacon_ms = 0;
uint32_t s_last_rtc_bcast = 0;

// Clock / Stopwatch
bool     s_sw_running = false;
uint32_t s_sw_start_ms = 0, s_sw_acc_ms = 0;

// Tripwire Sentry
bool     s_sentry_armed = false, s_sentry_tripped = false;
uint32_t s_sentry_trips = 0;
char     s_sentry_reason[28] = "Disarmed";

// IR Universal Remote (12+ Brands + TV-B-Gone Sweep)
struct p2_ir_t { const char* name; uint8_t proto; uint8_t addr; uint8_t cmd; };
const p2_ir_t IR_BRANDS[12] = {
    {"LG TV Power",       0, 0x04, 0x08},
    {"Samsung TV Power",  1, 0x07, 0x02},
    {"Sony TV Power",     2, 0x01, 0x15},
    {"Vizio TV Power",    0, 0x04, 0x08},
    {"TCL / Roku Power",  0, 0xEA, 0x17},
    {"Hisense TV Power",  0, 0x00, 0x0D},
    {"Toshiba TV Power",  0, 0x40, 0x12},
    {"Panasonic Power",   0, 0x02, 0x3D},
    {"Philips TV Power",  0, 0x00, 0x0C},
    {"Sharp TV Power",    0, 0x01, 0x16},
    {"Generic NEC Power", 0, 0x00, 0x45},
    {"ALL TV-B-Gone Swp", 3, 0x00, 0x00}
};
int      s_ir_idx = 0;
bool     s_tvbgone_run = false;
int      s_tvbgone_step = 0;
uint32_t s_tvbgone_ms = 0;

// Pager & Range Tester
int      s_range_mode = 0;
uint32_t s_ping_sent = 0, s_pong_rx = 0, s_last_ping_ms = 0;
int8_t   s_rssi_hist[36]{};
int      s_rssi_pos = 0, s_chat_preset = 0;
char     s_chat_inbox[3][32] = {"StickLink Chat Ready", "", ""};
const char* CHAT_PRESETS[4] = {"Plus2: OK!", "Plus2: Check In", "Plus2: Alert!", "Plus2: Sync RTC"};

// True Analog DAC Generator
plus2_dac_state_t s_dac{false, PLUS2_PIN_DAC1, 1, 100};
uint8_t  s_sine_lut[64];
uint32_t s_dac_phase = 0;

// Telemetry & Bus Probe
bool     s_telem_stream = false;
uint32_t s_last_telem_ms = 0;
uint8_t  s_i2c_found[8]{};
int      s_i2c_count = 0, s_hat_mv = 0;
bool     s_grove_i2c_mode = false;

// Spirit Level & dB Meter
int      s_lvl_mode = 0, s_cur_db = 35, s_peak_db = 35;
int16_t  s_mic_buf[128];

// Motion & Gyro Scope
int      s_mot_mode = 0; // 0=Accel, 1=Gyro
int8_t   s_mx[56]{}, s_my[56]{}, s_mz[56]{};
int      s_mpos = 0;

// Shake Coin Toss
int      s_coin_flip = 0, s_coin_res = 0;
uint32_t s_coin_h = 0, s_coin_t = 0, s_coin_shake_ms = 0;

// StickCast HUD & Fob
plus2_hud_card_t s_hud{};
int s_fob_action = 0;
const char* FOB_NAMES[3] = {"Ping StickS3", "Trigger Beep", "IR Relay Test"};

// Settings & Custom Packs
int s_set_idx = 0;
File s_pack_up_file;

// WebSerial Studio Command Buffer (115200 baud on USB COM3)
String s_ser_line;
void save_prefs();
void sl_send(uint8_t cmd, uint32_t arg1, uint32_t arg2, const char* msg);
void set_grove_i2c_mode(bool i2c_on);

int b64_val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

void send_serial_info() {
    auto dt = M5.Rtc.getDateTime();
    char rstr[24];
    snprintf(rstr, sizeof(rstr), "%04d-%02d-%02d %02d:%02d:%02d",
             dt.date.year, dt.date.month, dt.date.date,
             dt.time.hours, dt.time.minutes, dt.time.seconds);
    String out = "<<<{\"ok\":true,\"device\":\"M5StickC-Plus2\",\"fw\":\"Plus2 OS v2.2\",\"node\":\"";
    out += s_prefs.node_name;
    out += "\",\"battery_pct\":" + String(M5.Power.getBatteryLevel());
    out += ",\"battery_mv\":" + String(M5.Power.getBatteryVoltage());
    out += ",\"free_heap\":" + String(ESP.getFreeHeap());
    out += ",\"uptime_s\":" + String(millis() / 1000u);
    out += ",\"rotation\":" + String(s_prefs.rotation);
    out += ",\"brightness\":" + String(s_prefs.brightness);
    out += ",\"volume\":" + String(s_prefs.volume);
    out += ",\"app_mask\":" + String(s_app_mask);
    out += ",\"active_app\":" + String(s_active_app);
    out += ",\"rx_count\":" + String(s_rx_count);
    out += ",\"tx_count\":" + String(s_tx_count);
    out += ",\"last_hub\":\"" + String(s_last_hub) + "\"";
    out += ",\"last_via\":\"" + String(s_last_via) + "\"";
    out += ",\"rtc_time\":\"" + String(rstr) + "\"";
    out += ",\"rtc_epoch\":" + String(plus2_rtc_get_epoch());
    out += ",\"fs_used\":" + String(s_fs_ok ? LittleFS.usedBytes() : 0);
    out += ",\"fs_total\":" + String(s_fs_ok ? LittleFS.totalBytes() : 0);
    out += ",\"apps\":[";
    for (int i = 0; i < APP_COUNT; ++i) {
        if (i > 0) out += ",";
        out += "{\"id\":" + String(i) + ",\"name\":\"" + String(APP_TITLES[i]) +
               "\",\"enabled\":" + String((s_app_mask & (1u << i)) ? "true" : "false") + "}";
    }
    out += "],\"packs\":[";
    if (s_fs_ok) {
        File dir = LittleFS.open("/packs");
        bool first = true;
        if (dir && dir.isDirectory()) {
            File f = dir.openNextFile();
            while (f) {
                if (!first) out += ",";
                first = false;
                String nm = String(f.name());
                int sl = nm.lastIndexOf('/');
                if (sl >= 0) nm = nm.substring(sl + 1);
                out += "{\"name\":\"" + nm + "\",\"size\":" + String(f.size()) + "}";
                f = dir.openNextFile();
            }
        }
    }
    out += "]}\n";
    Serial.print(out);
}

void handle_serial_cmd(String line) {
    line.trim();
    if (!line.startsWith("@")) return;

    if (line == "@INFO" || line == "@PING") {
        if (line == "@PING") {
            sl_send(SL_CMD_PING, 0, 0, "Studio Ping");
            if (s_prefs.volume > 0) M5.Speaker.tone(1200, 40);
        }
        send_serial_info();
    } else if (line == "@BEEP") {
        if (s_prefs.volume > 0) { M5.Speaker.tone(1320, 70); delay(80); M5.Speaker.tone(1760, 90); }
        Serial.println("<<<{\"ok\":true,\"cmd\":\"BEEP\"}");
    } else if (line.startsWith("@APPS ")) {
        uint32_t m = strtoul(line.substring(6).c_str(), nullptr, 10);
        s_app_mask = m | (1u << APP_SETTINGS);
        save_prefs();
        send_serial_info();
    } else if (line.startsWith("@LAUNCH ")) {
        int id = line.substring(8).toInt();
        if (id >= -1 && id < APP_COUNT) {
            set_grove_i2c_mode(false);
            M5.Mic.end();
            s_active_app = id;
        }
        send_serial_info();
    } else if (line.startsWith("@TIME ")) {
        uint32_t ep = strtoul(line.substring(6).c_str(), nullptr, 10);
        if (ep > 1700000000u) {
            plus2_rtc_set_epoch(ep);
            sl_send(SL_CMD_TIME_SYNC, ep, 0, "Studio RTC Sync");
            if (s_prefs.volume > 0) M5.Speaker.tone(1400, 45);
        }
        send_serial_info();
    } else if (line.startsWith("@PREF ")) {
        // @PREF <rot> <bri> <vol> <node_name>
        String rest = line.substring(6);
        int s1 = rest.indexOf(' '), s2 = rest.indexOf(' ', s1 + 1), s3 = rest.indexOf(' ', s2 + 1);
        if (s1 > 0 && s2 > s1 && s3 > s2) {
            int rot = rest.substring(0, s1).toInt();
            int bri = rest.substring(s1 + 1, s2).toInt();
            int vol = rest.substring(s2 + 1, s3).toInt();
            String nm = rest.substring(s3 + 1); nm.trim();
            if (rot == 1 || rot == 3) { s_prefs.rotation = rot; M5.Display.setRotation(rot); }
            s_prefs.brightness = constrain(bri, 30, 255); M5.Display.setBrightness(s_prefs.brightness);
            s_prefs.volume = constrain(vol, 0, 255); M5.Speaker.setVolume(s_prefs.volume);
            if (nm.length() > 0) snprintf(s_prefs.node_name, sizeof(s_prefs.node_name), "%s", nm.c_str());
            save_prefs();
        }
        send_serial_info();
    } else if (line.startsWith("@PACK_DEL ")) {
        String fn = line.substring(10); fn.trim();
        fn.replace("/", ""); fn.replace("..", "");
        if (s_fs_ok && fn.length() > 0) LittleFS.remove("/packs/" + fn);
        send_serial_info();
    } else if (line.startsWith("@PACK_B64 ")) {
        String rest = line.substring(10);
        int sp = rest.indexOf(' ');
        if (s_fs_ok && sp > 0) {
            String fn = rest.substring(0, sp); fn.replace("/", ""); fn.replace("..", "");
            String b64 = rest.substring(sp + 1); b64.trim();
            LittleFS.mkdir("/packs");
            File f = LittleFS.open("/packs/" + fn, "w");
            if (f) {
                uint32_t acc = 0; int bits = 0;
                for (size_t i = 0; i < b64.length(); ++i) {
                    int v = b64_val(b64[i]);
                    if (v < 0) continue;
                    acc = (acc << 6) | (uint32_t)v;
                    bits += 6;
                    if (bits >= 8) {
                        bits -= 8;
                        uint8_t b = (uint8_t)((acc >> bits) & 0xFFu);
                        f.write(&b, 1);
                    }
                }
                f.close();
            }
        }
        send_serial_info();
    }
}

void rebuild_visible_apps() {
    s_app_mask |= (1u << APP_SETTINGS); // Always keep Settings & App Manager visible
    s_vis_count = 0;
    for (int i = 0; i < APP_COUNT; ++i) {
        if (s_app_mask & (1u << i)) {
            s_vis_apps[s_vis_count++] = i;
        }
    }
    if (s_menu_idx >= s_vis_count) s_menu_idx = 0;
}

void load_prefs() {
    s_nvs.begin("plus2os", true);
    s_prefs.rotation         = s_nvs.getUChar("rot", 1);
    s_prefs.brightness       = s_nvs.getUChar("bri", 180);
    s_prefs.volume           = s_nvs.getUChar("vol", 150);
    s_prefs.sentry_g_thresh  = s_nvs.getFloat("s_g", 1.75f);
    s_prefs.sentry_db_thresh = s_nvs.getInt("s_db", 74);
    s_app_mask               = s_nvs.getUInt("appmask", 0x0FFFu);
    String nm                = s_nvs.getString("name", "StickC-Plus2");
    snprintf(s_prefs.node_name, sizeof(s_prefs.node_name), "%s", nm.c_str());
    s_nvs.end();
    rebuild_visible_apps();
}

void save_prefs() {
    s_nvs.begin("plus2os", false);
    s_nvs.putUChar("rot", s_prefs.rotation);
    s_nvs.putUChar("bri", s_prefs.brightness);
    s_nvs.putUChar("vol", s_prefs.volume);
    s_nvs.putFloat("s_g", s_prefs.sentry_g_thresh);
    s_nvs.putInt("s_db", s_prefs.sentry_db_thresh);
    s_nvs.putUInt("appmask", s_app_mask);
    s_nvs.putString("name", s_prefs.node_name);
    s_nvs.end();
    rebuild_visible_apps();
}

// --- StickLink v2 Transport ---
void sl_send(uint8_t cmd, uint32_t arg1, uint32_t arg2, const char* msg) {
    if (s_portal_on) return;
    sl_packet_t pkt{};
    pkt.magic       = SL_MAGIC;
    pkt.version     = SL_VERSION;
    pkt.cmd         = cmd;
    int bat         = M5.Power.getBatteryLevel();
    pkt.battery_pct = static_cast<uint8_t>(bat < 0 ? 0 : (bat > 100 ? 100 : bat));
    pkt.arg1        = arg1;
    pkt.arg2        = arg2;
    snprintf(pkt.name, sizeof(pkt.name), "%s", s_prefs.node_name);
    if (msg) snprintf(pkt.text, sizeof(pkt.text), "%s", msg);

    esp_now_send(BROADCAST_MAC, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt));
    if (!s_grove_i2c_mode) {
        Serial2.write(reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt));
    }
    s_tx_count++;
}

void push_chat_msg(const char* from, const char* msg) {
    snprintf(s_chat_inbox[0], 32, "%s", s_chat_inbox[1]);
    snprintf(s_chat_inbox[1], 32, "%s", s_chat_inbox[2]);
    snprintf(s_chat_inbox[2], 32, "%.8s: %.20s", from, msg);
}

void handle_incoming_pkt(const sl_packet_t& pkt, const char* via, int8_t rssi) {
    if (pkt.magic != SL_MAGIC || pkt.version != SL_VERSION) return;
    s_rx_count++;
    s_last_rssi = rssi;
    snprintf(s_last_via, sizeof(s_last_via), "%s", via);
    snprintf(s_last_hub, sizeof(s_last_hub), "%s", pkt.name[0] ? pkt.name : "StickS3");

    switch (pkt.cmd) {
        case SL_CMD_PING:
            snprintf(s_last_cmd, sizeof(s_last_cmd), "PING -> Sent PONG!");
            sl_send(SL_CMD_PONG, 0, 0, "Plus2 Pong!");
            break;
        case SL_CMD_PONG:
            s_pong_rx++;
            s_rssi_hist[s_rssi_pos] = rssi;
            s_rssi_pos = (s_rssi_pos + 1) % 36;
            snprintf(s_last_cmd, sizeof(s_last_cmd), "PONG RSSI:%ddBm", (int)rssi);
            if (s_active_app == APP_RANGE && s_range_mode == 0 && s_prefs.volume > 0) {
                M5.Speaker.tone(constrain(700 + (rssi + 95) * 18, 500, 2200), 25);
            }
            break;
        case SL_CMD_BEEP:
            snprintf(s_last_cmd, sizeof(s_last_cmd), "BEEP Triggered!");
            if (s_prefs.volume > 0) { M5.Speaker.tone(1320, 80); delay(90); M5.Speaker.tone(1760, 100); }
            break;
        case SL_CMD_IR_NEC:
            snprintf(s_last_cmd, sizeof(s_last_cmd), "IR NEC 0x%02lX/0x%02lX",
                     (unsigned long)(pkt.arg1 & 0xFFu), (unsigned long)(pkt.arg2 & 0xFFu));
            plus2_ir_send_nec(static_cast<uint8_t>(pkt.arg1 & 0xFFu), static_cast<uint8_t>(pkt.arg2 & 0xFFu));
            if (s_prefs.volume > 0) M5.Speaker.tone(980, 50);
            break;
        case SL_CMD_TEXT:
            snprintf(s_last_cmd, sizeof(s_last_cmd), "%.34s", pkt.text);
            push_chat_msg(s_last_hub, pkt.text);
            if (s_prefs.volume > 0) M5.Speaker.tone(1100, 40);
            break;
        case SL_CMD_TIME_SYNC:
            if (pkt.arg1 > 1700000000u) {
                plus2_rtc_set_epoch(pkt.arg1);
                snprintf(s_last_cmd, sizeof(s_last_cmd), "RTC Synced!");
            }
            break;
        case SL_CMD_HUD_PUSH:
            s_hud.valid = true; s_hud.metric1 = pkt.arg1; s_hud.metric2 = pkt.arg2;
            snprintf(s_hud.title, sizeof(s_hud.title), "%s", pkt.text[0] ? pkt.text : "StickS3 HUD");
            snprintf(s_hud.hub, sizeof(s_hud.hub), "%s", s_last_hub);
            s_hud.rx_ms = millis();
            snprintf(s_last_cmd, sizeof(s_last_cmd), "HUD: %.28s", s_hud.title);
            break;
        case SL_CMD_DAC_SET:
            s_dac.pin = ((pkt.arg1 >> 16) == 26) ? PLUS2_PIN_DAC2 : PLUS2_PIN_DAC1;
            s_dac.wave = static_cast<uint8_t>(pkt.arg1 & 0xFFu);
            if (s_dac.wave > 4) s_dac.wave = 1;
            s_dac.val = pkt.arg2 ? pkt.arg2 : 100;
            s_dac.enabled = true;
            snprintf(s_last_cmd, sizeof(s_last_cmd), "DAC G%u W%u %lu", s_dac.pin, s_dac.wave, (unsigned long)s_dac.val);
            if (s_prefs.volume > 0) M5.Speaker.tone(1250, 45);
            break;
        case SL_CMD_BEACON:
            snprintf(s_last_cmd, sizeof(s_last_cmd), "Hub: %.26s", pkt.text);
            break;
        default: break;
    }
}

void on_espnow_recv(const uint8_t* mac, const uint8_t* data, int len) {
    (void)mac;
    if (len != static_cast<int>(sizeof(sl_packet_t))) return;
    portENTER_CRITICAL(&s_rx_mux);
    int next = (s_rx_head + 1) & 7;
    if (next != s_rx_tail) {
        memcpy(&s_rx_queue[s_rx_head], data, sizeof(sl_packet_t));
        s_rx_rssi_q[s_rx_head] = -55;
        s_rx_head = next;
    }
    portEXIT_CRITICAL(&s_rx_mux);
}

void init_espnow() {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
    if (esp_now_init() == ESP_OK) {
        esp_now_register_recv_cb(on_espnow_recv);
        esp_now_peer_info_t peer{};
        memcpy(peer.peer_addr, BROADCAST_MAC, 6);
        peer.channel = 1; peer.encrypt = false;
        esp_now_add_peer(&peer);
    }
}

int sample_mic_db() {
    if (!M5.Mic.isEnabled()) M5.Mic.begin();
    if (!M5.Mic.record(s_mic_buf, 128, 16000)) return s_cur_db;
    int64_t sum = 0;
    for (int i = 0; i < 128; ++i) sum += s_mic_buf[i];
    float mean = sum / 128.0f;
    double sq = 0;
    for (int i = 0; i < 128; ++i) { float v = s_mic_buf[i] - mean; sq += v * v; }
    float rms = sqrtf((float)(sq / 128.0));
    float db = (rms > 1.0f) ? (20.0f * log10f(rms / 32768.0f) + 96.0f) : 25.0f;
    return constrain((int)db, 25, 105);
}

void set_grove_i2c_mode(bool i2c_on) {
    if (s_grove_i2c_mode == i2c_on) return;
    if (i2c_on) {
        Serial2.end();
        Wire1.begin(PLUS2_PIN_GROVE_TX, PLUS2_PIN_GROVE_RX, 100000);
        s_grove_i2c_mode = true;
    } else {
        Wire1.end();
        Serial2.begin(115200, SERIAL_8N1, PLUS2_PIN_GROVE_RX, PLUS2_PIN_GROVE_TX);
        s_grove_i2c_mode = false;
    }
}

void scan_grove_i2c() {
    set_grove_i2c_mode(true);
    s_i2c_count = 0;
    for (uint8_t a = 8; a < 120 && s_i2c_count < 8; ++a) {
        Wire1.beginTransmission(a);
        if (Wire1.endTransmission() == 0) s_i2c_found[s_i2c_count++] = a;
    }
}

// --- StickOS-Matched Plus2 Web Companion & App Manager (`http://192.168.4.1`) ---
void start_web_portal() {
    if (s_portal_on) return;
    esp_now_deinit();
    WiFi.mode(WIFI_AP);
    WiFi.softAP("Plus2-Setup");

    s_web.on("/", HTTP_GET, []() {
        String h =
            "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>Plus2 Companion Studio</title>"
            "<style>body{background:#0b1017;color:#e6eef8;font-family:system-ui,sans-serif;padding:16px;max-width:540px;margin:auto;}"
            ".card{background:#121a24;border:1px solid #243244;border-radius:10px;padding:14px;margin:12px 0;}"
            "h2,h3{color:#22d3ee;margin:0 0 10px;}label{display:flex;align-items:center;gap:8px;padding:5px 0;}"
            "button,input[type=text],input[type=file]{padding:9px;border-radius:6px;border:1px solid #334;background:#1b2635;color:#fff;width:100%;box-sizing:border-box;margin:5px 0;}"
            "button{background:#0284c7;font-weight:600;cursor:pointer;}button.del{background:#b91c1c;width:auto;padding:4px 10px;}"
            ".row{display:flex;justify-content:space-between;align-items:center;border-bottom:1px solid #1e293b;padding:5px 0;}"
            "a{color:#34d399;}</style></head><body>"
            "<h2>Plus2 Companion Studio v2.1</h2>"
            "<p>Node: <strong>" + String(s_prefs.node_name) + "</strong> | Bat: <strong>" +
            String(M5.Power.getBatteryLevel()) + "%</strong> | <a href='/stats'>/stats JSON</a></p>"
            "<div class='card'><h3>Add / Remove Launcher Apps</h3><form action='/save_apps' method='GET'>";
        for (int i = 0; i < APP_COUNT - 1; ++i) {
            bool on = (s_app_mask & (1u << i)) != 0;
            h += "<label><input type='checkbox' name='a" + String(i) + "' value='1'" +
                 (on ? " checked" : "") + "> " + String(APP_TITLES[i]) + "</label>";
        }
        h += "<button type='submit'>Save Launcher Apps</button></form></div>";

        h += "<div class='card'><h3>Custom LittleFS Packs (/packs/)</h3>";
        if (s_fs_ok) {
            File dir = LittleFS.open("/packs");
            if (dir && dir.isDirectory()) {
                File f = dir.openNextFile();
                while (f) {
                    String nm = String(f.name());
                    h += "<div class='row'><span>" + nm + " (" + String(f.size()) + " B)</span>"
                         "<a href='/del_pack?f=" + nm + "'><button class='del' type='button'>Remove</button></a></div>";
                    f = dir.openNextFile();
                }
            }
            h += "<form method='POST' action='/upload_pack' enctype='multipart/form-data'>"
                 "<input type='file' name='pack' accept='.txt,.ir,.json'>"
                 "<button type='submit'>Add Pack to Plus2</button></form>";
        } else {
            h += "<p>LittleFS unavailable.</p>";
        }
        h += "</div>";

        h += "<div class='card'><h3>RTC Sync, Name &amp; Cable-Free OTA</h3>"
             "<button onclick=\"fetch('/set_time?epoch='+Math.floor(Date.now()/1000)).then(r=>r.text()).then(alert)\">1-Click Sync BM8563 RTC</button>"
             "<form action='/set_name' method='GET'><input type='text' name='n' value='" + String(s_prefs.node_name) +
             "' maxlength='15'><button type='submit'>Save Node Name</button></form>"
             "<form method='POST' action='/ota' enctype='multipart/form-data'><input type='file' name='fw' accept='.bin'>"
             "<button type='submit'>Flash Firmware OTA (.bin)</button></form></div></body></html>";
        s_web.send(200, "text/html", h);
    });

    s_web.on("/stats", HTTP_GET, []() {
        char j[280];
        snprintf(j, sizeof(j),
                 "{\"device\":\"M5StickC-Plus2\",\"node\":\"%s\",\"fw\":\"Plus2 OS v2.1\","
                 "\"battery_pct\":%d,\"battery_mv\":%d,\"free_heap\":%lu,\"uptime_s\":%lu,"
                 "\"active_apps\":%d,\"fs_used\":%lu,\"fs_total\":%lu}",
                 s_prefs.node_name, M5.Power.getBatteryLevel(), M5.Power.getBatteryVoltage(),
                 (unsigned long)ESP.getFreeHeap(), (unsigned long)(millis() / 1000u),
                 s_vis_count, s_fs_ok ? (unsigned long)LittleFS.usedBytes() : 0ul,
                 s_fs_ok ? (unsigned long)LittleFS.totalBytes() : 0ul);
        s_web.send(200, "application/json", j);
    });

    s_web.on("/save_apps", HTTP_GET, []() {
        uint32_t mask = (1u << APP_SETTINGS);
        for (int i = 0; i < APP_COUNT - 1; ++i) {
            if (s_web.hasArg("a" + String(i))) mask |= (1u << i);
        }
        s_app_mask = mask;
        save_prefs();
        s_web.sendHeader("Location", "/");
        s_web.send(302, "text/plain", "");
    });

    s_web.on("/del_pack", HTTP_GET, []() {
        if (s_fs_ok && s_web.hasArg("f")) {
            String p = s_web.arg("f");
            if (!p.startsWith("/")) p = "/packs/" + p;
            if (p.indexOf("..") < 0) LittleFS.remove(p);
        }
        s_web.sendHeader("Location", "/");
        s_web.send(302, "text/plain", "");
    });

    s_web.on("/upload_pack", HTTP_POST,
        []() { s_web.sendHeader("Location", "/"); s_web.send(302, "text/plain", ""); },
        []() {
            if (!s_fs_ok) return;
            HTTPUpload& up = s_web.upload();
            if (up.status == UPLOAD_FILE_START) {
                LittleFS.mkdir("/packs");
                String fn = up.filename;
                fn.replace("/", "_"); fn.replace("..", "_");
                s_pack_up_file = LittleFS.open("/packs/" + fn, "w");
            } else if (up.status == UPLOAD_FILE_WRITE && s_pack_up_file) {
                s_pack_up_file.write(up.buf, up.currentSize);
            } else if (up.status == UPLOAD_FILE_END && s_pack_up_file) {
                s_pack_up_file.close();
            }
        }
    );

    s_web.on("/set_time", HTTP_GET, []() {
        if (s_web.hasArg("epoch")) {
            plus2_rtc_set_epoch(strtoul(s_web.arg("epoch").c_str(), nullptr, 10));
            s_web.send(200, "text/plain", "BM8563 RTC Synced!");
        } else s_web.send(400, "text/plain", "Missing epoch");
    });

    s_web.on("/set_name", HTTP_GET, []() {
        if (s_web.hasArg("n") && s_web.arg("n").length() > 0) {
            snprintf(s_prefs.node_name, sizeof(s_prefs.node_name), "%s", s_web.arg("n").c_str());
            save_prefs();
        }
        s_web.sendHeader("Location", "/");
        s_web.send(302, "text/plain", "");
    });

    s_web.on("/ota", HTTP_POST,
        []() {
            bool ok = !Update.hasError();
            s_web.send(200, "text/plain", ok ? "OTA OK! Rebooting..." : "OTA Failed");
            if (ok) { delay(300); ESP.restart(); }
        },
        []() {
            HTTPUpload& up = s_web.upload();
            if (up.status == UPLOAD_FILE_START) Update.begin(UPDATE_SIZE_UNKNOWN);
            else if (up.status == UPLOAD_FILE_WRITE) Update.write(up.buf, up.currentSize);
            else if (up.status == UPLOAD_FILE_END) Update.end(true);
        }
    );

    s_web.begin();
    s_portal_on = true;
}

void stop_web_portal() {
    if (!s_portal_on) return;
    s_web.stop();
    WiFi.softAPdisconnect(true);
    s_portal_on = false;
    init_espnow();
}

// --- Top Bar & Footer ---
void draw_chrome(const char* title, const char* footer) {
    auto dt = M5.Rtc.getDateTime();
    s_fb.fillRect(0, 0, 240, 18, 0x0883);
    s_fb.setTextSize(1);
    s_fb.setTextColor(0x07FF, 0x0883);
    s_fb.setCursor(4, 5);
    s_fb.printf("%-16.16s", title);
    s_fb.setTextColor(TFT_WHITE, 0x0883);
    s_fb.setCursor(130, 5);
    s_fb.printf("%02d:%02d", dt.time.hours, dt.time.minutes);
    int bat = M5.Power.getBatteryLevel();
    s_fb.setTextColor(bat > 25 ? TFT_GREEN : TFT_RED, 0x0883);
    s_fb.setCursor(172, 5);
    s_fb.printf("%3d%%", bat < 0 ? 0 : bat);
    s_fb.setTextColor(s_portal_on ? TFT_YELLOW : TFT_CYAN, 0x0883);
    s_fb.setCursor(204, 5);
    s_fb.print(s_portal_on ? "AP" : (s_rx_count ? s_last_via : "--"));
    s_fb.fillRect(0, 119, 240, 16, 0x10A2);
    s_fb.setTextColor(TFT_WHITE, 0x10A2);
    s_fb.setCursor(4, 123);
    s_fb.print(footer);
}

void draw_launcher() {
    char hdr[20];
    snprintf(hdr, sizeof(hdr), "PLUS2 OS (%d)", s_vis_count);
    draw_chrome(hdr, "[A]Open [B]Next [C]Sleep");
    int vis = 5;
    int scroll = (s_menu_idx >= vis) ? (s_menu_idx - vis + 1) : 0;
    for (int r = 0; r < vis && (scroll + r) < s_vis_count; ++r) {
        int vi = scroll + r;
        int id = s_vis_apps[vi];
        int y  = 22 + r * 19;
        bool sel = (vi == s_menu_idx);
        uint16_t bg = sel ? 0x035F : 0x0841;
        s_fb.fillRoundRect(5, y, 224, 17, 3, bg);
        s_fb.setTextColor(sel ? TFT_WHITE : 0xCE79, bg);
        s_fb.setCursor(11, y + 5);
        s_fb.printf("%d. %s", vi + 1, APP_TITLES[id]);
    }
    if (s_vis_count > vis) {
        int th = (vis * 94) / s_vis_count;
        int ty = 22 + (scroll * (94 - th)) / (s_vis_count - vis);
        s_fb.fillRect(233, 22, 3, 94, 0x2104);
        s_fb.fillRoundRect(232, ty, 5, th, 2, 0x07FF);
    }
}

void draw_app_link() {
    draw_chrome("STICKLINK v2", "[A]Ping+RTC [B]Beep [C]Home");
    s_fb.setTextColor(TFT_WHITE, TFT_BLACK);
    s_fb.setCursor(8, 26); s_fb.printf("Node : %s", s_prefs.node_name);
    s_fb.setCursor(8, 42); s_fb.printf("Hub  : %-18s", s_last_hub);
    s_fb.setTextColor(TFT_GREEN, TFT_BLACK);
    s_fb.setCursor(8, 58); s_fb.printf("Link : %-5s RX:%lu TX:%lu", s_last_via,
                                       (unsigned long)s_rx_count, (unsigned long)s_tx_count);
    s_fb.fillRoundRect(6, 76, 228, 36, 4, 0x10A2);
    s_fb.setTextColor(TFT_YELLOW, 0x10A2);
    s_fb.setCursor(12, 82); s_fb.print("Last Event:");
    s_fb.setTextColor(TFT_WHITE, 0x10A2);
    s_fb.setCursor(12, 96); s_fb.printf("%.34s", s_last_cmd);
}

void draw_app_clock() {
    draw_chrome("BM8563 RTC", "[A]SyncS3 [B]StpWtch [C]Home");
    auto dt = M5.Rtc.getDateTime();
    s_fb.setTextColor(0x07FF, TFT_BLACK); s_fb.setTextSize(3);
    s_fb.setCursor(22, 26); s_fb.printf("%02d:%02d:%02d", dt.time.hours, dt.time.minutes, dt.time.seconds);
    s_fb.setTextSize(1); s_fb.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    s_fb.setCursor(42, 56); s_fb.printf("%04d-%02d-%02d  Ep:%lu", dt.date.year, dt.date.month, dt.date.date, (unsigned long)plus2_rtc_get_epoch());
    uint32_t sw = s_sw_acc_ms + (s_sw_running ? (millis() - s_sw_start_ms) : 0);
    s_fb.fillRoundRect(8, 74, 224, 36, 4, 0x10A2);
    s_fb.setTextColor(s_sw_running ? TFT_GREEN : TFT_YELLOW, 0x10A2);
    s_fb.setCursor(14, 80); s_fb.print(s_sw_running ? "STOPWATCH RUNNING" : "STOPWATCH PAUSED (Hld A Clr)");
    s_fb.setTextSize(2); s_fb.setTextColor(TFT_WHITE, 0x10A2);
    s_fb.setCursor(14, 92);
    s_fb.printf("%02lu:%02lu.%03lu", (unsigned long)(sw / 60000u),
                (unsigned long)((sw / 1000u) % 60u), (unsigned long)(sw % 1000u));
    s_fb.setTextSize(1);
}

void draw_app_sentry() {
    draw_chrome("TRIPWIRE SENTRY", "[A]Arm/Clr [B]Test [C]Home");
    uint16_t bg = s_sentry_tripped ? 0xA800 : (s_sentry_armed ? 0x0360 : 0x10A2);
    s_fb.fillRoundRect(6, 22, 228, 38, 5, bg);
    s_fb.setTextSize(2); s_fb.setTextColor(TFT_WHITE, bg);
    s_fb.setCursor(18, 33); s_fb.print(s_sentry_tripped ? "ALERT TRIPPED!" : (s_sentry_armed ? "SENTRY ARMED" : "DISARMED"));
    s_fb.setTextSize(1);
    s_fb.setTextColor(TFT_CYAN, TFT_BLACK); s_fb.setCursor(8, 68);
    s_fb.printf("Shock > %.2fg  |  Alerts: %lu", s_prefs.sentry_g_thresh, (unsigned long)s_sentry_trips);
    s_fb.setTextColor(TFT_YELLOW, TFT_BLACK); s_fb.setCursor(8, 88);
    s_fb.printf("Status: %s", s_sentry_reason);
}

void draw_app_ir() {
    draw_chrome("IR UNIVERSAL 12+", "[A]Blast [B]Brand [C]Home");
    int vis = 4, sc = (s_ir_idx >= vis) ? (s_ir_idx - vis + 1) : 0;
    for (int r = 0; r < vis && (sc + r) < 12; ++r) {
        int i = sc + r, y = 24 + r * 22;
        uint16_t bg = (i == s_ir_idx) ? 0x035F : 0x10A2;
        s_fb.fillRoundRect(6, y, 228, 19, 3, bg);
        s_fb.setTextColor(i == s_ir_idx ? TFT_WHITE : 0x07FF, bg);
        s_fb.setCursor(12, y + 6);
        s_fb.printf("%2d. %s", i + 1, IR_BRANDS[i].name);
    }
    if (s_tvbgone_run) {
        s_fb.fillRoundRect(160, 90, 72, 19, 3, TFT_RED);
        s_fb.setTextColor(TFT_WHITE, TFT_RED);
        s_fb.setCursor(168, 96); s_fb.printf("SWP %d/11", s_tvbgone_step + 1);
    }
}

void draw_app_range() {
    draw_chrome(s_range_mode ? "ESPNOW PAGER" : "RF RANGE TEST",
                s_range_mode ? "[A]Send [B]Preset [C]Home" : "[A]Mode [B]Reset [C]Home");
    if (s_range_mode == 0) {
        uint32_t pct = s_ping_sent ? ((s_pong_rx * 100u) / s_ping_sent) : 0;
        s_fb.setTextColor(TFT_WHITE, TFT_BLACK); s_fb.setCursor(8, 24);
        s_fb.printf("TX:%lu RX:%lu OK:%lu%% RSSI:%d", (unsigned long)s_ping_sent, (unsigned long)s_pong_rx, (unsigned long)pct, (int)s_last_rssi);
        s_fb.fillRoundRect(6, 40, 228, 72, 4, 0x0841);
        for (int i = 0; i < 36; ++i) {
            int r = s_rssi_hist[(s_rssi_pos + i) % 36];
            int h = constrain(r == 0 ? 2 : (r + 100), 2, 64);
            s_fb.fillRect(12 + i * 6, 108 - h, 4, h, h > 42 ? TFT_GREEN : (h > 24 ? TFT_YELLOW : TFT_RED));
        }
    } else {
        s_fb.fillRoundRect(6, 22, 228, 64, 4, 0x0841);
        for (int i = 0; i < 3; ++i) {
            s_fb.setTextColor(i == 2 ? TFT_GREEN : TFT_WHITE, 0x0841);
            s_fb.setCursor(10, 28 + i * 19); s_fb.print(s_chat_inbox[i]);
        }
        s_fb.fillRoundRect(6, 92, 228, 22, 4, 0x035F);
        s_fb.setTextColor(TFT_YELLOW, 0x035F); s_fb.setCursor(10, 99);
        s_fb.printf("TX: %s", CHAT_PRESETS[s_chat_preset]);
    }
}

void draw_app_dac() {
    static const char* WNAMES[5] = {"DC REF", "SINE  ", "TRIANG", "SAWTTH", "SQUARE"};
    draw_chrome("TRUE DAC G25/26", "[A]On/Off [B]Wave [C]Home");
    uint16_t bg = s_dac.enabled ? 0x0360 : 0x10A2;
    s_fb.fillRoundRect(6, 22, 228, 36, 4, bg);
    s_fb.setTextSize(2); s_fb.setTextColor(TFT_WHITE, bg); s_fb.setCursor(12, 32);
    if (s_dac.wave == 0) s_fb.printf("G%u DC %lu mV", s_dac.pin, (unsigned long)s_dac.val);
    else s_fb.printf("G%u %s", s_dac.pin, WNAMES[s_dac.wave]);
    s_fb.setTextSize(1);
    s_fb.setTextColor(TFT_CYAN, TFT_BLACK); s_fb.setCursor(8, 68);
    s_fb.printf("Status: %s  |  Hold [A]: G25/G26", s_dac.enabled ? "ACTIVE" : "OFF");
    s_fb.setTextColor(TFT_LIGHTGREY, TFT_BLACK); s_fb.setCursor(8, 88);
    s_fb.print("True 8-bit Analog DAC (remote via S3)");
}

void draw_app_telemetry() {
    draw_chrome("TELEMETRY & BUS", "[A]Stream [B]I2CScan [C]Home");
    s_fb.setTextColor(TFT_WHITE, TFT_BLACK); s_fb.setCursor(8, 24);
    s_fb.printf("ESP-NOW Stream: %s", s_telem_stream ? "LIVE (1 Hz)" : "OFF");
    s_fb.setTextColor(TFT_GREEN, TFT_BLACK); s_fb.setCursor(8, 40);
    s_fb.printf("Bat:%dmV  Hat G36:%dmV", M5.Power.getBatteryVoltage(), s_hat_mv);
    s_fb.fillRoundRect(6, 56, 228, 56, 4, 0x0841);
    s_fb.setTextColor(TFT_CYAN, 0x0841); s_fb.setCursor(10, 62);
    s_fb.printf("Grove G32/G33 I2C (%d found):", s_i2c_count);
    s_fb.setTextColor(TFT_YELLOW, 0x0841); s_fb.setCursor(10, 78);
    if (s_i2c_count == 0) s_fb.print("Press [B] to scan Grove I2C");
    else for (int i = 0; i < s_i2c_count; ++i) s_fb.printf("0x%02X ", s_i2c_found[i]);
}

void draw_app_level_db() {
    draw_chrome(s_lvl_mode ? "dB SPL METER" : "SPIRIT LEVEL", "[A]Mode [B]ZeroPk [C]Home");
    if (s_lvl_mode == 0) {
        float ax = 0, ay = 0, az = 1; M5.Imu.getAccelData(&ax, &ay, &az);
        float pitch = atan2f(ax, az) * 57.2958f, roll = atan2f(ay, az) * 57.2958f;
        int cx = 120, cy = 66;
        s_fb.drawCircle(cx, cy, 36, 0x07FF);
        s_fb.drawFastHLine(cx - 40, cy, 80, 0x39E7);
        s_fb.drawFastVLine(cx, cy - 40, 80, 0x39E7);
        int bx = cx + constrain((int)(roll * 1.1f), -30, 30);
        int by = cy + constrain((int)(pitch * 1.1f), -30, 30);
        s_fb.fillCircle(bx, by, 7, (fabsf(pitch) < 2.0f && fabsf(roll) < 2.0f) ? TFT_GREEN : TFT_YELLOW);
        s_fb.setTextColor(TFT_WHITE, TFT_BLACK);
        s_fb.setCursor(8, 24); s_fb.printf("P:%+5.1f", pitch);
        s_fb.setCursor(8, 38); s_fb.printf("R:%+5.1f", roll);
    } else {
        s_fb.setTextSize(3); s_fb.setTextColor(s_cur_db > 75 ? TFT_RED : TFT_GREEN, TFT_BLACK);
        s_fb.setCursor(16, 28); s_fb.printf("%3d dB", s_cur_db);
        s_fb.setTextSize(1); s_fb.setTextColor(TFT_YELLOW, TFT_BLACK);
        s_fb.setCursor(150, 38); s_fb.printf("PEAK:%ddB", s_peak_db);
        int w = constrain((s_cur_db - 25) * 3, 0, 224);
        s_fb.fillRoundRect(8, 70, 224, 24, 4, 0x10A2);
        s_fb.fillRoundRect(8, 70, w, 24, 4, s_cur_db > 75 ? TFT_RED : (s_cur_db > 58 ? TFT_YELLOW : TFT_GREEN));
    }
}

void draw_app_motion() {
    draw_chrome(s_mot_mode ? "MOTION: GYRO" : "MOTION: ACCEL", "[A]Acc/Gyr [C]Home");
    s_fb.fillRoundRect(6, 22, 228, 90, 4, 0x0841);
    s_fb.drawFastHLine(10, 67, 220, 0x2104);
    for (int i = 1; i < 56; ++i) {
        int i0 = (s_mpos + i - 1) % 56, i1 = (s_mpos + i) % 56;
        int x0 = 10 + (i - 1) * 4, x1 = 10 + i * 4;
        s_fb.drawLine(x0, 67 - s_mx[i0], x1, 67 - s_mx[i1], TFT_RED);
        s_fb.drawLine(x0, 67 - s_my[i0], x1, 67 - s_my[i1], TFT_GREEN);
        s_fb.drawLine(x0, 67 - s_mz[i0], x1, 67 - s_mz[i1], TFT_CYAN);
    }
    s_fb.setTextColor(TFT_RED, 0x0841);   s_fb.setCursor(190, 26); s_fb.print("X");
    s_fb.setTextColor(TFT_GREEN, 0x0841); s_fb.setCursor(204, 26); s_fb.print("Y");
    s_fb.setTextColor(TFT_CYAN, 0x0841);  s_fb.setCursor(218, 26); s_fb.print("Z");
}

void draw_app_coin() {
    draw_chrome("SHAKE COIN TOSS", "[A]/Shake Flip [B]Clr [C]Home");
    int cx = 74, cy = 68, rx = 32;
    if (s_coin_flip > 0) {
        int ph = s_coin_flip % 6;
        rx = (ph == 0 || ph == 5) ? 30 : ((ph == 1 || ph == 4) ? 16 : 6);
    }
    int shown = (s_coin_flip > 0) ? (s_coin_flip & 1) : s_coin_res;
    uint16_t rim = shown ? 0xCE79 : 0xFEA0, face = shown ? 0x52AA : 0xB420;
    s_fb.fillRoundRect(cx - rx, cy - 32, rx * 2, 64, rx > 12 ? 14 : 3, rim);
    if (rx > 10) {
        s_fb.fillRoundRect(cx - rx + 4, cy - 28, (rx - 4) * 2, 56, rx > 14 ? 10 : 2, face);
        s_fb.setTextSize(3); s_fb.setTextColor(TFT_WHITE, face);
        s_fb.setCursor(cx - 8, cy - 11); s_fb.print(shown ? "T" : "H");
        s_fb.setTextSize(1);
    }
    s_fb.setTextSize(2);
    s_fb.setTextColor(s_coin_flip ? TFT_YELLOW : (s_coin_res ? TFT_CYAN : TFT_GREEN), TFT_BLACK);
    s_fb.setCursor(128, 32); s_fb.print(s_coin_flip ? "FLIP!" : (s_coin_res ? "TAILS" : "HEADS"));
    s_fb.setTextSize(1); s_fb.setTextColor(TFT_WHITE, TFT_BLACK);
    s_fb.setCursor(128, 66); s_fb.printf("Heads: %lu", (unsigned long)s_coin_h);
    s_fb.setCursor(128, 84); s_fb.printf("Tails: %lu", (unsigned long)s_coin_t);
}

void draw_app_stickcast() {
    draw_chrome("STICKCAST & FOB", "[A]FireFob [B]Act [C]Home");
    s_fb.fillRoundRect(6, 22, 228, 60, 5, 0x0841);
    if (s_hud.valid) {
        s_fb.setTextColor(0x07FF, 0x0841); s_fb.setCursor(12, 28); s_fb.printf("From %s:", s_hud.hub);
        s_fb.setTextColor(TFT_WHITE, 0x0841); s_fb.setCursor(12, 44); s_fb.printf("%.30s", s_hud.title);
        s_fb.setTextColor(TFT_GREEN, 0x0841); s_fb.setCursor(12, 62);
        s_fb.printf("Val1:%lu%%  Uptime:%lus", (unsigned long)s_hud.metric1, (unsigned long)s_hud.metric2);
    } else {
        s_fb.setTextColor(TFT_YELLOW, 0x0841); s_fb.setCursor(12, 34); s_fb.print("Waiting for StickS3 HUD Push...");
    }
    s_fb.fillRoundRect(6, 88, 228, 24, 4, 0x035F);
    s_fb.setTextColor(TFT_WHITE, 0x035F); s_fb.setCursor(12, 96);
    s_fb.printf("Fob [A]: %s", FOB_NAMES[s_fob_action]);
}

void draw_app_settings() {
    draw_chrome("SETTINGS & APPS", "[A]Toggle [B]Next [C]Home");
    const char* items[4] = {"Flip Rotation", "Brightness", "Buzzer Volume", "Web AppMgr & OTA"};
    for (int i = 0; i < 4; ++i) {
        int y = 24 + i * 22;
        uint16_t bg = (i == s_set_idx) ? 0x035F : 0x10A2;
        s_fb.fillRoundRect(6, y, 228, 19, 3, bg);
        s_fb.setTextColor(i == s_set_idx ? TFT_WHITE : 0xCE79, bg);
        s_fb.setCursor(10, y + 6); s_fb.print(items[i]);
        s_fb.setCursor(148, y + 6); s_fb.setTextColor(TFT_YELLOW, bg);
        if (i == 0) s_fb.printf("ROT %u", s_prefs.rotation);
        else if (i == 1) s_fb.printf("%3u", s_prefs.brightness);
        else if (i == 2) s_fb.print(s_prefs.volume == 0 ? "MUTE" : (s_prefs.volume < 120 ? "LOW" : "HIGH"));
        else s_fb.print(s_portal_on ? "192.168.4.1" : "OFF");
    }
}

void pump_dac_output() {
    if (!s_dac.enabled) return;
    if (s_dac.wave == 0) { dacWrite(s_dac.pin, static_cast<uint8_t>((s_dac.val * 255u) / 3300u)); return; }
    s_dac_phase = (s_dac_phase + 1) & 63u;
    uint8_t s = 128;
    if (s_dac.wave == 1) s = s_sine_lut[s_dac_phase];
    else if (s_dac.wave == 2) s = (s_dac_phase < 32) ? (s_dac_phase * 8) : ((63 - s_dac_phase) * 8);
    else if (s_dac.wave == 3) s = s_dac_phase * 4;
    else s = (s_dac_phase < 32) ? 255 : 0;
    dacWrite(s_dac.pin, s);
}

} // namespace

void setup() {
    Serial.begin(115200);
    auto cfg = M5.config();
    cfg.internal_imu = true; cfg.internal_rtc = true;
    cfg.internal_mic = true; cfg.internal_spk = true;
    M5.begin(cfg);

    s_fs_ok = LittleFS.begin(true);
    if (s_fs_ok) LittleFS.mkdir("/packs");

    load_prefs();
    M5.Display.setRotation(s_prefs.rotation);
    M5.Display.setBrightness(s_prefs.brightness);
    M5.Speaker.setVolume(s_prefs.volume);
    M5.Mic.end();

    s_fb.setColorDepth(16);
    s_fb.createSprite(240, 135);
    for (int i = 0; i < 64; ++i) s_sine_lut[i] = static_cast<uint8_t>(127.5f + 127.0f * sinf(6.2831853f * i / 64.0f));

    plus2_ir_init();
    Serial2.begin(115200, SERIAL_8N1, PLUS2_PIN_GROVE_RX, PLUS2_PIN_GROVE_TX);
    init_espnow();
    sl_send(SL_CMD_BEACON, 0, 0, "Plus2 OS v2.1 Online");
}

void loop() {
    M5.update();
    if (s_portal_on) s_web.handleClient();
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n' || c == '\r') {
            if (s_ser_line.length() > 0) {
                handle_serial_cmd(s_ser_line);
                s_ser_line = "";
            }
        } else if (s_ser_line.length() < 4096) {
            s_ser_line += c;
        }
    }
    pump_dac_output();

    uint32_t now = millis();
    if (M5.BtnPWR.wasHold()) {
        if (s_prefs.volume > 0) M5.Speaker.tone(600, 120);
        delay(140); M5.Power.powerOff();
    }
    if (M5.BtnPWR.wasClicked() && s_active_app != APP_LAUNCHER) {
        set_grove_i2c_mode(false);
        M5.Mic.end();
        s_tvbgone_run = false;
        s_active_app = APP_LAUNCHER;
    }

    // Background StickLink RX
    while (!s_portal_on) {
        sl_packet_t pkt{}; int8_t rssi = -60; bool got = false;
        portENTER_CRITICAL(&s_rx_mux);
        if (s_rx_tail != s_rx_head) {
            pkt = s_rx_queue[s_rx_tail]; rssi = s_rx_rssi_q[s_rx_tail];
            s_rx_tail = (s_rx_tail + 1) & 7; got = true;
        }
        portEXIT_CRITICAL(&s_rx_mux);
        if (!got) break;
        handle_incoming_pkt(pkt, "RF", rssi);
    }
    while (!s_grove_i2c_mode && Serial2.available() >= 2) {
        if (Serial2.peek() != (SL_MAGIC & 0xFF)) { Serial2.read(); continue; }
        if (Serial2.available() < static_cast<int>(sizeof(sl_packet_t))) break;
        sl_packet_t pkt{};
        Serial2.readBytes(reinterpret_cast<uint8_t*>(&pkt), sizeof(pkt));
        if (pkt.magic == SL_MAGIC && pkt.version == SL_VERSION) handle_incoming_pkt(pkt, "WIRE", 0);
    }

    if (!s_portal_on && (now - s_last_beacon_ms >= 3000)) { s_last_beacon_ms = now; sl_send(SL_CMD_BEACON, 0, 0, "Plus2 OS v2.1"); }
    if (!s_portal_on && (now - s_last_rtc_bcast >= 15000)) {
        s_last_rtc_bcast = now;
        uint32_t ep = plus2_rtc_get_epoch();
        if (ep > 1700000000u) sl_send(SL_CMD_TIME_SYNC, ep, 0, "BM8563 RTC");
    }

    if (s_sentry_armed && !s_sentry_tripped) {
        float ax = 0, ay = 0, az = 1; M5.Imu.getAccelData(&ax, &ay, &az);
        float g = sqrtf(ax * ax + ay * ay + az * az);
        if (g > s_prefs.sentry_g_thresh) {
            s_sentry_tripped = true; s_sentry_trips++;
            snprintf(s_sentry_reason, sizeof(s_sentry_reason), "MOTION %.2fg!", g);
            sl_send(SL_CMD_ALERT, (uint32_t)(g * 100), 0, s_sentry_reason);
            if (s_prefs.volume > 0) M5.Speaker.tone(1900, 180);
        }
    }

    if (s_telem_stream && !s_portal_on && (now - s_last_telem_ms >= 1000)) {
        s_last_telem_ms = now;
        float ax = 0, ay = 0, az = 1; M5.Imu.getAccelData(&ax, &ay, &az);
        int16_t p = (int16_t)(atan2f(ax, az) * 57.2958f), r = (int16_t)(atan2f(ay, az) * 57.2958f);
        int mv = M5.Power.getBatteryVoltage();
        char msg[32]; snprintf(msg, sizeof(msg), "P:%+d R:%+d %dmV", p, r, mv);
        sl_send(SL_CMD_TELEMETRY, ((uint32_t)s_cur_db << 16) | (uint16_t)mv, ((uint32_t)(uint16_t)p << 16) | (uint16_t)r, msg);
    }

    bool clickA = M5.BtnA.wasClicked(), holdA = M5.BtnA.wasHold(), clickB = M5.BtnB.wasClicked();

    if (s_active_app == APP_LAUNCHER) {
        if (clickB && s_vis_count > 0) s_menu_idx = (s_menu_idx + 1) % s_vis_count;
        if (clickA && s_vis_count > 0) s_active_app = s_vis_apps[s_menu_idx];
    } else if (s_active_app == APP_LINK) {
        if (clickA) {
            sl_send(SL_CMD_PING, 0, 0, "Plus2 Ping");
            uint32_t ep = plus2_rtc_get_epoch();
            if (ep > 1700000000u) sl_send(SL_CMD_TIME_SYNC, ep, 0, "RTC Sync");
            if (s_prefs.volume > 0) M5.Speaker.tone(1100, 40);
        }
        if (clickB) sl_send(SL_CMD_BEEP, 0, 0, "Beep S3!");
    } else if (s_active_app == APP_CLOCK) {
        if (clickA) { sl_send(SL_CMD_TIME_SYNC, plus2_rtc_get_epoch(), 0, "BM8563 Sync"); if (s_prefs.volume > 0) M5.Speaker.tone(1300, 45); }
        if (clickB) { if (!s_sw_running) { s_sw_running = true; s_sw_start_ms = now; } else { s_sw_acc_ms += (now - s_sw_start_ms); s_sw_running = false; } }
        if (holdA)  { s_sw_running = false; s_sw_acc_ms = 0; }
    } else if (s_active_app == APP_SENTRY) {
        if (clickA) {
            if (s_sentry_tripped) { s_sentry_tripped = false; snprintf(s_sentry_reason, 28, "Cleared & Armed"); }
            else { s_sentry_armed = !s_sentry_armed; snprintf(s_sentry_reason, 28, s_sentry_armed ? "Monitoring IMU" : "Disarmed"); }
        }
        if (clickB) { s_sentry_trips++; sl_send(SL_CMD_ALERT, 999, 0, "Manual Sentry Test!"); if (s_prefs.volume > 0) M5.Speaker.tone(1600, 80); }
    } else if (s_active_app == APP_IR) {
        if (clickB) s_ir_idx = (s_ir_idx + 1) % 12;
        if (clickA) {
            const auto& b = IR_BRANDS[s_ir_idx];
            if (b.proto == 0) plus2_ir_send_nec(b.addr, b.cmd);
            else if (b.proto == 1) plus2_ir_send_samsung(b.addr, b.cmd);
            else if (b.proto == 2) plus2_ir_send_sony12(b.cmd, b.addr);
            else { s_tvbgone_run = !s_tvbgone_run; s_tvbgone_step = 0; s_tvbgone_ms = 0; }
            if (s_prefs.volume > 0) M5.Speaker.tone(1000, 40);
        }
        if (s_tvbgone_run && (now - s_tvbgone_ms >= 200)) {
            s_tvbgone_ms = now;
            const auto& b = IR_BRANDS[s_tvbgone_step];
            if (b.proto == 0) plus2_ir_send_nec(b.addr, b.cmd);
            else if (b.proto == 1) plus2_ir_send_samsung(b.addr, b.cmd);
            else if (b.proto == 2) plus2_ir_send_sony12(b.cmd, b.addr);
            if (++s_tvbgone_step >= 11) s_tvbgone_run = false;
        }
    } else if (s_active_app == APP_RANGE) {
        if (s_range_mode == 0) {
            if (clickA) s_range_mode = 1;
            if (clickB) { s_ping_sent = 0; s_pong_rx = 0; memset(s_rssi_hist, 0, sizeof(s_rssi_hist)); }
            if (now - s_last_ping_ms >= 550) { s_last_ping_ms = now; s_ping_sent++; sl_send(SL_CMD_PING, s_ping_sent, 0, "RangePing"); }
        } else {
            if (clickA) { sl_send(SL_CMD_TEXT, 0, 0, CHAT_PRESETS[s_chat_preset]); push_chat_msg("Me", CHAT_PRESETS[s_chat_preset]); if (s_prefs.volume > 0) M5.Speaker.tone(1200, 40); }
            if (clickB) s_chat_preset = (s_chat_preset + 1) % 4;
            if (holdA)  s_range_mode = 0;
        }
    } else if (s_active_app == APP_DAC) {
        if (clickA) { s_dac.enabled = !s_dac.enabled; if (!s_dac.enabled) dacWrite(s_dac.pin, 0); }
        if (holdA)  { dacWrite(s_dac.pin, 0); s_dac.pin = (s_dac.pin == PLUS2_PIN_DAC1) ? PLUS2_PIN_DAC2 : PLUS2_PIN_DAC1; }
        if (clickB) { s_dac.wave = (s_dac.wave + 1) % 5; if (s_dac.wave == 0) s_dac.val = 1650; }
    } else if (s_active_app == APP_TELEMETRY) {
        s_hat_mv = analogReadMilliVolts(PLUS2_PIN_HAT_ADC);
        if (clickA) s_telem_stream = !s_telem_stream;
        if (clickB) scan_grove_i2c();
    } else if (s_active_app == APP_LEVEL_DB) {
        if (clickA) { s_lvl_mode = !s_lvl_mode; if (!s_lvl_mode) M5.Mic.end(); }
        if (clickB) s_peak_db = 30;
        if (s_lvl_mode == 1) { s_cur_db = sample_mic_db(); if (s_cur_db > s_peak_db) s_peak_db = s_cur_db; }
    } else if (s_active_app == APP_MOTION) {
        if (clickA) s_mot_mode = !s_mot_mode;
        float x = 0, y = 0, z = 0;
        if (s_mot_mode == 0) { M5.Imu.getAccelData(&x, &y, &z); x *= 18; y *= 18; z *= 18; }
        else { M5.Imu.getGyroData(&x, &y, &z); x *= 0.14f; y *= 0.14f; z *= 0.14f; }
        s_mx[s_mpos] = (int8_t)constrain((int)x, -38, 38);
        s_my[s_mpos] = (int8_t)constrain((int)y, -38, 38);
        s_mz[s_mpos] = (int8_t)constrain((int)z, -38, 38);
        s_mpos = (s_mpos + 1) % 56;
    } else if (s_active_app == APP_COIN) {
        float ax = 0, ay = 0, az = 1; M5.Imu.getAccelData(&ax, &ay, &az);
        bool shake = (ax*ax + ay*ay + az*az > 4.2f) && (now - s_coin_shake_ms >= 700);
        if (clickA || shake) {
            s_coin_shake_ms = now;
            s_coin_flip = 18;
            s_coin_res = (int)(esp_random() & 1u);
            if (s_prefs.volume > 0) M5.Speaker.tone(1200, 35);
        }
        if (clickB) { s_coin_h = 0; s_coin_t = 0; }
        if (s_coin_flip > 0 && --s_coin_flip == 0) {
            if (s_coin_res == 0) s_coin_h++; else s_coin_t++;
            if (s_prefs.volume > 0) M5.Speaker.tone(s_coin_res ? 980 : 1560, 75);
        }
    } else if (s_active_app == APP_STICKCAST) {
        if (clickB) s_fob_action = (s_fob_action + 1) % 3;
        if (clickA) {
            if (s_fob_action == 0) sl_send(SL_CMD_PING, 0, 0, "Fob Ping");
            else if (s_fob_action == 1) sl_send(SL_CMD_BEEP, 0, 0, "Fob Beep");
            else sl_send(SL_CMD_IR_NEC, 0x00, 0x45, "Fob IR");
            if (s_prefs.volume > 0) M5.Speaker.tone(1300, 35);
        }
    } else if (s_active_app == APP_SETTINGS) {
        if (clickB) s_set_idx = (s_set_idx + 1) % 4;
        if (clickA) {
            if (s_set_idx == 0) { s_prefs.rotation = (s_prefs.rotation == 1) ? 3 : 1; M5.Display.setRotation(s_prefs.rotation); save_prefs(); }
            else if (s_set_idx == 1) { s_prefs.brightness = (s_prefs.brightness < 120) ? 180 : ((s_prefs.brightness < 220) ? 240 : 80); M5.Display.setBrightness(s_prefs.brightness); save_prefs(); }
            else if (s_set_idx == 2) { s_prefs.volume = (s_prefs.volume == 0) ? 90 : ((s_prefs.volume < 140) ? 170 : 0); M5.Speaker.setVolume(s_prefs.volume); if (s_prefs.volume > 0) M5.Speaker.tone(1100, 40); save_prefs(); }
            else if (s_set_idx == 3) { if (s_portal_on) stop_web_portal(); else start_web_portal(); }
        }
    }

    s_fb.fillScreen(TFT_BLACK);
    switch (s_active_app) {
        case APP_LAUNCHER:  draw_launcher(); break;
        case APP_LINK:      draw_app_link(); break;
        case APP_CLOCK:     draw_app_clock(); break;
        case APP_SENTRY:    draw_app_sentry(); break;
        case APP_IR:        draw_app_ir(); break;
        case APP_RANGE:     draw_app_range(); break;
        case APP_DAC:       draw_app_dac(); break;
        case APP_TELEMETRY: draw_app_telemetry(); break;
        case APP_LEVEL_DB:  draw_app_level_db(); break;
        case APP_MOTION:    draw_app_motion(); break;
        case APP_COIN:      draw_app_coin(); break;
        case APP_STICKCAST: draw_app_stickcast(); break;
        case APP_SETTINGS:  draw_app_settings(); break;
        default:            draw_launcher(); break;
    }
    s_fb.pushSprite(0, 0);
    delay(s_dac.enabled ? 2 : 18);
}
