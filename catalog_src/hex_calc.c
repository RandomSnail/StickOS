#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static uint8_t   val = 0x5A;
static int       bit_cur = 7; // 7..0 (MSB..LSB)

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
    val = 0x5A;
    bit_cur = 7;
    sys_log("hex_calc.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        bit_cur = (bit_cur + 7) & 7; // 7 -> 6 -> ... -> 0 -> 7
    }
    if (inp & INPUT_KEY1_CLICK) {
        val ^= (uint8_t)(1u << bit_cur);
        audio_tone(val & (1u << bit_cur) ? 1400 : 880, 20);
    }
    if (inp & INPUT_KEY1_LONG) {
        val = (val == 0) ? 0xFF : 0x00;
        audio_tone(640, 40);
    }

    const char* H = "0123456789ABCDEF";
    char hex_s[6] = {'0', 'x', H[(val >> 4) & 0xF], H[val & 0xF], 0};
    char dec_s[12]; fmt_u32(dec_s, val);
    char asc_s[8] = "ASC: .";
    asc_s[5] = (val >= 0x20 && val <= 0x7E) ? (char)val : '.';

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "HEX / DEC / BIN CALC", COL_CYAN, COL_SLATE);
    gfx_text(178, 4, asc_s, COL_YELLOW, COL_SLATE);

    // Big HEX & DEC readouts
    gfx_round_rect(8, 22, 114, 38, 6, COL_SLATE);
    gfx_text_scaled(18, 30, hex_s, COL_YELLOW, COL_TRANSPARENT, 3);

    gfx_round_rect(128, 22, 104, 38, 6, COL_SLATE);
    gfx_text(136, 26, "DEC (u8):", rgb565(150, 175, 200), COL_SLATE);
    gfx_text_scaled(136, 38, dec_s, COL_GREEN, COL_TRANSPARENT, 2);

    // 8 interactive bit toggle tiles (b7 .. b0)
    for (int i = 0; i < 8; ++i) {
        int b = 7 - i;
        int on = (val >> b) & 1;
        int sel = (b == bit_cur);
        int x = 8 + i * 28;
        uint16_t bg = sel ? rgb565(30, 90, 160) : (on ? rgb565(20, 85, 50) : COL_SLATE);
        gfx_round_rect(x, 68, 25, 34, 4, bg);

        char bl[3] = {'b', (char)('0' + b), 0};
        gfx_text(x + 6, 72, bl, sel ? COL_YELLOW : rgb565(160, 180, 200), bg);
        char dv[2] = {on ? '1' : '0', 0};
        gfx_text_scaled(x + 7, 83, dv, on ? COL_WHITE : rgb565(110, 125, 145), COL_TRANSPARENT, 2);
    }

    gfx_text(10, 106, "Bit weights: 128 64 32 16 8 4 2 1", rgb565(140, 160, 185), COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Flip Hold[A]0/FF [B]Bit Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
