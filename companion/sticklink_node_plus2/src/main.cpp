/**
 * StickOS Plus2 Companion OS v3.0 — Modular ESP-IDF v5.4.2 + WAMR (.wasm in 2 MB PSRAM)
 * Target: M5StickC Plus2 (K016-P2 / ESP32-PICO-V3-02, 8 MB Flash, 2 MB Quad PSRAM)
 *
 * Features:
 *   - Hot-swappable StickOS v1 `.wasm` cartridges in 2 MB PSRAM (zero flash wear)
 *   - Core 0 instant exit ([C] click or Hold [B]) & hard Kill-Chord ([A]+[B] 1.5s)
 *   - All 12 built-in Plus2 Companion OS apps (BM8563 RTC, True G25/26 DAC, IR 12+, Sentry, etc.)
 *   - Always-on StickLink v2 daemon (ESP-NOW Ch1 + Grove UART2 G33/G32, EXT_5V=OFF)
 *   - StickOS Studio WebSerial API (@INFO, @WASM_*, @APPS, @TIME, @PACK_*) & Wi-Fi OTA Portal
 */

#include "link_proto.h"
#include "plus2_hw.h"
#include "plus2_link.h"
#include "plus2_portal.h"
#include "plus2_serial.h"
#include "plus2_vfs.h"
#include "plus2_wasm.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include <M5Unified.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

using namespace plus2;

