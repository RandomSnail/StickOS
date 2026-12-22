#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int mode = 0; // 0=ACCEL (g), 1=GYRO (deg/s)
static int alert_on = 1;
static int8_t hx[60], hy[60], hz[60];
static int hpos = 0;
static float peak_g = 1.0f;
static uint32_t motion_events = 0, last_beep_ms = 0;

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0]='0'; o[1]=0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

static int clamp_i(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; alert_on = 1; hpos = 0; peak_g = 1.0f; motion_events = 0;
    for (int i = 0; i < 60; ++i) { hx[i] = 0; hy[i] = 0; hz[i] = 0; }
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) mode = !mode;
    if (inp & INPUT_KEY2_CLICK) { peak_g = 1.0f; motion_events = 0; }
    if (inp & INPUT_KEY1_LONG)  alert_on = !alert_on;

    float ax=0, ay=0, az=1, gx=0, gy=0, gz=0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    float g2 = ax*ax + ay*ay + az*az;
    if (g2 > peak_g * peak_g) peak_g = (peak_g + g2 / peak_g) * 0.5f;
    if (g2 > 2.5f && (now - last_beep_ms >= 500)) {
        last_beep_ms = now;
        motion_events++;
        if (alert_on) audio_tone(1450, 35);
    }

    if (mode == 0) {
        hx[hpos] = (int8_t)clamp_i((int)(ax * 14.0f), -28, 28);
        hy[hpos] = (int8_t)clamp_i((int)(ay * 14.0f), -28, 28);
        hz[hpos] = (int8_t)clamp_i((int)(az * 14.0f), -28, 28);
    } else {
        hx[hpos] = (int8_t)clamp_i((int)(gx * 0.12f), -28, 28);
        hy[hpos] = (int8_t)clamp_i((int)(gy * 0.12f), -28, 28);
        hz[hpos] = (int8_t)clamp_i((int)(gz * 0.12f), -28, 28);
    }
    hpos = (hpos + 1) % 60;

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, mode ? "MOTION: GYRO 3AX" : "MOTION: ACCEL 3AX", COL_CYAN, COL_SLATE);
    gfx_text(174, 4, alert_on ? "ALM:ON" : "ALM:OF", alert_on ? COL_GREEN : COL_YELLOW, COL_SLATE);

    // Scrolling 3-axis oscilloscope
    gfx_round_rect(6, 20, 228, 72, 4, rgb565(10, 16, 24));
    gfx_line(8, 56, 232, 56, rgb565(35, 50, 68));
    for (int i = 1; i < 60; ++i) {
        int i0 = (hpos + i - 1) % 60;
        int i1 = (hpos + i) % 60;
        int x0 = 10 + (i - 1) * 3;
        int x1 = 10 + i * 3;
        gfx_line(x0, 56 - hx[i0], x1, 56 - hx[i1], COL_RED);
        gfx_line(x0, 56 - hy[i0], x1, 56 - hy[i1], COL_GREEN);
        gfx_line(x0, 56 - hz[i0], x1, 56 - hz[i1], COL_CYAN);
    }
    gfx_text(194, 24, "X", COL_RED, rgb565(10, 16, 24));
    gfx_text(206, 24, "Y", COL_GREEN, rgb565(10, 16, 24));
    gfx_text(218, 24, "Z", COL_CYAN, rgb565(10, 16, 24));

    char ev[12]; fmt_u(ev, motion_events);
    gfx_text(8, 99, "Motion Triggers:", COL_YELLOW, COL_DARKBG);
    gfx_text(114, 99, ev, COL_WHITE, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Acc/Gyr Hld[A]Alm [B]Clr Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
