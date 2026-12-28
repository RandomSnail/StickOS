#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;

#define NUM_SSIDS 4
static const char* SSID_PRESETS[NUM_SSIDS] = {
    "StickOS-Share",
    "Lab-Transfer",
    "Field-Drop",
    "M5-Files"
};

static int active_ssid = 0;
static int sel_ssid = 0;
static int ap_ok = 0;
static int has_sd = 0;
static uint32_t ap_start_ms = 0;
static uint32_t last_reqs = 0;
static uint32_t last_sample_ms = 0;
static uint32_t cur_rate = 0;

#define HIST_N 18
static uint8_t hit_hist[HIST_N];
static int hist_pos = 0;

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char* put_u32(char* p, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) *p++ = t[n - 1 - i];
    *p = 0;
    return p;
}

static char* put_2d(char* p, uint32_t v) {
    *p++ = (char)('0' + ((v / 10u) % 10u));
    *p++ = (char)('0' + (v % 10u));
    *p = 0;
    return p;
}

static void start_ap(int idx) {
    net_stop();
    ap_ok = net_ap_share_start(SSID_PRESETS[idx]);
    active_ssid = idx;
    sel_ssid = idx;
    ap_start_ms = sys_millis();
    last_reqs = net_ap_share_reqs();
    cur_rate = 0;
    for (int i = 0; i < HIST_N; ++i) hit_hist[i] = 0;
    audio_tone(ap_ok ? 1100 : 320, 35);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    has_sd = vfs_has_sd();
    active_ssid = 0;
    sel_ssid = 0;
    hist_pos = 0;
    last_sample_ms = sys_millis();
    for (int i = 0; i < HIST_N; ++i) hit_hist[i] = 0;
    start_ap(0);
    sys_log("wifi_share_ap.wasm v2 started (http://192.168.4.1/)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        sel_ssid = (sel_ssid + 1) % NUM_SSIDS;
        audio_tone(820, 15);
    }
    if (inp & INPUT_KEY1_CLICK) {
        if (!ap_ok || sel_ssid != active_ssid) {
            start_ap(sel_ssid);
        } else {
            has_sd = vfs_has_sd();
            audio_tone(960, 15);
        }
    }
    if (inp & INPUT_KEY1_LONG) {
        if (ap_ok) {
            net_stop();
            ap_ok = 0;
            cur_rate = 0;
            audio_tone(420, 45);
        } else {
            start_ap(sel_ssid);
        }
    }

    uint32_t reqs = ap_ok ? net_ap_share_reqs() : last_reqs;
    if (now - last_sample_ms >= 1000u) {
        last_sample_ms = now;
        uint32_t delta = (reqs >= last_reqs) ? (reqs - last_reqs) : 0u;
        last_reqs = reqs;
        cur_rate = delta;
        hit_hist[hist_pos] = (uint8_t)(delta > 20u ? 20u : delta);
        hist_pos = (hist_pos + 1) % HIST_N;
        if (delta > 0u) audio_tone(1420, 14);
        has_sd = vfs_has_sd();
    }

    int32_t bat = sys_battery_pct();
    if (bat < 0) bat = 0;
    if (bat > 100) bat = 100;

    uint16_t hdr_bg = ap_ok ? rgb565(18, 92, 48) : rgb565(90, 35, 35);
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, hdr_bg);
    gfx_text(4, 4, "WIFI SHARE AP", COL_WHITE, hdr_bg);
    gfx_text(112, 4, has_sd ? "SD+FL" : "FLASH", has_sd ? COL_CYAN : COL_YELLOW, hdr_bg);

    char bbuf[12];
    char* bp = put_str(bbuf, "B:");
    bp = put_u32(bp, (uint32_t)bat);
    *bp++ = '%'; *bp = 0;
    gfx_text(196, 4, bbuf, bat < 20 ? COL_RED : COL_WHITE, hdr_bg);

    // Main SSID & Endpoint Card
    uint16_t card_bg = COL_SLATE;
    gfx_round_rect(8, 20, 224, 56, 6, card_bg);

    int pending = (sel_ssid != active_ssid) || !ap_ok;
    char top_lbl[28];
    char* tp = put_str(top_lbl, pending ? "SELECT SSID (" : "OPEN WI-FI (");
    *tp++ = (char)('1' + sel_ssid);
    *tp++ = '/';
    *tp++ = (char)('0' + NUM_SSIDS);
    put_str(tp, "):");
    gfx_text(14, 24, top_lbl, pending ? COL_ORANGE : rgb565(155, 185, 210), card_bg);

    // Uptime MM:SS
    if (ap_ok) {
        uint32_t up_s = (now - ap_start_ms) / 1000u;
        char ubuf[12];
        char* up = put_str(ubuf, "UP ");
        up = put_2d(up, (up_s / 60u) % 100u);
        *up++ = ':';
        put_2d(up, up_s % 60u);
        gfx_text(176, 24, ubuf, COL_GREEN, card_bg);
    } else {
        gfx_text(182, 24, "PAUSED", COL_RED, card_bg);
    }

    gfx_text_scaled(14, 36, SSID_PRESETS[sel_ssid], pending ? COL_ORANGE : COL_YELLOW, COL_TRANSPARENT, 2);

    if (pending) {
        gfx_text(14, 62, "Press [A] to apply SSID", COL_YELLOW, card_bg);
    } else {
        gfx_text(14, 62, "http://192.168.4.1/", COL_CYAN, card_bg);
        gfx_text(184, 62, cur_rate > 0 ? "ACTIVE" : "READY ", cur_rate > 0 ? COL_GREEN : COL_WHITE, card_bg);
    }

    // Bottom telemetry + 18-bar HTTP traffic sparkline
    uint16_t stat_bg = rgb565(12, 18, 28);
    gfx_round_rect(8, 80, 224, 34, 4, stat_bg);

    char rb[22];
    put_u32(put_str(rb, "HITS: "), reqs);
    gfx_text(14, 85, rb, COL_GREEN, stat_bg);

    char rt[22];
    char* rp = put_str(rt, "RATE: ");
    rp = put_u32(rp, cur_rate);
    put_str(rp, "/s");
    gfx_text(14, 99, rt, cur_rate > 0 ? COL_YELLOW : rgb565(140, 160, 180), stat_bg);

    // Mini activity bar chart (18 bars x 5px = 90px)
    int bx0 = 132;
    gfx_line(bx0, 108, bx0 + HIST_N * 5, 108, rgb565(40, 56, 74));
    for (int i = 0; i < HIST_N; ++i) {
        int idx = (hist_pos + i) % HIST_N;
        int h = hit_hist[idx];
        if (h > 22) h = 22;
        if (h > 0) {
            uint16_t col = (h >= 6) ? COL_YELLOW : COL_GREEN;
            gfx_rect(bx0 + i * 5, 108 - h, 4, h, col);
        } else {
            gfx_rect(bx0 + i * 5, 107, 4, 1, rgb565(28, 42, 58));
        }
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Apply Hld[A]On/Of [B]SSID Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
