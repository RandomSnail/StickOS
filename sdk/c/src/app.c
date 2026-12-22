#include "../../../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static uint32_t  clicks = 0;

static void fmt_u32(char* out, uint32_t v) {
    char tmp[12]; int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 10) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = tmp[n - 1 - i];
    out[n] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    clicks = 0;
    sys_log("StickOS C Template initialized!");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_CLICK) {
        clicks++;
        audio_tone(1200, 35);
    }
    if (inp & INPUT_KEY2_CLICK) {
        clicks = 0;
    }

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(6, 4, "STICKOS C TEMPLATE", COL_CYAN, COL_SLATE);

    gfx_round_rect(20, 28, 200, 56, 6, COL_SLATE);
    char buf[16]; fmt_u32(buf, clicks);
    gfx_text(34, 34, "BUTTON [A] CLICKS:", rgb565(160, 185, 210), COL_SLATE);
    gfx_text_scaled(34, 50, buf, COL_YELLOW, COL_TRANSPARENT, 3);

    // Live tilt indicator dot
    int dx = 120 + (int)(ay * 60.0f);
    if (dx < 24) dx = 24;
    if (dx > 216) dx = 216;
    gfx_round_rect(20, 94, 200, 10, 4, COL_SLATE);
    gfx_round_rect(dx - 6, 93, 12, 12, 4, COL_GREEN);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(6, 123, "[A]Count  [B]Reset   Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
