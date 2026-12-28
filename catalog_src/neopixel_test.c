#include "../apps_demo/include/stickos_v1.h"

// Pro WS2812/SK6812 NeoPixel Strip Controller: 9 FX + Brightness + LED Count + Pin Select
#define MAX_LEDS 32

static uint16_t* fb = 0;
static uint8_t   rgb[MAX_LEDS * 3];
static int       pat = 0;
static int       bri_idx = 2; // 0=25%, 1=50%, 2=75%, 3=100%
static int       cnt_idx = 1; // 0=8, 1=16, 2=24, 3=32
static uint32_t  pin = 1;     // G1..G8
static uint32_t  frame = 0;

static const uint8_t BRI_SCALE[4] = {64, 128, 192, 255};
static const char*   BRI_LBL[4]   = {"25%", "50%", "75%", "100"};
static const int     LED_CNTS[4]  = {8, 16, 24, 32};

static const char* PAT_NAMES[9] = {
    "RAINBOW WAVE", "CYBER COMET ", "THEATER CHAS",
    "FIRE FLICKER", "POLICE FLASH", "DEAD PX: RED",
    "DEAD PX: GRN", "DEAD PX: BLU", "ALL WHITE   "
};

static void hsv_wheel(uint8_t pos, uint8_t* r, uint8_t* g, uint8_t* b) {
    if (pos < 85)       { *r = (uint8_t)(255 - pos * 3); *g = (uint8_t)(pos * 3); *b = 0; }
    else if (pos < 170) { pos -= 85; *r = 0; *g = (uint8_t)(255 - pos * 3); *b = (uint8_t)(pos * 3); }
    else                { pos -= 170; *r = (uint8_t)(pos * 3); *g = 0; *b = (uint8_t)(255 - pos * 3); }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    pat = 0; bri_idx = 2; cnt_idx = 1; pin = 1; frame = 0;
    sys_log("neopixel_test.wasm initialized (9 FX + brightness + LED count)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    frame++;
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        cnt_idx = (cnt_idx + 1) % 4;
        if (cnt_idx == 0) pin = (pin % 4u) + 1u;
        audio_tone(1380, 30);
    } else if (inp & INPUT_KEY1_CLICK) {
        pat = (pat + 1) % 9;
        audio_tone(1150, 20);
    }
    if (inp & INPUT_KEY2_CLICK) {
        bri_idx = (bri_idx + 1) % 4;
        audio_tone(900 + (uint32_t)bri_idx * 150u, 20);
    }

    int n_leds = LED_CNTS[cnt_idx];
    uint32_t bs = BRI_SCALE[bri_idx];
    int comet = (int)(frame % (uint32_t)(n_leds * 2));
    if (comet >= n_leds) comet = (n_leds * 2 - 1) - comet;

    for (int i = 0; i < n_leds; ++i) {
        uint8_t r = 0, g = 0, b = 0;
        if (pat == 0) {
            hsv_wheel((uint8_t)((i * 12 + frame * 4) & 0xFF), &r, &g, &b);
        } else if (pat == 1) {
            int d = i > comet ? (i - comet) : (comet - i);
            if (d == 0) { r = 255; g = 220; b = 60; }
            else if (d == 1) { r = 0; g = 200; b = 255; }
            else if (d == 2) { r = 0; g = 60; b = 120; }
        } else if (pat == 2) {
            if (((i + (int)(frame / 3)) % 3) == 0) { r = 40; g = 255; b = 180; }
        } else if (pat == 3) {
            uint32_t h = (sys_trng() ^ ((uint32_t)i * 7919u)) & 0xFFu;
            r = (uint8_t)(160 + (h % 95));
            g = (uint8_t)(30 + (h % 85));
            b = 0;
        } else if (pat == 4) {
            int half = ((frame / 4) & 1);
            if ((i < n_leds / 2) == half) r = 255; else b = 255;
        } else if (pat == 5) { r = 200; }
        else if (pat == 6)   { g = 200; }
        else if (pat == 7)   { b = 200; }
        else                 { r = 180; g = 180; b = 180; }

        rgb[i * 3 + 0] = (uint8_t)((r * bs) >> 8);
        rgb[i * 3 + 1] = (uint8_t)((g * bs) >> 8);
        rgb[i * 3 + 2] = (uint8_t)((b * bs) >> 8);
    }

    hw_ws2812_send(pin, rgb, (uint32_t)n_leds);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "NEOPIXEL PRO", COL_CYAN, COL_SLATE);
    char info[18] = "G1 16L 75%";
    info[1] = (char)('0' + pin);
    info[3] = (char)('0' + (n_leds / 10));
    info[4] = (char)('0' + (n_leds % 10));
    info[7] = BRI_LBL[bri_idx][0]; info[8] = BRI_LBL[bri_idx][1]; info[9] = BRI_LBL[bri_idx][2];
    gfx_text(132, 4, info, COL_YELLOW, COL_SLATE);

    gfx_round_rect(10, 22, 220, 26, 5, COL_SLATE);
    gfx_text_scaled(22, 28, PAT_NAMES[pat], COL_WHITE, COL_TRANSPARENT, 2);

    // Visual mirror strip (scales automatically to 8..32 LEDs)
    gfx_round_rect(6, 54, 228, 38, 6, COL_BLACK);
    int step = 216 / n_leds;
    int lw = step > 3 ? step - 2 : 2;
    for (int i = 0; i < n_leds; ++i) {
        uint16_t c = rgb565(rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]);
        gfx_round_rect(12 + i * step, 62, lw, 22, lw > 6 ? 3 : 1, c);
    }

    gfx_text(10, 99, "DIN -> Hat2 Pin | GND -> GND | 5V Ext", rgb565(160, 185, 205), COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]FX [B]Bri Hold[A]Count/Pin", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
