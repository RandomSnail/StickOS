#include "../apps_demo/include/stickos_v1.h"

#define MAX_LEDS 16

static uint16_t* fb = 0;
static uint8_t   rgb[MAX_LEDS * 3];
static int       pat = 0; // 0=Rainbow, 1=Red, 2=Green, 3=Blue, 4=White, 5=Scanner
static uint32_t  frame = 0;

static const char* PAT_NAMES[6] = {
    "RAINBOW WAVE", "DEAD PX: RED", "DEAD PX: GRN",
    "DEAD PX: BLU", "ALL WHITE   ", "SCANNER     "
};

static void hsv_wheel(uint8_t pos, uint8_t* r, uint8_t* g, uint8_t* b) {
    if (pos < 85)       { *r = (uint8_t)(255 - pos * 3); *g = (uint8_t)(pos * 3); *b = 0; }
    else if (pos < 170) { pos -= 85; *r = 0; *g = (uint8_t)(255 - pos * 3); *b = (uint8_t)(pos * 3); }
    else                { pos -= 170; *r = (uint8_t)(pos * 3); *g = 0; *b = (uint8_t)(255 - pos * 3); }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    pat = 0; frame = 0;
    sys_log("neopixel_test.wasm initialized (WS2812 RMT on Hat2 G1)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    frame++;
    uint32_t inp = input_poll();
    if (inp & (INPUT_KEY1_CLICK | INPUT_KEY2_CLICK)) {
        pat = (pat + 1) % 6;
        audio_tone(1200, 25);
    }

    int scan_p = (int)(frame % (MAX_LEDS * 2));
    if (scan_p >= MAX_LEDS) scan_p = (MAX_LEDS * 2 - 1) - scan_p;

    for (int i = 0; i < MAX_LEDS; ++i) {
        uint8_t r = 0, g = 0, b = 0;
        if (pat == 0)      hsv_wheel((uint8_t)((i * 16 + frame * 4) & 0xFF), &r, &g, &b);
        else if (pat == 1) { r = 120; }
        else if (pat == 2) { g = 120; }
        else if (pat == 3) { b = 120; }
        else if (pat == 4) { r = 90; g = 90; b = 90; }
        else               { if (i == scan_p) r = 180; else if (i == scan_p - 1 || i == scan_p + 1) r = 45; }
        rgb[i * 3 + 0] = r;
        rgb[i * 3 + 1] = g;
        rgb[i * 3 + 2] = b;
    }

    hw_ws2812_send(1, rgb, MAX_LEDS);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "WS2812 NEOPIXEL TEST", COL_CYAN, COL_SLATE);
    gfx_text(182, 4, "DATA:G1", COL_YELLOW, COL_SLATE);

    gfx_round_rect(12, 24, 216, 26, 5, COL_SLATE);
    gfx_text_scaled(24, 30, PAT_NAMES[pat], COL_WHITE, COL_TRANSPARENT, 2);

    // Live 16-LED visual mirror strip on screen!
    gfx_round_rect(8, 58, 224, 34, 6, COL_BLACK);
    for (int i = 0; i < MAX_LEDS; ++i) {
        uint16_t c = rgb565(rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]);
        gfx_round_rect(12 + i * 13, 66, 11, 18, 3, c);
    }

    gfx_text(10, 100, "Connect Strip DIN->G1, GND->GND", rgb565(160, 185, 205), COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]/[B] Next Pattern  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
