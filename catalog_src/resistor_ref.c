#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       page = 0; // 0 = 4-Band Resistor Calc, 1 = Hat2 & Grove Pinout Ref
static uint8_t   bands[3] = {1, 0, 2}; // 1-0-x100 = 1.0 kOhm
static int       sel_band = 0;

static const uint16_t BAND_COL[10] = {
    0x0000, // 0 Black
    0x8200, // 1 Brown
    0xF800, // 2 Red
    0xFD20, // 3 Orange
    0xFFE0, // 4 Yellow
    0x07E0, // 5 Green
    0x001F, // 6 Blue
    0x801F, // 7 Violet
    0x8410, // 8 Gray
    0xFFFF  // 9 White
};

static const char* COL_NAME[10] = {
    "BLK", "BRN", "RED", "ORG", "YEL", "GRN", "BLU", "VIO", "GRY", "WHT"
};

static void fmt_ohms(char* out, uint8_t d1, uint8_t d2, uint8_t mul) {
    uint32_t base = (uint32_t)d1 * 10u + (uint32_t)d2;
    int p = 0;
    const char* unit = " Ohm";
    uint32_t val = base;
    int frac = -1;

    if (mul == 0)      { val = base; }
    else if (mul == 1) { val = base * 10u; }
    else if (mul == 2) { val = base / 10u; frac = (int)(base % 10u); unit = " kOhm"; }
    else if (mul == 3) { val = base; unit = " kOhm"; }
    else if (mul == 4) { val = base * 10u; unit = " kOhm"; }
    else if (mul == 5) { val = base / 10u; frac = (int)(base % 10u); unit = " MOhm"; }
    else               { val = base; unit = " MOhm"; }

    char t[12]; int n = 0;
    if (val == 0) t[n++] = '0';
    while (val > 0 && n < 10) { t[n++] = (char)('0' + (val % 10)); val /= 10; }
    for (int i = 0; i < n; ++i) out[p++] = t[n - 1 - i];
    if (frac >= 0) {
        out[p++] = '.';
        out[p++] = (char)('0' + frac);
    }
    for (int i = 0; unit[i]; ++i) out[p++] = unit[i];
    out[p] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    page = 0; sel_band = 0;
    bands[0] = 1; bands[1] = 0; bands[2] = 2; // 1.0 kOhm
    sys_log("resistor_ref.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        page = 1 - page;
    } else if (page == 0) {
        if (inp & INPUT_KEY2_CLICK) sel_band = (sel_band + 1) % 3;
        if (inp & INPUT_KEY1_CLICK) {
            uint8_t maxv = (sel_band == 2) ? 7 : 10;
            bands[sel_band] = (uint8_t)((bands[sel_band] + 1) % maxv);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, page == 0 ? "RESISTOR COLOR CALC" : "STICKS3 HAT2 PINOUT", COL_CYAN, COL_SLATE);
    gfx_text(170, 4, "Hold[A]:Pg", COL_YELLOW, COL_SLATE);

    if (page == 0) {
        // Draw visual axial resistor body
        gfx_rect(14, 43, 212, 4, rgb565(180, 190, 200)); // Wire leads
        gfx_round_rect(42, 26, 156, 38, 12, rgb565(225, 190, 130)); // Tan body

        // 3 value bands + Gold 5% tolerance band
        int bx[3] = {64, 96, 128};
        for (int i = 0; i < 3; ++i) {
            gfx_rect(bx[i], 26, 16, 38, BAND_COL[bands[i]]);
            if (i == sel_band) {
                gfx_rect(bx[i] - 2, 22, 20, 3, COL_CYAN);
                gfx_rect(bx[i] - 2, 66, 20, 3, COL_CYAN);
            }
        }
        gfx_rect(166, 26, 12, 38, rgb565(218, 175, 45)); // Gold 5%

        // Color name tags
        for (int i = 0; i < 3; ++i) {
            gfx_text(bx[i], 72, COL_NAME[bands[i]], i == sel_band ? COL_YELLOW : COL_WHITE, COL_DARKBG);
        }
        gfx_text(162, 72, "5%", rgb565(218, 175, 45), COL_DARKBG);

        // Big formatted resistance readout
        char rbuf[24];
        fmt_ohms(rbuf, bands[0], bands[1], bands[2]);
        gfx_round_rect(14, 86, 212, 28, 5, COL_SLATE);
        gfx_text_scaled(26, 92, rbuf, COL_GREEN, COL_TRANSPARENT, 2);
    } else {
        gfx_round_rect(6, 20, 228, 94, 5, COL_SLATE);
        gfx_text(12, 25, "SPI3: MOSI=G4 SCK=G5 MISO=G6", COL_GREEN, COL_SLATE);
        gfx_text(12, 39, "CS0(SD)=G7 CS1(RF)=G1 CS2=G2", COL_YELLOW, COL_SLATE);
        gfx_text(12, 53, "IRQ0=G3  IRQ1=G8  BOOT=G0!", COL_ORANGE, COL_SLATE);
        gfx_text(12, 67, "UART2: TX=G43  RX=G44 (GPS)", COL_CYAN, COL_SLATE);
        gfx_text(12, 81, "GROVE: SDA=G9  SCL=G10 (5V)", COL_WHITE, COL_SLATE);
        gfx_text(12, 95, "IR: TX=G46 RX=G42 | BTN 11/12", rgb565(170, 190, 210), COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Color [B]Band Hold[A]Pinout", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
