#include "../apps_demo/include/stickos_v1.h"

#define SCOPE_N 200

static uint16_t* fb = 0;
static uint16_t  samples[SCOPE_N];
static uint32_t  pin = 1; // G1..G8
static int       tb_idx = 0; // 0=Fast(0us), 1=Med(50us), 2=Slow(250us)
static int       frozen = 0;

static const uint32_t TB_US[3]  = {0, 50, 250};
static const char*    TB_LBL[3] = {"FAST", "50us", "250u"};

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
    pin = 1; tb_idx = 0; frozen = 0;
    for (int i = 0; i < SCOPE_N; ++i) samples[i] = 0;
    sys_log("pocket_scope.wasm initialized (Hat2 ADC1 G1-G8)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) pin = (pin % 8u) + 1u;
    if (inp & INPUT_KEY1_LONG)  tb_idx = (tb_idx + 1) % 3;
    else if (inp & INPUT_KEY1_CLICK) frozen = !frozen;

    if (!frozen) {
        hw_adc_burst(pin, samples, SCOPE_N, TB_US[tb_idx]);
    }

    uint32_t vmin = 3300, vmax = 0;
    for (int i = 0; i < SCOPE_N; ++i) {
        if (samples[i] < vmin) vmin = samples[i];
        if (samples[i] > vmax) vmax = samples[i];
    }
    uint32_t vpp = vmax > vmin ? (vmax - vmin) : 0;

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    char hdr[16] = "SCOPE ADC G1";
    hdr[11] = (char)('0' + pin);
    gfx_text(4, 4, hdr, COL_CYAN, COL_SLATE);
    gfx_text(104, 4, TB_LBL[tb_idx], COL_YELLOW, COL_SLATE);
    gfx_text(168, 4, frozen ? "HOLD  " : "RUN   ", frozen ? COL_ORANGE : COL_GREEN, COL_SLATE);

    // Scope grid (200x76 at x=20, y=22)
    gfx_rect(20, 22, 200, 76, rgb565(8, 16, 26));
    for (int gy = 22; gy <= 98; gy += 19) gfx_rect(20, gy, 200, 1, rgb565(25, 42, 62));
    for (int gx = 20; gx <= 220; gx += 40) gfx_rect(gx, 22, 1, 76, rgb565(25, 42, 62));

    gfx_text(2, 22, "3V", rgb565(130, 150, 170), COL_BLACK);
    gfx_text(2, 56, "1V", rgb565(130, 150, 170), COL_BLACK);
    gfx_text(2, 90, "0V", rgb565(130, 150, 170), COL_BLACK);

    int prev_y = 97 - (int)((samples[0] * 74u) / 3100u);
    if (prev_y < 23) prev_y = 23; if (prev_y > 97) prev_y = 97;
    for (int x = 1; x < SCOPE_N; ++x) {
        int y = 97 - (int)((samples[x] * 74u) / 3100u);
        if (y < 23) y = 23; if (y > 97) y = 97;
        gfx_line(20 + x - 1, prev_y, 20 + x, y, COL_GREEN);
        prev_y = y;
    }

    char smin[8], smax[8], spp[8];
    fmt_v(smin, vmin); fmt_v(smax, vmax); fmt_v(spp, vpp);
    gfx_text(8,   104, "MIN:", rgb565(150, 175, 200), COL_BLACK); gfx_text(32,  104, smin, COL_CYAN, COL_BLACK);
    gfx_text(86,  104, "MAX:", rgb565(150, 175, 200), COL_BLACK); gfx_text(110, 104, smax, COL_YELLOW, COL_BLACK);
    gfx_text(164, 104, "Vpp:", rgb565(150, 175, 200), COL_BLACK); gfx_text(188, 104, spp, COL_GREEN, COL_BLACK);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Hold Hold[A]Rate [B]Pin Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
