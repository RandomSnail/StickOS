#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       preset = 0; // 0=Servo 50Hz, 1=PC Fan 25kHz, 2=LED 1kHz, 3=Motor 10kHz
static int       step_idx = 2; // 0..4
static int       sweep_on = 0;
static uint32_t  duty_pm = 75; // permille (0..1000)
static uint32_t  last_sw_ms = 0;
static int       sw_dir = 1;

static const uint32_t PRESET_HZ[4] = {50, 25000, 1000, 10000};
static const char*    PRESET_NM[4] = {"SERVO 50Hz", "PC FAN 25k", "LED 1 kHz ", "MOTOR 10k "};
// Servo: 50Hz period=20ms -> 0deg=1.0ms(50pm), 90deg=1.5ms(75pm), 180deg=2.0ms(100pm)
static const uint32_t SERVO_PM[5]  = {50, 62, 75, 88, 100};
static const uint32_t GEN_PM[5]    = {0, 250, 500, 750, 1000};

static void apply_pwm(void) {
    hw_pwm_set(1, PRESET_HZ[preset], duty_pm);
}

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
    preset = 0; step_idx = 2; sweep_on = 0; duty_pm = SERVO_PM[2];
    last_sw_ms = sys_millis();
    apply_pwm();
    sys_log("pwm_servo.wasm initialized (Hat2 G1 LEDC PWM)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        preset = (preset + 1) % 4;
        sweep_on = 0;
        step_idx = 2;
        duty_pm = (preset == 0) ? SERVO_PM[step_idx] : GEN_PM[step_idx];
        apply_pwm();
        audio_tone(1100, 25);
    }
    if (inp & INPUT_KEY1_LONG) {
        sweep_on = !sweep_on;
        audio_tone(sweep_on ? 1500 : 750, 35);
    } else if (inp & INPUT_KEY1_CLICK) {
        sweep_on = 0;
        step_idx = (step_idx + 1) % 5;
        duty_pm = (preset == 0) ? SERVO_PM[step_idx] : GEN_PM[step_idx];
        apply_pwm();
        audio_tone(1300, 20);
    }

    if (sweep_on && (now - last_sw_ms) >= 40u) {
        last_sw_ms = now;
        uint32_t lo = (preset == 0) ? 50u : 0u;
        uint32_t hi = (preset == 0) ? 100u : 1000u;
        uint32_t st = (preset == 0) ? 2u : 25u;
        int32_t nxt = (int32_t)duty_pm + (sw_dir > 0 ? (int32_t)st : -(int32_t)st);
        if (nxt >= (int32_t)hi) { nxt = (int32_t)hi; sw_dir = -1; }
        if (nxt <= (int32_t)lo) { nxt = (int32_t)lo; sw_dir = 1; }
        duty_pm = (uint32_t)nxt;
        apply_pwm();
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "PWM & SERVO DRIVER", COL_CYAN, COL_SLATE);
    gfx_round_rect(170, 2, 66, 12, 3, sweep_on ? COL_ORANGE : COL_GREEN);
    gfx_text(176, 4, sweep_on ? "SWEEP " : "OUT:G1", COL_BLACK, sweep_on ? COL_ORANGE : COL_GREEN);

    gfx_round_rect(12, 22, 216, 48, 6, COL_SLATE);
    gfx_text(22, 28, PRESET_NM[preset], COL_YELLOW, COL_SLATE);

    char val_s[16];
    if (preset == 0) {
        uint32_t deg = ((duty_pm - 50u) * 180u) / 50u;
        fmt_u32(val_s, deg);
        int l = 0; while (val_s[l]) l++;
        val_s[l++] = ' '; val_s[l++] = 'd'; val_s[l++] = 'e'; val_s[l++] = 'g'; val_s[l] = 0;
    } else {
        fmt_u32(val_s, duty_pm / 10u);
        int l = 0; while (val_s[l]) l++;
        val_s[l++] = '%'; val_s[l++] = ' '; val_s[l++] = 'P'; val_s[l++] = 'W'; val_s[l++] = 'M'; val_s[l] = 0;
    }
    gfx_text_scaled(22, 42, val_s, COL_GREEN, COL_TRANSPARENT, 2);

    // Duty / Angle bar
    uint32_t pct = (preset == 0) ? ((duty_pm - 50u) * 100u / 50u) : (duty_pm / 10u);
    int bw = (int)((pct * 212u) / 100u);
    gfx_round_rect(12, 78, 216, 14, 4, COL_SLATE);
    if (bw > 3) gfx_round_rect(14, 80, bw, 10, 3, COL_CYAN);

    gfx_text(12, 100, "Output Pin: Hat2 G1 (3.3V Logic)", rgb565(160, 185, 205), COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Step Hold[A]Sweep [B]Mode", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