namespace {

M5Canvas s_fb(&M5.Display);

struct launcher_item_t {
    bool is_wasm;
    int  builtin_id;
    char id[32];
    char name[32];
};

std::vector<launcher_item_t> s_menu;
int      s_active_app  = APP_LAUNCHER;
int      s_menu_idx    = 0;
uint32_t s_toast_until = 0;
char     s_toast_msg[36]{};

// Periodic background timers
uint32_t s_last_beacon_ms = 0;
uint32_t s_last_rtc_bcast = 0;

// Built-in App State
bool     s_sw_running = false;
uint32_t s_sw_start_ms = 0, s_sw_acc_ms = 0;

bool     s_sentry_armed = false, s_sentry_tripped = false;
uint32_t s_sentry_trips = 0;
char     s_sentry_reason[28] = "Disarmed";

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

int      s_range_mode = 0, s_chat_preset = 0;
uint32_t s_last_ping_ms = 0;
const char* CHAT_PRESETS[4] = {"Plus2: OK!", "Plus2: Check In", "Plus2: Alert!", "Plus2: Sync RTC"};

bool     s_telem_stream = false;
uint32_t s_last_telem_ms = 0;
uint8_t  s_i2c_found[8]{};
int      s_i2c_count = 0, s_hat_mv = 0;

int      s_lvl_mode = 0, s_cur_db = 35, s_peak_db = 35;
int      s_mot_mode = 0;
int8_t   s_mx[56]{}, s_my[56]{}, s_mz[56]{};
int      s_mpos = 0;

int      s_coin_flip = 0, s_coin_res = 0;
uint32_t s_coin_h = 0, s_coin_t = 0, s_coin_shake_ms = 0;

int      s_fob_action = 0;
const char* FOB_NAMES[3] = {"Ping StickS3", "Trigger Beep", "IR Relay Test"};

int      s_set_idx = 0;
uint32_t s_chord_start_ms = 0;

void show_toast(const char* msg, uint32_t ms = 1600) {
    std::snprintf(s_toast_msg, sizeof(s_toast_msg), "%s", msg);
    s_toast_until = hw_millis() + ms;
}

void rebuild_launcher_menu() {
    s_menu.clear();
    // 1. Modular .wasm cartridges from /flash/apps/
    for (const auto& w : vfs_get_apps()) {
        launcher_item_t it{};
        it.is_wasm    = true;
        it.builtin_id = -1;
        std::snprintf(it.id,   sizeof(it.id),   "%s", w.id);
        std::snprintf(it.name, sizeof(it.name), "%s", w.name);
        s_menu.push_back(it);
    }
    // 2. Enabled built-in Plus2 native apps
    uint32_t mask = hw_app_mask_get();
    for (int i = 0; i < BUILTIN_APP_COUNT; ++i) {
        if (mask & (1u << i)) {
            launcher_item_t it{};
            it.is_wasm    = false;
            it.builtin_id = i;
            std::snprintf(it.name, sizeof(it.name), "%s", BUILTIN_APP_TITLES[i]);
            s_menu.push_back(it);
        }
    }
    if (s_menu.empty()) s_menu_idx = 0;
    else if (s_menu_idx >= static_cast<int>(s_menu.size())) s_menu_idx = 0;
}

void draw_chrome(const char* title, const char* footer) {
    auto dt = M5.Rtc.getDateTime();
    auto& lk = link_get_stats();
    s_fb.fillRect(0, 0, 240, 18, 0x0883);
    s_fb.setTextSize(1);
    s_fb.setTextColor(0x07FF, 0x0883);
    s_fb.setCursor(4, 5);
    s_fb.printf("%-15.15s", title);

    bool rtc_ok = (dt.time.hours >= 0 && dt.time.hours <= 23 &&
                   dt.time.minutes >= 0 && dt.time.minutes <= 59);
    s_fb.setTextColor(rtc_ok ? TFT_WHITE : TFT_DARKGREY, 0x0883);
    s_fb.setCursor(116, 5);
    if (rtc_ok) s_fb.printf("%02d:%02d", dt.time.hours, dt.time.minutes);
    else        s_fb.print("--:--");

    int bat = static_cast<int>(hw_battery_pct());
    s_fb.setTextColor(bat > 25 ? TFT_GREEN : TFT_RED, 0x0883);
    s_fb.setCursor(158, 5);
    s_fb.printf("%3d%%", bat);

    s_fb.setTextColor(portal_is_running() ? TFT_YELLOW : TFT_CYAN, 0x0883);
    s_fb.setCursor(198, 5);
    s_fb.print(portal_is_running() ? "AP" : (lk.rx_count ? lk.last_via : "--"));

    s_fb.fillRect(0, 119, 240, 16, 0x10A2);
    s_fb.setTextColor(TFT_WHITE, 0x10A2);
    s_fb.setCursor(4, 123);
    s_fb.print(footer);
}

void draw_launcher() {
    rebuild_launcher_menu();
    int total = static_cast<int>(s_menu.size());
    char hdr[20];
    std::snprintf(hdr, sizeof(hdr), "PLUS2 v3 (%d)", total);
    draw_chrome(hdr, "[A]Open [B]Next [C]Off(Hld)");

    int vis = 5;
    int scroll = (s_menu_idx >= vis) ? (s_menu_idx - vis + 1) : 0;
    for (int r = 0; r < vis && (scroll + r) < total; ++r) {
        int vi = scroll + r;
        const auto& it = s_menu[vi];
        int y = 22 + r * 19;
        bool sel = (vi == s_menu_idx);
        uint16_t bg = sel ? 0x035F : 0x0841;
        s_fb.fillRoundRect(5, y, 224, 17, 3, bg);
        if (it.is_wasm) {
            s_fb.fillRoundRect(8, y + 2, 22, 13, 2, sel ? 0x07FF : 0x0410);
            s_fb.setTextColor(sel ? TFT_BLACK : 0x07FF, sel ? 0x07FF : 0x0410);
            s_fb.setCursor(11, y + 5);
            s_fb.print("WSM");
            s_fb.setTextColor(sel ? TFT_WHITE : 0xCE79, bg);
            s_fb.setCursor(35, y + 5);
            s_fb.printf("%.26s", it.name);
        } else {
            s_fb.setTextColor(sel ? TFT_WHITE : 0xCE79, bg);
            s_fb.setCursor(11, y + 5);
            s_fb.printf("%d. %.26s", vi + 1, it.name);
        }
    }
    if (total > vis) {
        int th = (vis * 94) / total;
        if (th < 10) th = 10;
        int ty = 22 + (scroll * (94 - th)) / (total - vis);
        s_fb.fillRect(233, 22, 3, 94, 0x2104);
        s_fb.fillRoundRect(232, ty, 5, th, 2, 0x07FF);
    }

    if (hw_millis() < s_toast_until) {
        s_fb.fillRoundRect(16, 50, 208, 28, 5, 0xA800);
        s_fb.setTextColor(TFT_WHITE, 0xA800);
        s_fb.setCursor(26, 60);
        s_fb.print(s_toast_msg);
    }
}

void draw_app_link() {
    auto& lk = link_get_stats();
    draw_chrome("STICKLINK v2", "[A]Ping+RTC [B]Beep [C]Home");
    s_fb.setTextColor(TFT_WHITE, TFT_BLACK);
    s_fb.setCursor(8, 26); s_fb.printf("Node : %s", hw_prefs().node_name);
    s_fb.setCursor(8, 42); s_fb.printf("Hub  : %-18s", lk.last_hub);
    s_fb.setTextColor(TFT_GREEN, TFT_BLACK);
    s_fb.setCursor(8, 58); s_fb.printf("Link : %-5s RX:%lu TX:%lu", lk.last_via,
                                       (unsigned long)lk.rx_count, (unsigned long)lk.tx_count);
    s_fb.fillRoundRect(6, 76, 228, 36, 4, 0x10A2);
    s_fb.setTextColor(TFT_YELLOW, 0x10A2); s_fb.setCursor(12, 82); s_fb.print("Last Event:");
    s_fb.setTextColor(TFT_WHITE, 0x10A2);  s_fb.setCursor(12, 96); s_fb.printf("%.34s", lk.last_cmd);
}

void draw_app_clock() {
    draw_chrome("BM8563 RTC", "[A]SyncS3 [B]StpWtch [C]Home");
    auto dt = M5.Rtc.getDateTime();
    bool ok = (dt.time.hours >= 0 && dt.time.hours <= 23 && dt.date.year >= 2024);
    s_fb.setTextColor(0x07FF, TFT_BLACK); s_fb.setTextSize(3);
    s_fb.setCursor(22, 26);
    if (ok) s_fb.printf("%02d:%02d:%02d", dt.time.hours, dt.time.minutes, dt.time.seconds);
    else    s_fb.print("--:--:--");
    s_fb.setTextSize(1); s_fb.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    s_fb.setCursor(22, 56);
    if (ok) s_fb.printf("%04d-%02d-%02d  Ep:%lu", dt.date.year, dt.date.month, dt.date.date, (unsigned long)hw_rtc_get_epoch());
    else    s_fb.print("Sync via Studio or Plus2-Setup AP");
    uint32_t sw = s_sw_acc_ms + (s_sw_running ? (hw_millis() - s_sw_start_ms) : 0);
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
    s_fb.printf("Shock > %.2fg  |  Alerts: %lu", hw_prefs().sentry_g_thresh, (unsigned long)s_sentry_trips);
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
    auto& lk = link_get_stats();
    draw_chrome(s_range_mode ? "ESPNOW PAGER" : "RF RANGE TEST",
                s_range_mode ? "[A]Send [B]Preset [C]Home" : "[A]Mode [B]Reset [C]Home");
    if (s_range_mode == 0) {
        uint32_t pct = lk.ping_sent ? ((lk.pong_rx * 100u) / lk.ping_sent) : 0;
        s_fb.setTextColor(TFT_WHITE, TFT_BLACK); s_fb.setCursor(8, 24);
        s_fb.printf("TX:%lu RX:%lu OK:%lu%% RSSI:%d", (unsigned long)lk.ping_sent,
                    (unsigned long)lk.pong_rx, (unsigned long)pct, (int)lk.last_rssi);
        s_fb.fillRoundRect(6, 40, 228, 72, 4, 0x0841);
        for (int i = 0; i < 36; ++i) {
            int r = lk.rssi_hist[(lk.rssi_pos + i) % 36];
            int h = (r == 0) ? 2 : (r + 100);
            if (h < 2) h = 2;
            if (h > 64) h = 64;
            s_fb.fillRect(12 + i * 6, 108 - h, 4, h, h > 42 ? TFT_GREEN : (h > 24 ? TFT_YELLOW : TFT_RED));
        }
    } else {
        s_fb.fillRoundRect(6, 22, 228, 64, 4, 0x0841);
        for (int i = 0; i < 3; ++i) {
            s_fb.setTextColor(i == 2 ? TFT_GREEN : TFT_WHITE, 0x0841);
            s_fb.setCursor(10, 28 + i * 19); s_fb.print(lk.chat_inbox[i]);
        }
        s_fb.fillRoundRect(6, 92, 228, 22, 4, 0x035F);
        s_fb.setTextColor(TFT_YELLOW, 0x035F); s_fb.setCursor(10, 99);
        s_fb.printf("TX: %s", CHAT_PRESETS[s_chat_preset]);
    }
}

void draw_app_dac() {
    static const char* WNAMES[5] = {"DC REF", "SINE  ", "TRIANG", "SAWTTH", "SQUARE"};
    auto& dac = hw_dac_state();
    draw_chrome("TRUE DAC G25/26", "[A]On/Off [B]Wave [C]Home");
    uint16_t bg = dac.enabled ? 0x0360 : 0x10A2;
    s_fb.fillRoundRect(6, 22, 228, 36, 4, bg);
    s_fb.setTextSize(2); s_fb.setTextColor(TFT_WHITE, bg); s_fb.setCursor(12, 32);
    if (dac.wave == 0) s_fb.printf("G%u DC %lu mV", dac.pin, (unsigned long)dac.val);
    else s_fb.printf("G%u %s", dac.pin, WNAMES[dac.wave]);
    s_fb.setTextSize(1);
    s_fb.setTextColor(TFT_CYAN, TFT_BLACK); s_fb.setCursor(8, 68);
    s_fb.printf("Status: %s  |  Hold [A]: G25/G26", dac.enabled ? "ACTIVE" : "OFF");
    s_fb.setTextColor(TFT_LIGHTGREY, TFT_BLACK); s_fb.setCursor(8, 88);
    s_fb.print("True 8-bit Analog DAC (remote via S3)");
}

void draw_app_telemetry() {
    draw_chrome("TELEMETRY & BUS", "[A]Stream [B]I2CScan [C]Home");
    s_fb.setTextColor(TFT_WHITE, TFT_BLACK); s_fb.setCursor(8, 24);
    s_fb.printf("ESP-NOW Stream: %s", s_telem_stream ? "LIVE (1 Hz)" : "OFF");
    s_fb.setTextColor(TFT_GREEN, TFT_BLACK); s_fb.setCursor(8, 40);
    s_fb.printf("Bat:%ldmV  Hat G36:%dmV", (long)hw_battery_mv(), s_hat_mv);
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
        float pitch = std::atan2f(ax, az) * 57.2958f, roll = std::atan2f(ay, az) * 57.2958f;
        int cx = 120, cy = 66;
        s_fb.drawCircle(cx, cy, 36, 0x07FF);
        s_fb.drawFastHLine(cx - 40, cy, 80, 0x39E7);
        s_fb.drawFastVLine(cx, cy - 40, 80, 0x39E7);
        int dx = static_cast<int>(roll * 1.1f), dy = static_cast<int>(pitch * 1.1f);
        if (dx < -30) dx = -30; if (dx > 30) dx = 30;
        if (dy < -30) dy = -30; if (dy > 30) dy = 30;
        s_fb.fillCircle(cx + dx, cy + dy, 7, (std::fabsf(pitch) < 2.0f && std::fabsf(roll) < 2.0f) ? TFT_GREEN : TFT_YELLOW);
        s_fb.setTextColor(TFT_WHITE, TFT_BLACK);
        s_fb.setCursor(8, 24); s_fb.printf("P:%+5.1f", pitch);
        s_fb.setCursor(8, 38); s_fb.printf("R:%+5.1f", roll);
    } else {
        s_fb.setTextSize(3); s_fb.setTextColor(s_cur_db > 75 ? TFT_RED : TFT_GREEN, TFT_BLACK);
        s_fb.setCursor(16, 28); s_fb.printf("%3d dB", s_cur_db);
        s_fb.setTextSize(1); s_fb.setTextColor(TFT_YELLOW, TFT_BLACK);
        s_fb.setCursor(150, 38); s_fb.printf("PEAK:%ddB", s_peak_db);
        int w = (s_cur_db - 25) * 3;
        if (w < 0) w = 0; if (w > 224) w = 224;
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
    const auto& hud = link_get_hud();
    draw_chrome("STICKCAST & FOB", "[A]FireFob [B]Act [C]Home");
    s_fb.fillRoundRect(6, 22, 228, 60, 5, 0x0841);
    if (hud.valid) {
        s_fb.setTextColor(0x07FF, 0x0841); s_fb.setCursor(12, 28); s_fb.printf("From %s:", hud.hub);
        s_fb.setTextColor(TFT_WHITE, 0x0841); s_fb.setCursor(12, 44); s_fb.printf("%.30s", hud.title);
        s_fb.setTextColor(TFT_GREEN, 0x0841); s_fb.setCursor(12, 62);
        s_fb.printf("Val1:%lu%%  Uptime:%lus", (unsigned long)hud.metric1, (unsigned long)hud.metric2);
    } else {
        s_fb.setTextColor(TFT_YELLOW, 0x0841); s_fb.setCursor(12, 34); s_fb.print("Waiting for StickS3 HUD Push...");
    }
    s_fb.fillRoundRect(6, 88, 228, 24, 4, 0x035F);
    s_fb.setTextColor(TFT_WHITE, 0x035F); s_fb.setCursor(12, 96);
    s_fb.printf("Fob [A]: %s", FOB_NAMES[s_fob_action]);
}

void draw_app_settings() {
    auto& pr = hw_prefs();
    auto ws  = wasm_get_status();
    draw_chrome("SETTINGS & APPS", "[A]Toggle [B]Next [C]Home");
    const char* items[4] = {"Flip Rotation", "Brightness", "Buzzer Volume", "Web AppMgr & OTA"};
    for (int i = 0; i < 4; ++i) {
        int y = 22 + i * 21;
        uint16_t bg = (i == s_set_idx) ? 0x035F : 0x10A2;
        s_fb.fillRoundRect(6, y, 228, 18, 3, bg);
        s_fb.setTextColor(i == s_set_idx ? TFT_WHITE : 0xCE79, bg);
        s_fb.setCursor(10, y + 5); s_fb.print(items[i]);
        s_fb.setCursor(146, y + 5); s_fb.setTextColor(TFT_YELLOW, bg);
        if (i == 0) s_fb.printf("ROT %u", pr.rotation);
        else if (i == 1) s_fb.printf("%3u", pr.brightness);
        else if (i == 2) s_fb.print(pr.volume == 0 ? "MUTE" : (pr.volume < 120 ? "LOW" : "HIGH"));
        else s_fb.print(portal_is_running() ? "192.168.4.1" : "OFF");
    }
    s_fb.setTextColor(TFT_CYAN, TFT_BLACK);
    s_fb.setCursor(8, 108);
    s_fb.printf("PSRAM: %lu/%lu KB | Wasm: %u",
                (unsigned long)(ws.psram_free / 1024), (unsigned long)(ws.psram_total / 1024),
                (unsigned)vfs_get_apps().size());
}

} // namespace

