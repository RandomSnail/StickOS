#include "../apps_demo/include/stickos_v1.h"

// Precision Voltmeter + Min/Max Peak Hold + Rolling Sparkline + LiPo 1S Checker
#define HIST_N 108

static uint16_t* fb = 0;
static uint32_t  pin = 1;
static int       mode = 0; // 0=1:1 (0-3.3V), 1=10:1 (0-33V), 2=LiPo 1S Cell (via 2:1 div)
static int       cont_mode = 1;
static uint32_t  last_beep_ms = 0;
static uint32_t  vmin_mv = 99999, vmax_mv = 0;
static uint16_t  hist[HIST_N];
static int       hpos = 0;

static const char* MODE_LBL[3] = {"1:1 3.3V", "10:1 33V", "LiPo 1S "};

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void fmt_volt(char* out, uint32_t mv) {
    int p = 0;
    uint32_t w = mv / 1000u;
    uint32_t f = (mv % 1000u) / 10u;
    if (w >= 10u) out[p++] = (char)('0' + (w / 10u) % 10u);
    out[p++] = (char)('0' + (w % 10u));
    out[p++] = '.';
    out[p++] = (char)('0' + (f / 10u) % 10u);
    out[p++] = (char)('0' + (f % 10u));
    out[p++] = 'V';
    out[p] = 0;
}

static void reset_peaks(void) {
    vmin_mv = 99999; vmax_mv = 0;
    for (int i = 0; i < HIST_N; ++i) hist[i] = 0;
    hpos = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    pin = 1; mode = 0; cont_mode = 1; last_beep_ms = 0;
    reset_peaks();
    sys_log("volt_probe.wasm initialized (Min/Max + Sparkline + LiPo 1S)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        reset_peaks();
        cont_mode = !cont_mode;
        audio_tone(1000, 30);
    } else if (inp & INPUT_KEY1_CLICK) {
        mode = (mode + 1) % 3;
        reset_peaks();
        audio_tone(1250, 25);
    }
    if (inp & INPUT_KEY2_CLICK) {
        pin = (pin % 8u) + 1u;
        reset_peaks();
    }

    int32_t raw_mv = hw_adc_mv(pin);
    if (raw_mv < 0) raw_mv = 0;
    uint32_t disp_mv = (mode == 1) ? ((uint32_t)raw_mv * 10u) :
                       ((mode == 2) ? ((uint32_t)raw_mv * 2u) : (uint32_t)raw_mv);

    if (disp_mv < vmin_mv) vmin_mv = disp_mv;
    if (disp_mv > vmax_mv) vmax_mv = disp_mv;
    hist[hpos] = (uint16_t)(raw_mv > 3300 ? 3300 : raw_mv);
    hpos = (hpos + 1) % HIST_N;

    int is_short = (cont_mode && mode == 0 && raw_mv < 180);
    if (is_short && (now - last_beep_ms) >= 180u) {
        last_beep_ms = now;
        audio_tone(2200, 45);
    }

    uint16_t hbg = is_short ? rgb565(20, 110, 45) : COL_SLATE;
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, hbg);
    char hdr[16] = "VOLT PROBE G1";
    hdr[12] = (char)('0' + pin);
    gfx_text(4, 4, hdr, COL_CYAN, hbg);
    gfx_text(168, 4, MODE_LBL[mode], COL_YELLOW, hbg);

    // Big voltage card
    gfx_round_rect(8, 20, 114, 48, 6, COL_SLATE);
    char vs[12]; fmt_volt(vs, disp_mv);
    gfx_text_scaled(16, 30, vs, is_short ? COL_GREEN : COL_YELLOW, COL_TRANSPARENT, 3);

    // Right rolling sparkline
    gfx_round_rect(126, 20, 108, 48, 6, rgb565(8, 16, 26));
    for (int i = 1; i < HIST_N; ++i) {
        int i0 = (hpos + i - 1) % HIST_N;
        int i1 = (hpos + i) % HIST_N;
        int y0 = 64 - (int)((hist[i0] * 40u) / 3300u);
        int y1 = 64 - (int)((hist[i1] * 40u) / 3300u);
        gfx_line(126 + i - 1, y0, 126 + i, y1, COL_CYAN);
    }

    // Min / Max / LiPo health row
    char smin[10], smax[10];
    fmt_volt(smin, vmin_mv < 99999 ? vmin_mv : disp_mv);
    fmt_volt(smax, vmax_mv);
    gfx_round_rect(8, 73, 226, 20, 4, COL_SLATE);
    gfx_text(14, 79, "MIN:", rgb565(150, 175, 200), COL_SLATE); gfx_text(40, 79, smin, COL_CYAN, COL_SLATE);
    gfx_text(102, 79, "MAX:", rgb565(150, 175, 200), COL_SLATE); gfx_text(128, 79, smax, COL_ORANGE, COL_SLATE);
    if (mode == 2) {
        int pct = (disp_mv > 3200u) ? (int)(((disp_mv - 3200u) * 100u) / 1000u) : 0;
        if (pct > 100) pct = 100;
        char ps[8]; fmt_u32(ps, (uint32_t)pct);
        int pl = 0; while (ps[pl]) pl++; ps[pl++] = '%'; ps[pl] = 0;
        gfx_text(192, 79, ps, pct > 25 ? COL_GREEN : COL_RED, COL_SLATE);
    }

    gfx_text(8, 100, is_short ? "CONTINUITY: SHORT (<0.18V GND!)" :
             (mode == 2 ? "LiPo 1S via 2:1 Divider (3.2-4.2V)" :
             (cont_mode ? "Continuity Beep: ARMED (<0.18V)" : "Continuity Beep: MUTED")),
             is_short ? COL_GREEN : rgb565(160, 185, 205), COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Range Hold[A]Clr/Beep [B]Pin", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
