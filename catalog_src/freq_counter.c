#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static uint32_t  pin = 1; // G1..G8
static uint32_t  last_hz = 0;
static uint32_t  last_duty = 0;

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
    pin = 1; last_hz = 0; last_duty = 0;
    sys_log("freq_counter.wasm initialized (Hat2 G1-G8)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) pin = (pin % 8u) + 1u;

    last_hz = hw_freq_measure(pin, 60, &last_duty);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "FREQUENCY COUNTER", COL_CYAN, COL_SLATE);
    char pl[8] = "IN: G1";
    pl[5] = (char)('0' + pin);
    gfx_text(186, 4, pl, COL_YELLOW, COL_SLATE);

    gfx_round_rect(10, 22, 220, 50, 7, COL_SLATE);
    char fbuf[18];
    if (last_hz >= 10000u) {
        fmt_u32(fbuf, last_hz / 1000u);
        int l = 0; while (fbuf[l]) l++;
        fbuf[l++] = '.';
        fbuf[l++] = (char)('0' + ((last_hz / 100u) % 10u));
        fbuf[l++] = 'k'; fbuf[l++] = 'H'; fbuf[l++] = 'z'; fbuf[l] = 0;
    } else {
        fmt_u32(fbuf, last_hz);
        int l = 0; while (fbuf[l]) l++;
        fbuf[l++] = ' '; fbuf[l++] = 'H'; fbuf[l++] = 'z'; fbuf[l] = 0;
    }
    gfx_text_scaled(22, 34, fbuf, last_hz > 0 ? COL_GREEN : rgb565(130, 145, 165), COL_TRANSPARENT, 3);

    char dstr[20] = "DUTY CYCLE: ";
    fmt_u32(dstr + 12, last_duty);
    int l = 0; while (dstr[l]) l++;
    dstr[l++] = '%'; dstr[l] = 0;
    gfx_text(12, 80, dstr, COL_CYAN, COL_DARKBG);

    gfx_round_rect(12, 94, 216, 12, 4, COL_SLATE);
    int bw = (int)((last_duty * 212u) / 100u);
    if (bw > 2) gfx_round_rect(14, 96, bw, 8, 3, COL_YELLOW);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[B]Next Pin (G1-G8)  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
