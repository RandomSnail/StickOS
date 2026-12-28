#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       preset = 0;   // 0=Servo50, 1=ESC400, 2=Fan25k, 3=LED1k, 4=Motor10k
static int       drive = 0;    // 0=STEP, 1=TILT, 2=SWEEP
static int       step_idx = 4; // 0..8 (9 fine steps)
static uint32_t  duty_pm = 75; // permille (0..1000)
static uint32_t  last_sw_ms = 0;
static int       sw_dir = 1;

#define NUM_PRESETS 5
static const uint32_t PRESET_HZ[NUM_PRESETS] = { 50, 400, 25000, 1000, 10000 };
static const char*    PRESET_NM[NUM_PRESETS] = {
    "SERVO 50Hz", "ESC 400Hz ", "PC FAN 25k", "LED 1 kHz ", "MOTOR 10k "
};
static const char*    DRIVE_NM[3] = { "STEP ", "TILT ", "SWEEP" };

// 9 fine steps: Servo 50Hz (50..100 pm = 1.0..2.0ms), ESC 400Hz (400..800 pm = 1.0..2.0ms), Gen (0..1000 pm)
static uint32_t step_to_pm(int p, int idx) {
    if (p == 0) return 50u + (uint32_t)((idx * 50) / 8);
    if (p == 1) return 400u + (uint32_t)((idx * 400) / 8);
    return (uint32_t)((idx * 1000) / 8);
}

static void preset_bounds(int p, uint32_t* lo, uint32_t* hi) {
    if (p == 0) { *lo = 50u;  *hi = 100u; }
    else if (p == 1) { *lo = 400u; *hi = 800u; }
    else { *lo = 0u; *hi = 1000u; }
}

static void apply_pwm(void) {
    hw_pwm_set(1, PRESET_HZ[preset], duty_pm);
}

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char* put_u32(char* p, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) *p++ = t[n - 1 - i];
    *p = 0;
    return p;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    preset = 0; drive = 0; step_idx = 4;
    duty_pm = step_to_pm(preset, step_idx);
    last_sw_ms = sys_millis();
    apply_pwm();
    sys_log("pwm_servo.wasm v2 initialized (Hat2 G1 LEDC PWM)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        preset = (preset + 1) % NUM_PRESETS;
        step_idx = 4;
        duty_pm = step_to_pm(preset, step_idx);
        apply_pwm();
        audio_tone(1040, 20);
    }
    if (inp & INPUT_KEY1_LONG) {
        drive = (drive + 1) % 3;
        audio_tone(drive == 1 ? 1480 : (drive == 2 ? 1240 : 780), 30);
    } else if (inp & INPUT_KEY1_CLICK) {
        drive = 0;
        step_idx = (step_idx + 1) % 9;
        duty_pm = step_to_pm(preset, step_idx);
        apply_pwm();
        audio_tone(1280, 16);
    }

    uint32_t lo = 0, hi = 1000;
    preset_bounds(preset, &lo, &hi);

    if (drive == 1) {
        // Live IMU Tilt control (-0.75g .. +0.75g -> lo .. hi)
        float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
        input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
        float norm = (ax + 0.75f) / 1.50f;
        if (norm < 0.0f) norm = 0.0f;
        if (norm > 1.0f) norm = 1.0f;
        duty_pm = lo + (uint32_t)(norm * (float)(hi - lo) + 0.5f);
        apply_pwm();
    } else if (drive == 2 && (now - last_sw_ms) >= 35u) {
        last_sw_ms = now;
        uint32_t st = (hi - lo) / 36u;
        if (st < 1u) st = 1u;
        int32_t nxt = (int32_t)duty_pm + (sw_dir > 0 ? (int32_t)st : -(int32_t)st);
        if (nxt >= (int32_t)hi) { nxt = (int32_t)hi; sw_dir = -1; }
        if (nxt <= (int32_t)lo) { nxt = (int32_t)lo; sw_dir = 1; }
        duty_pm = (uint32_t)nxt;
        apply_pwm();
    }

    uint32_t pct = (hi > lo) ? (((duty_pm - lo) * 100u) / (hi - lo)) : 0u;
    uint32_t period_us = 1000000u / PRESET_HZ[preset];
    uint32_t pulse_us  = (period_us * duty_pm) / 1000u;

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "PWM & SERVO PRO", COL_CYAN, COL_SLATE);
    gfx_text(118, 4, "G1", COL_GREEN, COL_SLATE);
    uint16_t dcol = (drive == 1) ? COL_CYAN : (drive == 2 ? COL_ORANGE : COL_GREEN);
    gfx_round_rect(176, 2, 60, 12, 3, dcol);
    gfx_text(184, 4, DRIVE_NM[drive], COL_BLACK, dcol);

    // Top readout card
    gfx_round_rect(8, 20, 224, 44, 6, COL_SLATE);
    gfx_text(16, 24, PRESET_NM[preset], COL_YELLOW, COL_SLATE);

    char pbuf[20];
    put_str(put_u32(put_str(pbuf, "PW:"), pulse_us), "us");
    gfx_text(142, 24, pbuf, COL_CYAN, COL_SLATE);

    char val_s[20];
    if (preset == 0) {
        uint32_t deg = ((duty_pm - lo) * 180u) / (hi - lo);
        put_str(put_u32(val_s, deg), " deg");
    } else if (preset == 1) {
        put_str(put_u32(val_s, pct), "% THR");
    } else {
        put_str(put_u32(val_s, duty_pm / 10u), "% PWM");
    }
    gfx_text_scaled(16, 38, val_s, COL_GREEN, COL_TRANSPARENT, 2);

    // Live Square-Wave Preview (3 periods inside 224x32 box)
    uint16_t wbg = rgb565(9, 15, 24);
    gfx_round_rect(8, 68, 224, 32, 4, wbg);
    int cyc_w = 70;
    int hi_w = (int)((duty_pm * (uint32_t)cyc_w) / 1000u);
    if (hi_w < 2 && duty_pm > 0) hi_w = 2;
    if (hi_w > cyc_w - 2 && duty_pm < 1000) hi_w = cyc_w - 2;
    for (int c = 0; c < 3; ++c) {
        int x0 = 15 + c * cyc_w;
        int x_fall = x0 + hi_w;
        int x_end = x0 + cyc_w;
        gfx_line(x0, 94, x0, 74, COL_GREEN);
        gfx_line(x0, 74, x_fall, 74, COL_GREEN);
        gfx_line(x_fall, 74, x_fall, 94, COL_CYAN);
        gfx_line(x_fall, 94, x_end, 94, COL_CYAN);
    }

    // Percentage bar
    int bw = (int)((pct * 220u) / 100u);
    gfx_round_rect(8, 104, 224, 10, 3, COL_SLATE);
    if (bw > 2) gfx_round_rect(10, 106, bw, 6, 2, dcol);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Step Hld[A]Drv [B]Prst Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
