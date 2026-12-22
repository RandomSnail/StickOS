#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int32_t   ap_cnt = 0;
static int       sel = 0;
static int       view_mode = 0; // 0 = AP List, 1 = Channel 1..13 Congestion Graph
static char      ssids[16][24];
static uint32_t  metas[16];
static uint8_t   ch_cnt[14];
static char      msg[36] = "[A]Rescan  [B]Next  Hold[A]Graph";

static void fmt_int(char* out, int32_t v) {
    int p = 0;
    if (v < 0) { out[p++] = '-'; v = -v; }
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[p++] = t[n - 1 - i];
    out[p] = 0;
}

static void do_scan(void) {
    gfx_rect(0, 102, STICKOS_FB_W, 16, COL_DARKBG);
    gfx_text(6, 106, "Scanning 2.4GHz Wi-Fi...", COL_YELLOW, COL_DARKBG);
    gfx_present();

    ap_cnt = net_wifi_scan(16);
    if (ap_cnt > 16) ap_cnt = 16;
    for (int i = 0; i < 14; ++i) ch_cnt[i] = 0;
    for (int i = 0; i < ap_cnt; ++i) {
        for (int k = 0; k < 24; ++k) ssids[i][k] = 0;
        metas[i] = 0;
        net_wifi_get_ap((uint32_t)i, ssids[i], &metas[i]);
        uint32_t ch = (metas[i] >> 16) & 0xFFu;
        if (ch >= 1 && ch <= 13) ch_cnt[ch]++;
    }
    if (sel >= ap_cnt) sel = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    sel = 0; view_mode = 0; ap_cnt = 0;
    do_scan();
    sys_log("wifi_survey.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        view_mode = 1 - view_mode;
    } else if (inp & INPUT_KEY1_CLICK) {
        do_scan();
    }
    if (inp & INPUT_KEY2_CLICK) {
        if (view_mode == 0 && ap_cnt > 0) sel = (sel + 1) % ap_cnt;
        else view_mode = 1 - view_mode;
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, view_mode ? "WIFI CHANNELS 1-13" : "WIFI SURVEY 2.4G", COL_CYAN, COL_SLATE);
    char cnts[12] = "AP:"; fmt_int(cnts + 3, ap_cnt);
    gfx_text(192, 4, cnts, COL_YELLOW, COL_SLATE);

    if (view_mode == 1) {
        // Channel 1..13 congestion bars
        gfx_round_rect(6, 20, 228, 82, 5, COL_BLACK);
        for (int ch = 1; ch <= 13; ++ch) {
            int x = 10 + (ch - 1) * 17;
            int h = ch_cnt[ch] * 14;
            if (h > 64) h = 64;
            if (h < 3) h = 3;
            uint16_t c = ch_cnt[ch] >= 4 ? COL_RED : (ch_cnt[ch] >= 2 ? COL_YELLOW : COL_GREEN);
            gfx_round_rect(x, 86 - h, 12, h, 2, c);
            char cl[3];
            if (ch >= 10) { cl[0] = '1'; cl[1] = (char)('0' + (ch - 10)); cl[2] = 0; }
            else          { cl[0] = (char)('0' + ch); cl[1] = 0; }
            gfx_text(x + 2, 90, cl, COL_WHITE, COL_BLACK);
        }
        gfx_text(8, 106, "Pick lowest green bar (1, 6, 11)", COL_GREEN, COL_DARKBG);
    } else if (ap_cnt == 0) {
        gfx_round_rect(12, 34, 216, 52, 6, COL_SLATE);
        gfx_text(34, 54, "No 2.4GHz APs found. [A]Scan", COL_YELLOW, COL_SLATE);
    } else {
        int start = (sel >= 5) ? (sel - 4) : 0;
        for (int row = 0; row < 5 && (start + row) < ap_cnt; ++row) {
            int i = start + row;
            int y = 20 + row * 17;
            int is_s = (i == sel);
            uint16_t bg = is_s ? rgb565(25, 80, 140) : COL_SLATE;
            gfx_round_rect(6, y, 228, 15, 3, bg);

            uint32_t ch   = (metas[i] >> 16) & 0xFFu;
            uint32_t auth = (metas[i] >> 8) & 0xFFu;
            int8_t   rssi = (int8_t)(metas[i] & 0xFFu);

            char nm[17];
            for (int k = 0; k < 16; ++k) nm[k] = ssids[i][k] ? ssids[i][k] : ' ';
            nm[16] = 0;
            gfx_text(10, y + 4, nm, is_s ? COL_WHITE : COL_CYAN, bg);

            char rs[14];
            fmt_int(rs, rssi);
            uint16_t rc = rssi > -60 ? COL_GREEN : (rssi > -75 ? COL_YELLOW : COL_ORANGE);
            gfx_text(122, y + 4, rs, rc, bg);

            char cs[8] = "C"; fmt_int(cs + 1, (int32_t)ch);
            gfx_text(162, y + 4, cs, COL_WHITE, bg);
            gfx_text(194, y + 4, auth == 0 ? "OPEN" : "WPA ", auth == 0 ? COL_RED : COL_GREEN, bg);
        }
        gfx_text(6, 106, msg, COL_YELLOW, COL_DARKBG);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Scan Hold[A]Graph [B]Next", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
