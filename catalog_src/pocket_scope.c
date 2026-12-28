#include "../apps_demo/include/stickos_v1.h"

// Triggered Pocket Oscilloscope: Rising-Edge Trigger Lock + 5 Timebases + Freq Est + Vavg/Vpp
#define RAW_N   256
#define VIEW_N  200

static uint16_t* fb = 0;
static uint16_t  samples[RAW_N];
static uint32_t  pin = 1;    // G1..G8 (Hat2 on S3, G36 on Plus2)
static int       tb_idx = 1; // 0=FAST, 1=20us, 2=50us, 3=200us, 4=1ms
static int       trig_on = 1;
static int       frozen = 0;

static const uint32_t TB_US[5]  = {0, 20, 50, 200, 1000};
static const char*    TB_LBL[5] = {"FAST", "20us", "50us", "200u", "1ms "};

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void fmt_v(char* out, uint32_t mv) {
    out[0] = (char)('0' + (mv / 1000u) % 10u);
    out[1] = '.';
    out[2] = (char)('0' + (mv / 100u) % 10u);
    out[3] = (char)('0' + (mv / 10u) % 10u);
    out[4] = 'V';
    out[5] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    pin = 1; tb_idx = 1; trig_on = 1; frozen = 0;
    for (int i = 0; i < RAW_N; ++i) samples[i] = 0;
    sys_log("pocket_scope.wasm initialized (rising-edge trigger + 5 timebases)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        if (frozen) trig_on = !trig_on;
        else pin = (pin % 8u) + 1u;
    }
    if (inp & INPUT_KEY1_LONG) {
        tb_idx = (tb_idx + 1) % 5;
        audio_tone(1200, 20);
    } else if (inp & INPUT_KEY1_CLICK) {
        frozen = !frozen;
        audio_tone(frozen ? 700 : 1400, 25);
    }

    if (!frozen) {
        hw_adc_burst(pin, samples, RAW_N, TB_US[tb_idx]);
    }

    uint32_t vmin = 3300, vmax = 0, sum = 0;
    for (int i = 0; i < RAW_N; ++i) {
        uint32_t s = samples[i];
        if (s < vmin) vmin = s;
        if (s > vmax) vmax = s;
        sum += s;
    }
    uint32_t vavg = sum / RAW_N;
    uint32_t vpp  = vmax > vmin ? (vmax - vmin) : 0;
    uint32_t mid  = (vmin + vmax) / 2u;

    // Rising-edge software trigger search in first (RAW_N - VIEW_N) samples
    int start = 0;
    int triggered = 0;
    if (trig_on && vpp > 120u) {
        for (int i = 1; i < (RAW_N - VIEW_N); ++i) {
            if (samples[i - 1] < mid && samples[i] >= mid) {
                start = i; triggered = 1; break;
            }
        }
    }

    // Estimate signal frequency from rising crossings across full capture
    uint32_t est_hz = 0;
    if (vpp > 150u) {
        int first_e = -1, last_e = -1, edges = 0;
        for (int i = 1; i < RAW_N; ++i) {
            if (samples[i - 1] < mid && samples[i] >= mid) {
                if (first_e < 0) first_e = i;
                last_e = i;
                edges++;
            }
        }
        if (edges >= 2 && last_e > first_e) {
            uint32_t dt_us = (TB_US[tb_idx] ? TB_US[tb_idx] : 15u);
            uint32_t span_us = (uint32_t)(last_e - first_e) * dt_us;
            if (span_us > 0) est_hz = ((uint32_t)(edges - 1) * 1000000u) / span_us;
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    char hdr[14] = "SCOPE G1";
    hdr[7] = (char)('0' + pin);
    gfx_text(4, 4, hdr, COL_CYAN, COL_SLATE);
    gfx_text(62, 4, TB_LBL[tb_idx], COL_YELLOW, COL_SLATE);
    gfx_text(98, 4, triggered ? "TRIG" : (trig_on ? "AUTO" : "FREE"), triggered ? COL_GREEN : COL_ORANGE, COL_SLATE);

    if (est_hz > 0) {
        char hz_s[14]; fmt_u32(hz_s, est_hz);
        int hl = 0; while (hz_s[hl]) hl++; hz_s[hl++] = 'H'; hz_s[hl++] = 'z'; hz_s[hl] = 0;
        gfx_text(136, 4, hz_s, COL_MAGENTA, COL_SLATE);
    }
    gfx_text(204, 4, frozen ? "HOLD" : "RUN ", frozen ? COL_ORANGE : COL_GREEN, COL_SLATE);

    // Scope graticule (200x76 at x=22, y=20)
    gfx_rect(22, 20, VIEW_N, 76, rgb565(8, 16, 26));
    for (int gy = 20; gy <= 96; gy += 19) gfx_rect(22, gy, VIEW_N, 1, rgb565(24, 40, 58));
    for (int gx = 22; gx <= 222; gx += 40) gfx_rect(gx, 20, 1, 76, rgb565(24, 40, 58));

    // Trigger level dashed line
    if (trig_on && vpp > 120u) {
        int ty = 95 - (int)((mid * 74u) / 3300u);
        if (ty >= 21 && ty <= 95) {
            for (int gx = 24; gx < 220; gx += 8) gfx_rect(gx, ty, 4, 1, rgb565(130, 80, 20));
        }
    }

    gfx_text(2, 20, "3V", rgb565(130, 150, 170), COL_BLACK);
    gfx_text(2, 54, "1V", rgb565(130, 150, 170), COL_BLACK);
    gfx_text(2, 88, "0V", rgb565(130, 150, 170), COL_BLACK);

    int prev_y = 95 - (int)((samples[start] * 74u) / 3300u);
    if (prev_y < 21) prev_y = 21; if (prev_y > 95) prev_y = 95;
    for (int x = 1; x < VIEW_N; ++x) {
        int y = 95 - (int)((samples[start + x] * 74u) / 3300u);
        if (y < 21) y = 21; if (y > 95) y = 95;
        gfx_line(22 + x - 1, prev_y, 22 + x, y, COL_GREEN);
        prev_y = y;
    }

    char smax[8], spp[8], savg[8];
    fmt_v(smax, vmax); fmt_v(spp, vpp); fmt_v(savg, vavg);
    gfx_text(4,   102, "PK:",  rgb565(150, 175, 200), COL_BLACK); gfx_text(22,  102, smax, COL_YELLOW, COL_BLACK);
    gfx_text(82,  102, "AVG:", rgb565(150, 175, 200), COL_BLACK); gfx_text(106, 102, savg, COL_CYAN, COL_BLACK);
    gfx_text(162, 102, "Vpp:", rgb565(150, 175, 200), COL_BLACK); gfx_text(186, 102, spp,  COL_GREEN, COL_BLACK);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, frozen ? "[A]Run Hold[A]Rate [B]Trig" : "[A]Hold Hold[A]Rate [B]Pin", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
