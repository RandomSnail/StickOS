#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       started = 0;
static int       sel = 0;
static int       locked = 0;
static char      lock_mac[18] = "";
static char      lock_name[20] = "";
static uint32_t  last_beep_ms = 0;

static const char* TAG_LBL[6] = {"BLE ", "APPL", "TILE", "GOOG", "CHAM", "ESP "};
static const uint16_t TAG_COL[6] = {COL_WHITE, COL_ORANGE, COL_CYAN, COL_YELLOW, COL_MAGENTA, COL_GREEN};

static void fmt_int(char* out, int32_t v) {
    int p = 0;
    if (v < 0) { out[p++] = '-'; v = -v; }
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[p++] = t[n - 1 - i];
    out[p] = 0;
}

static int str_eq(const char* a, const char* b) {
    for (int i = 0; i < 18; ++i) {
        if (a[i] != b[i]) return 0;
        if (a[i] == 0) return 1;
    }
    return 1;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = net_ble_scan_start();
    sel = 0; locked = 0; last_beep_ms = 0;
    sys_log("ble_finder.wasm initialized (AirTag / Beacon Hot-Cold Tracker)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = net_ble_scan_start();

    char tmp_n[20], tmp_m[18]; uint32_t tmp_meta = 0;
    int32_t cnt = net_ble_get_dev(0, tmp_n, tmp_m, &tmp_meta);
    if (cnt > 16) cnt = 16;
    if (sel >= cnt && cnt > 0) sel = 0;

    uint32_t inp = input_poll();
    uint32_t now = sys_millis();

    if (inp & INPUT_KEY2_CLICK) {
        if (locked) locked = 0;
        else if (cnt > 0) sel = (sel + 1) % cnt;
    }
    if (inp & INPUT_KEY1_CLICK) {
        if (locked) {
            locked = 0;
        } else if (cnt > 0) {
            net_ble_get_dev((uint32_t)sel, lock_name, lock_mac, &tmp_meta);
            locked = 1;
            audio_tone(1400, 40);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, locked ? rgb565(135, 45, 20) : COL_SLATE);
    gfx_text(4, 4, locked ? "HOT/COLD TRACKER" : "BLE BEACON FINDER", COL_CYAN,
             locked ? rgb565(135, 45, 20) : COL_SLATE);
    char cb[12] = "DEV:"; fmt_int(cb + 4, cnt);
    gfx_text(184, 4, cb, COL_YELLOW, locked ? rgb565(135, 45, 20) : COL_SLATE);

    if (locked) {
        int8_t cur_rssi = -100;
        int found = 0;
        for (int i = 0; i < cnt; ++i) {
            char nm[20], mc[18]; uint32_t mt = 0;
            net_ble_get_dev((uint32_t)i, nm, mc, &mt);
            if (str_eq(mc, lock_mac)) {
                cur_rssi = (int8_t)(mt & 0xFFu);
                found = 1;
                break;
            }
        }

        // Proximity 0..100% from -95..-35 dBm
        int pct = ((int)cur_rssi + 95) * 100 / 60;
        if (pct < 0) pct = 0; if (pct > 100) pct = 100;
        uint16_t pcol = pct > 70 ? COL_RED : (pct > 40 ? COL_YELLOW : COL_CYAN);

        // Geiger-style proximity beep cadence!
        uint32_t beep_iv = (uint32_t)(1100 - pct * 9);
        if (found && (now - last_beep_ms) >= beep_iv) {
            last_beep_ms = now;
            audio_tone(700 + (uint32_t)pct * 12u, 25);
        }

        gfx_round_rect(8, 22, 224, 34, 5, COL_SLATE);
        gfx_text(14, 27, lock_name, COL_WHITE, COL_SLATE);
        gfx_text(14, 41, lock_mac, COL_CYAN, COL_SLATE);

        char rs[14]; fmt_int(rs, cur_rssi);
        int l = 0; while (rs[l]) l++;
        rs[l++] = 'd'; rs[l++] = 'B'; rs[l] = 0;
        gfx_text_scaled(16, 66, rs, pcol, COL_TRANSPARENT, 3);
        gfx_text_scaled(150, 74, pct > 70 ? "HOT!" : (pct > 40 ? "WARM" : "COLD"), pcol, COL_TRANSPARENT, 2);

        gfx_round_rect(8, 98, 224, 14, 4, COL_SLATE);
        int bw = (pct * 220) / 100;
        if (bw > 3) gfx_round_rect(10, 100, bw, 10, 3, pcol);
    } else if (cnt == 0) {
        gfx_round_rect(12, 34, 216, 54, 6, COL_SLATE);
        gfx_text(30, 56, "Scanning BLE advertisements...", COL_YELLOW, COL_SLATE);
    } else {
        int start = (sel >= 5) ? (sel - 4) : 0;
        for (int row = 0; row < 5 && (start + row) < cnt; ++row) {
            int i = start + row;
            char nm[20], mc[18]; uint32_t mt = 0;
            for (int k = 0; k < 20; ++k) nm[k] = 0;
            net_ble_get_dev((uint32_t)i, nm, mc, &mt);
            uint32_t tt = (mt >> 8) & 0xFFu;
            if (tt > 5) tt = 0;
            int8_t rssi = (int8_t)(mt & 0xFFu);

            int y = 21 + row * 18;
            int is_s = (i == sel);
            uint16_t bg = is_s ? rgb565(25, 80, 140) : COL_SLATE;
            gfx_round_rect(6, y, 228, 16, 3, bg);

            gfx_round_rect(9, y + 2, 30, 12, 2, rgb565(18, 28, 42));
            gfx_text(11, y + 4, TAG_LBL[tt], TAG_COL[tt], rgb565(18, 28, 42));
            gfx_text(44, y + 4, nm, is_s ? COL_WHITE : COL_CYAN, bg);

            char rs[10]; fmt_int(rs, rssi);
            gfx_text(196, y + 4, rs, rssi > -60 ? COL_GREEN : COL_YELLOW, bg);
        }
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, locked ? "[A]/[B] Unlock    Hold[B]Exit" : "[A]Track Target [B]Next Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
