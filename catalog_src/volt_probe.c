#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static uint32_t  pin = 1;   // G1..G8
static int       div10 = 0; // 0 = 0..3.1V direct, 1 = 10:1 divider (0..31V)
static int       cont_mode = 1;
static uint32_t  last_beep_ms = 0;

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

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    pin = 1; div10 = 0; cont_mode = 1; last_beep_ms = 0;
    sys_log("volt_probe.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) div10 = !div10;
    if (inp & INPUT_KEY1_LONG)  cont_mode = !cont_mode;
    if (inp & INPUT_KEY2_CLICK) pin = (pin % 8u) + 1u;

    int32_t raw_mv = hw_adc_mv(pin);
    if (raw_mv < 0) raw_mv = 0;
    uint32_t disp_mv = div10 ? ((uint32_t)raw_mv * 10u) : (uint32_t)raw_mv;
    int is_short = (cont_mode && raw_mv < 180);

    if (is_short && (now - last_beep_ms) >= 180u) {
        last_beep_ms = now;
        audio_tone(2200, 50);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, is_short ? rgb565(20, 110, 45) : COL_SLATE);
    char hdr[16] = "VOLT PROBE G1";
    hdr[12] = (char)('0' + pin);
    gfx_text(4, 4, hdr, COL_CYAN, is_short ? rgb565(20, 110, 45) : COL_SLATE);
    gfx_text(168, 4, div10 ? "10:1 30V" : "1:1 3.3V", COL_YELLOW, is_short ? rgb565(20, 110, 45) : COL_SLATE);

    gfx_round_rect(14, 24, 212, 54, 8, COL_SLATE);
    char vs[12]; fmt_volt(vs, disp_mv);
    gfx_text_scaled(44, 36, vs, is_short ? COL_GREEN : COL_YELLOW, COL_TRANSPARENT, 4);

    // Voltage bar
    int pct = (int)((raw_mv * 100) / 3100);
    if (pct > 100) pct = 100;
    gfx_round_rect(14, 86, 212, 12, 4, COL_SLATE);
    if (pct > 1) gfx_round_rect(16, 88, (pct * 208) / 100, 8, 3, COL_CYAN);

    gfx_text(14, 103, is_short ? "CONTINUITY: BEEP (<0.18V GND)" :
                      (cont_mode ? "Continuity Beep: ARMED" : "Continuity Beep: OFF"),
             is_short ? COL_GREEN : rgb565(160, 185, 205), COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]1x/10x Hold[A]Beep [B]Pin", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
