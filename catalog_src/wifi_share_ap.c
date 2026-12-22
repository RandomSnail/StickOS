#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       ap_ok = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    ap_ok = net_ap_share_start("StickOS-Share");
    sys_log("wifi_share_ap.wasm started (http://192.168.4.1/)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();
    if ((inp & INPUT_KEY1_CLICK) && !ap_ok) {
        ap_ok = net_ap_share_start("StickOS-Share");
    }

    uint32_t reqs = net_ap_share_reqs();

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, ap_ok ? rgb565(20, 95, 50) : COL_SLATE);
    gfx_text(4, 4, "WIFI FILE SHARE AP", COL_WHITE, ap_ok ? rgb565(20, 95, 50) : COL_SLATE);
    gfx_text(178, 4, ap_ok ? "LIVE  " : "OFF   ", COL_YELLOW, ap_ok ? rgb565(20, 95, 50) : COL_SLATE);

    gfx_round_rect(10, 22, 220, 62, 6, COL_SLATE);
    gfx_text(18, 28, "JOIN OPEN WI-FI:", rgb565(150, 175, 200), COL_SLATE);
    gfx_text_scaled(18, 40, "StickOS-Share", COL_YELLOW, COL_TRANSPARENT, 2);
    gfx_text(18, 64, "Open: http://192.168.4.1/", COL_CYAN, COL_SLATE);

    char rb[28] = "HTTP Page Hits: ";
    fmt_u32(rb + 16, reqs);
    gfx_text(14, 96, rb, COL_GREEN, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "Serves /sd & /flash  Hold[B]Stop", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