extern "C" void app_main() {
    hw_init();
    vfs_init();
    link_init();
    wasm_system_init();
    serial_init();

    s_fb.setColorDepth(16);
    s_fb.createSprite(240, 135);
    link_send(SL_CMD_BEACON, 0, 0, "Plus2 OS v3.0 WAMR");

    while (true) {
        M5.update();
        serial_poll(&s_active_app);
        hw_dac_pump();
        link_poll(s_active_app == APP_RANGE && s_range_mode == 0);

        uint32_t now = hw_millis();

        // Hold [PWR/C] -> clean power off
        if (M5.BtnPWR.wasHold()) {
            wasm_stop_active();
            hw_tone(600, 120);
            vTaskDelay(pdMS_TO_TICKS(150));
            M5.Power.powerOff();
        }

        // Background StickLink beacon (3s) & BM8563 RTC time broadcast (15s)
        if (!link_is_paused() && (now - s_last_beacon_ms >= 3000)) {
            s_last_beacon_ms = now;
            link_send(SL_CMD_BEACON, 0, 0, "Plus2 OS v3.0");
        }
        if (!link_is_paused() && (now - s_last_rtc_bcast >= 15000)) {
            s_last_rtc_bcast = now;
            uint32_t ep = hw_rtc_get_epoch();
            if (ep > 1700000000u) link_send(SL_CMD_TIME_SYNC, ep, 0, "BM8563 RTC");
        }

        // Background Motion Tripwire Sentry
        if (s_sentry_armed && !s_sentry_tripped) {
            float ax = 0, ay = 0, az = 1; M5.Imu.getAccelData(&ax, &ay, &az);
            float g = std::sqrtf(ax * ax + ay * ay + az * az);
            if (g > hw_prefs().sentry_g_thresh) {
                s_sentry_tripped = true; s_sentry_trips++;
                std::snprintf(s_sentry_reason, sizeof(s_sentry_reason), "MOTION %.2fg!", g);
                link_send(SL_CMD_ALERT, static_cast<uint32_t>(g * 100), 0, s_sentry_reason);
                hw_tone(1900, 180);
            }
        }

        // Background Telemetry Streamer (1 Hz)
        if (s_telem_stream && !link_is_paused() && (now - s_last_telem_ms >= 1000)) {
            s_last_telem_ms = now;
            float ax = 0, ay = 0, az = 1; M5.Imu.getAccelData(&ax, &ay, &az);
            int16_t p = static_cast<int16_t>(std::atan2f(ax, az) * 57.2958f);
            int16_t r = static_cast<int16_t>(std::atan2f(ay, az) * 57.2958f);
            int mv = static_cast<int>(hw_battery_mv());
            char msg[32]; std::snprintf(msg, sizeof(msg), "P:%+d R:%+d %dmV", p, r, mv);
            link_send(SL_CMD_TELEMETRY,
                      (static_cast<uint32_t>(s_cur_db) << 16) | static_cast<uint16_t>(mv),
                      (static_cast<uint32_t>(static_cast<uint16_t>(p)) << 16) | static_cast<uint16_t>(r), msg);
        }

        // --- Active .wasm Cartridge Mode (Core 1 owns display DMA) ---
        if (wasm_is_running()) {
            // Core 0 Kill-Chord: hold [A] + [B] for 1.5s -> wasm_runtime_terminate()
            if (M5.BtnA.isPressed() && M5.BtnB.isPressed()) {
                if (s_chord_start_ms == 0) s_chord_start_ms = now;
                else if (now - s_chord_start_ms >= 1500) {
                    wasm_kill_active();
                    s_chord_start_ms = 0;
                    hw_tone(500, 100);
                    show_toast("KILLED BY CHORD!", 1800);
                }
            } else {
                s_chord_start_ms = 0;
            }

            // Clean Exit: click [PWR/C] OR hold [B] (StickS3 muscle memory)
            if (M5.BtnPWR.wasClicked() || M5.BtnB.wasHold()) {
                wasm_stop_active();
                hw_tone(900, 30);
                s_active_app = APP_LAUNCHER;
            } else {
                uint32_t down = (M5.BtnA.isPressed() ? INPUT_KEY1_DOWN : 0u) |
                                (M5.BtnB.isPressed() ? INPUT_KEY2_DOWN : 0u);
                uint32_t ev   = (M5.BtnA.wasClicked() ? INPUT_KEY1_CLICK : 0u) |
                                (M5.BtnB.wasClicked() ? INPUT_KEY2_CLICK : 0u) |
                                (M5.BtnA.wasHold()    ? INPUT_KEY1_LONG  : 0u);
                wasm_update_input(down, ev);

                float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
                M5.Imu.getAccelData(&ax, &ay, &az);
                M5.Imu.getGyroData(&gx, &gy, &gz);
                wasm_update_imu(ax, ay, az, gx, gy, gz);
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        if (wasm_consume_kill_event()) {
            show_toast("APP TERMINATED!", 1600);
            s_active_app = APP_LAUNCHER;
        }

        // Click [PWR/C] -> Return Home from any built-in app
        if (M5.BtnPWR.wasClicked() && s_active_app != APP_LAUNCHER) {
            hw_grove_set_i2c_mode(false);
            hw_mic_stop();
            s_tvbgone_run = false;
            s_active_app = APP_LAUNCHER;
        }

        bool clickA = M5.BtnA.wasClicked();
        bool holdA  = M5.BtnA.wasHold();
        bool clickB = M5.BtnB.wasClicked();

        if (s_active_app == APP_LAUNCHER) {
            rebuild_launcher_menu();
            int total = static_cast<int>(s_menu.size());
            if (clickB && total > 0) s_menu_idx = (s_menu_idx + 1) % total;
            if (clickA && total > 0) {
                const auto& it = s_menu[s_menu_idx];
                if (it.is_wasm) {
                    const auto* wa = vfs_find_app(it.id);
                    if (wa && !wasm_launch_vfs(wa->id, wa->name, wa->wasm_path)) {
                        show_toast("WASM LOAD FAILED!", 1800);
                        hw_tone(400, 120);
                    }
                } else {
                    s_active_app = it.builtin_id;
                }
            }
        } else if (s_active_app == APP_LINK) {
            if (clickA) {
                link_send(SL_CMD_PING, 0, 0, "Plus2 Ping");
                uint32_t ep = hw_rtc_get_epoch();
                if (ep > 1700000000u) link_send(SL_CMD_TIME_SYNC, ep, 0, "RTC Sync");
                hw_tone(1100, 40);
            }
            if (clickB) link_send(SL_CMD_BEEP, 0, 0, "Beep S3!");
        } else if (s_active_app == APP_CLOCK) {
            if (clickA) { link_send(SL_CMD_TIME_SYNC, hw_rtc_get_epoch(), 0, "BM8563 Sync"); hw_tone(1300, 45); }
            if (clickB) { if (!s_sw_running) { s_sw_running = true; s_sw_start_ms = now; } else { s_sw_acc_ms += (now - s_sw_start_ms); s_sw_running = false; } }
            if (holdA)  { s_sw_running = false; s_sw_acc_ms = 0; }
        } else if (s_active_app == APP_SENTRY) {
            if (clickA) {
                if (s_sentry_tripped) { s_sentry_tripped = false; std::snprintf(s_sentry_reason, 28, "Cleared & Armed"); }
                else { s_sentry_armed = !s_sentry_armed; std::snprintf(s_sentry_reason, 28, s_sentry_armed ? "Monitoring IMU" : "Disarmed"); }
            }
            if (clickB) { s_sentry_trips++; link_send(SL_CMD_ALERT, 999, 0, "Manual Sentry Test!"); hw_tone(1600, 80); }
        } else if (s_active_app == APP_IR) {
            if (clickB) s_ir_idx = (s_ir_idx + 1) % 12;
            if (clickA) {
                const auto& b = IR_BRANDS[s_ir_idx];
                if (b.proto == 0) hw_ir_send_nec(b.addr, b.cmd);
                else if (b.proto == 1) hw_ir_send_samsung(b.addr, b.cmd);
                else if (b.proto == 2) hw_ir_send_sony12(b.cmd, b.addr);
                else { s_tvbgone_run = !s_tvbgone_run; s_tvbgone_step = 0; s_tvbgone_ms = 0; }
                hw_tone(1000, 40);
            }
            if (s_tvbgone_run && (now - s_tvbgone_ms >= 200)) {
                s_tvbgone_ms = now;
                const auto& b = IR_BRANDS[s_tvbgone_step];
                if (b.proto == 0) hw_ir_send_nec(b.addr, b.cmd);
                else if (b.proto == 1) hw_ir_send_samsung(b.addr, b.cmd);
                else if (b.proto == 2) hw_ir_send_sony12(b.cmd, b.addr);
                if (++s_tvbgone_step >= 11) s_tvbgone_run = false;
            }
        } else if (s_active_app == APP_RANGE) {
            if (s_range_mode == 0) {
                if (clickA) s_range_mode = 1;
                if (clickB) link_reset_range_stats();
                if (now - s_last_ping_ms >= 550) { s_last_ping_ms = now; link_send(SL_CMD_PING, link_get_stats().ping_sent + 1, 0, "RangePing"); }
            } else {
                if (clickA) { link_send(SL_CMD_TEXT, 0, 0, CHAT_PRESETS[s_chat_preset]); link_push_chat("Me", CHAT_PRESETS[s_chat_preset]); hw_tone(1200, 40); }
                if (clickB) s_chat_preset = (s_chat_preset + 1) % 4;
                if (holdA)  s_range_mode = 0;
            }
        } else if (s_active_app == APP_DAC) {
            auto& dac = hw_dac_state();
            if (clickA) hw_dac_set(dac.pin, dac.wave, dac.val, !dac.enabled);
            if (holdA)  hw_dac_set((dac.pin == PLUS2_PIN_DAC1) ? PLUS2_PIN_DAC2 : PLUS2_PIN_DAC1, dac.wave, dac.val, dac.enabled);
            if (clickB) { uint8_t nw = (dac.wave + 1) % 5; hw_dac_set(dac.pin, nw, (nw == 0) ? 1650 : 100, dac.enabled); }
        } else if (s_active_app == APP_TELEMETRY) {
            s_hat_mv = hw_hat_adc_mv();
            if (clickA) s_telem_stream = !s_telem_stream;
            if (clickB) s_i2c_count = hw_grove_i2c_scan(s_i2c_found, 8);
        } else if (s_active_app == APP_LEVEL_DB) {
            if (clickA) { s_lvl_mode = !s_lvl_mode; if (!s_lvl_mode) hw_mic_stop(); }
            if (clickB) s_peak_db = 30;
            if (s_lvl_mode == 1) { s_cur_db = hw_mic_sample_db(); if (s_cur_db > s_peak_db) s_peak_db = s_cur_db; }
        } else if (s_active_app == APP_MOTION) {
            if (clickA) s_mot_mode = !s_mot_mode;
            float x = 0, y = 0, z = 0;
            if (s_mot_mode == 0) { M5.Imu.getAccelData(&x, &y, &z); x *= 18; y *= 18; z *= 18; }
            else { M5.Imu.getGyroData(&x, &y, &z); x *= 0.14f; y *= 0.14f; z *= 0.14f; }
            auto cl = [](float v) -> int8_t { int i = static_cast<int>(v); return static_cast<int8_t>(i < -38 ? -38 : (i > 38 ? 38 : i)); };
            s_mx[s_mpos] = cl(x); s_my[s_mpos] = cl(y); s_mz[s_mpos] = cl(z);
            s_mpos = (s_mpos + 1) % 56;
        } else if (s_active_app == APP_COIN) {
            float ax = 0, ay = 0, az = 1; M5.Imu.getAccelData(&ax, &ay, &az);
            bool shake = (ax * ax + ay * ay + az * az > 4.2f) && (now - s_coin_shake_ms >= 700);
            if (clickA || shake) {
                s_coin_shake_ms = now;
                s_coin_flip = 18;
                s_coin_res = static_cast<int>(esp_random() & 1u);
                hw_tone(1200, 35);
            }
            if (clickB) { s_coin_h = 0; s_coin_t = 0; }
            if (s_coin_flip > 0 && --s_coin_flip == 0) {
                if (s_coin_res == 0) s_coin_h++; else s_coin_t++;
                hw_tone(s_coin_res ? 980 : 1560, 75);
            }
        } else if (s_active_app == APP_STICKCAST) {
            if (clickB) s_fob_action = (s_fob_action + 1) % 3;
            if (clickA) {
                if (s_fob_action == 0) link_send(SL_CMD_PING, 0, 0, "Fob Ping");
                else if (s_fob_action == 1) link_send(SL_CMD_BEEP, 0, 0, "Fob Beep");
                else link_send(SL_CMD_IR_NEC, 0x00, 0x45, "Fob IR");
                hw_tone(1300, 35);
            }
        } else if (s_active_app == APP_SETTINGS) {
            auto& pr = hw_prefs();
            if (clickB) s_set_idx = (s_set_idx + 1) % 4;
            if (clickA) {
                if (s_set_idx == 0) { pr.rotation = (pr.rotation == 1) ? 3 : 1; M5.Display.setRotation(pr.rotation); hw_prefs_save(); }
                else if (s_set_idx == 1) { pr.brightness = (pr.brightness < 120) ? 180 : ((pr.brightness < 220) ? 240 : 80); M5.Display.setBrightness(pr.brightness); hw_prefs_save(); }
                else if (s_set_idx == 2) { pr.volume = (pr.volume == 0) ? 90 : ((pr.volume < 140) ? 170 : 0); M5.Speaker.setVolume(pr.volume); hw_tone(1100, 40); hw_prefs_save(); }
                else if (s_set_idx == 3) { if (portal_is_running()) portal_stop(); else portal_start(); }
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
        vTaskDelay(pdMS_TO_TICKS(hw_dac_state().enabled ? 2 : 18));
    }
}
