#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       mic_ok = 0;
static uint32_t  frame = 0;
static int       happy_ticks = 0;
static int       color_idx = 0;

static const uint16_t ORB_COLS[4] = {COL_CYAN, COL_GREEN, COL_ORANGE, COL_MAGENTA};

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mic_ok = audio_mic_start();
    frame = 0; happy_ticks = 30; color_idx = 0;
    sys_log("desk_pet.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!mic_ok) mic_ok = audio_mic_start();
    frame++;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_CLICK) {
        happy_ticks = 55;
        audio_tone(1320, 45);
    }
    if (inp & INPUT_KEY2_CLICK) {
        color_idx = (color_idx + 1) % 4;
    }

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);

    uint8_t bins[32]; uint32_t phz = 0, db10 = 300;
    audio_fft_read(bins, &phz, &db10);

    int loud  = (db10 > 620);
    int tilt  = (ay > 0.45f || ay < -0.45f || ax > 0.45f || ax < -0.45f);
    int sleep = (az < -0.6f);
    if (happy_ticks > 0) happy_ticks--;

    int cx = 120 + (int)(ay * 32.0f);
    int cy = 62  + (int)(ax * 16.0f) + ((frame / 8) % 2 ? -2 : 2);
    if (cx < 62) cx = 62; if (cx > 178) cx = 178;
    if (cy < 42) cy = 42; if (cy > 80)  cy = 80;

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);

    // Subtle sound aura ring
    uint16_t main_c = ORB_COLS[color_idx];
    int aura = loud ? 10 : (int)((db10 > 350 ? (db10 - 350) / 45 : 0));
    if (aura > 12) aura = 12;
    if (aura > 2) {
        gfx_round_rect(cx - 38 - aura, cy - 28 - aura, 76 + aura * 2, 56 + aura * 2, 18, rgb565(20, 45, 65));
    }

    // Cute rounded cyber-pet body
    gfx_round_rect(cx - 36, cy - 26, 72, 52, 14, main_c);
    gfx_round_rect(cx - 30, cy - 20, 60, 40, 10, rgb565(12, 22, 34));

    // Eyes (blink every ~70 frames, or sleep/happy/excited)
    int blink = ((frame % 75) < 4);
    if (sleep) {
        gfx_rect(cx - 18, cy - 4, 12, 3, COL_CYAN);
        gfx_rect(cx + 6,  cy - 4, 12, 3, COL_CYAN);
        gfx_text(cx + 28, cy - 30, "zZz", COL_YELLOW, COL_BLACK);
    } else if (happy_ticks > 0) {
        gfx_line(cx - 18, cy - 2, cx - 12, cy - 8, COL_YELLOW);
        gfx_line(cx - 12, cy - 8, cx - 6,  cy - 2, COL_YELLOW);
        gfx_line(cx + 6,  cy - 2, cx + 12, cy - 8, COL_YELLOW);
        gfx_line(cx + 12, cy - 8, cx + 18, cy - 2, COL_YELLOW);
        gfx_round_rect(cx - 8, cy + 5, 16, 7, 3, COL_GREEN);
    } else if (loud) {
        gfx_round_rect(cx - 19, cy - 11, 14, 14, 5, COL_ORANGE);
        gfx_round_rect(cx + 5,  cy - 11, 14, 14, 5, COL_ORANGE);
        gfx_round_rect(cx - 6,  cy + 6,  12, 9,  4, COL_RED);
    } else if (blink) {
        gfx_rect(cx - 18, cy - 5, 12, 2, main_c);
        gfx_rect(cx + 6,  cy - 5, 12, 2, main_c);
    } else {
        int ex = tilt ? (ay > 0 ? 3 : -3) : 0;
        gfx_round_rect(cx - 18 + ex, cy - 10, 12, 12, 4, COL_WHITE);
        gfx_round_rect(cx + 6  + ex, cy - 10, 12, 12, 4, COL_WHITE);
        gfx_rect(cx - 14 + ex, cy - 6, 4, 4, COL_BLACK);
        gfx_rect(cx + 10 + ex, cy - 6, 4, 4, COL_BLACK);
        gfx_rect(cx - 6, cy + 7, 12, 2, main_c);
    }

    const char* mood = sleep ? "Sleeping..." : (happy_ticks > 0 ? "Happy! <3" :
                       (loud ? "Whoa, loud!" : (tilt ? "Wheee!" : "Chilling")));
    gfx_text(8, 6, mood, main_c, COL_BLACK);

    int32_t bat = sys_battery_pct();
    char bstr[10] = "BAT:00%";
    bstr[4] = (char)('0' + ((bat / 10) % 10));
    bstr[5] = (char)('0' + (bat % 10));
    if (bat >= 100) { bstr[4] = '9'; bstr[5] = '9'; }
    gfx_text(184, 6, bstr, COL_GREEN, COL_BLACK);

    gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 124, "[A]Pet  [B]Color  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
