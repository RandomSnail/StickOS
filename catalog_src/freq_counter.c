#include "../apps_demo/include/stickos_v1.h"

// Bench Frequency, Period, Duty & RPM Counter with Rolling Sparkline & Peak Hold
#define HIST_N 100

static uint16_t* fb = 0;
static uint32_t  pin = 1; // G1..G8
static uint32_t  last_hz = 0, peak_hz = 0, last_duty = 0;
static int       view_mode = 0; // 0=Hz + Period, 1=Motor/Fan RPM (Hz*60)
static int       gate_long = 0; // 0=60ms fast, 1=200ms high-res
static uint32_t  hist[HIST_N];
static int       hpos = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void reset_hist(void) {
    peak_hz = 0; hpos = 0;
    for (int i = 0; i < HIST_N; ++i) hist[i] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    pin = 1; last_hz = 0; last_duty = 0; view_mode = 0; gate_long = 0;
    reset_hist();
    sys_log("freq_counter.wasm initialized (Period/RPM + Sparkline + Gate)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        gate_long = !gate_long;
        reset_hist();
        audio_tone(1300, 25);
    } else if (inp & INPUT_KEY1_CLICK) {
        view_mode = 1 - view_mode;
        audio_tone(1050, 20);
    }
    if (inp & INPUT_KEY2_CLICK) {
        pin = (pin % 8u) + 1u;
        reset_hist();
    }

    last_hz = hw_freq_measure(pin, gate_long ? 180u : 60u, &last_duty);
    if (last_hz > peak_hz) peak_hz = last_hz;
    hist[hpos] = last_hz;
    hpos = (hpos + 1) % HIST_N;

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, view_mode ? "RPM TACHOMETER" : "FREQ COUNTER", COL_CYAN, COL_SLATE);
    gfx_text(118, 4, gate_long ? "180m" : "60ms", COL_MAGENTA, COL_SLATE);
    char pl[8] = "IN: G1"; pl[5] = (char)('0' + pin);
    gfx_text(186, 4, pl, COL_YELLOW, COL_SLATE);

    // Big main readout + right sparkline
    gfx_round_rect(6, 20, 126, 46, 6, COL_SLATE);
    char fbuf[18];
    if (view_mode == 1) {
        fmt_u32(fbuf, last_hz * 60u);
        int l = 0; while (fbuf[l]) l++;
        fbuf[l++] = 'R'; fbuf[l++] = 'P'; fbuf[l++] = 'M'; fbuf[l] = 0;
    } else if (last_hz >= 10000u) {
        fmt_u32(fbuf, last_hz / 1000u);
        int l = 0; while (fbuf[l]) l++;
        fbuf[l++] = '.'; fbuf[l++] = (char)('0' + ((last_hz / 100u) % 10u));
        fbuf[l++] = 'k'; fbuf[l++] = 'H'; fbuf[l++] = 'z'; fbuf[l] = 0;
    } else {
        fmt_u32(fbuf, last_hz);
        int l = 0; while (fbuf[l]) l++;
        fbuf[l++] = ' '; fbuf[l++] = 'H'; fbuf[l++] = 'z'; fbuf[l] = 0;
    }
    gfx_text_scaled(12, 32, fbuf, last_hz > 0 ? COL_GREEN : rgb565(130, 145, 165), COL_TRANSPARENT, 2);

    // Sparkline card
    gfx_round_rect(136, 20, 98, 46, 6, rgb565(8, 16, 26));
    uint32_t scale = peak_hz > 10u ? peak_hz : 100u;
    for (int i = 1; i < HIST_N && i < 94; ++i) {
        int i0 = (hpos + HIST_N - 94 + i - 1) % HIST_N;
        int i1 = (hpos + HIST_N - 94 + i) % HIST_N;
        int y0 = 62 - (int)((hist[i0] * 36u) / scale);
        int y1 = 62 - (int)((hist[i1] * 36u) / scale);
        gfx_line(138 + i - 1, y0, 138 + i, y1, COL_CYAN);
    }

    // Period & Peak row
    char pstr[18] = "PER: --";
    if (last_hz > 0) {
        uint32_t us = 1000000u / last_hz;
        pstr[0] = 'P'; pstr[1] = 'E'; pstr[2] = 'R'; pstr[3] = ':'; pstr[4] = ' ';
        fmt_u32(pstr + 5, us);
        int pl2 = 0; while (pstr[pl2]) pl2++; pstr[pl2++] = 'u'; pstr[pl2++] = 's'; pstr[pl2] = 0;
    }
    char pk_s[18] = "PK:"; fmt_u32(pk_s + 3, peak_hz);
    gfx_text(8, 72, pstr, COL_YELLOW, COL_DARKBG);
    gfx_text(136, 72, pk_s, COL_ORANGE, COL_DARKBG);

    // Duty bar
    char dstr[18] = "DUTY: "; fmt_u32(dstr + 6, last_duty);
    int dl = 0; while (dstr[dl]) dl++; dstr[dl++] = '%'; dstr[dl] = 0;
    gfx_text(8, 88, dstr, COL_CYAN, COL_DARKBG);
    gfx_round_rect(8, 100, 224, 12, 4, COL_SLATE);
    int bw = (int)((last_duty * 220u) / 100u);
    if (bw > 2) gfx_round_rect(10, 102, bw, 8, 3, COL_YELLOW);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Hz/RPM Hold[A]Gate [B]Pin", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
