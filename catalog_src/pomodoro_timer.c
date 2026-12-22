#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       is_break = 0;      // 0 = 25m Focus, 1 = 5m Break
static int       running = 0;
static int       face_down_paused = 0;
static uint32_t  remain_ms = 25u * 60u * 1000u;
static uint32_t  total_ms  = 25u * 60u * 1000u;
static uint32_t  last_ms   = 0;
static uint32_t  sessions  = 0;

static void reset_timer(int brk) {
    is_break = brk;
    total_ms = (brk ? 5u : 25u) * 60u * 1000u;
    remain_ms = total_ms;
    running = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    sessions = 0;
    reset_timer(0);
    last_ms = sys_millis();
    sys_log("pomodoro_timer.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t dt = now - last_ms;
    last_ms = now;
    if (dt > 500) dt = 500;

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    face_down_paused = (az < -0.65f);

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_CLICK) {
        running = !running;
        audio_tone(running ? 1100 : 740, 40);
    }
    if (inp & INPUT_KEY1_LONG) {
        reset_timer(is_break);
        audio_tone(660, 60);
    }
    if (inp & INPUT_KEY2_CLICK) {
        reset_timer(1 - is_break);
    }

    if (running && !face_down_paused) {
        if (remain_ms > dt) {
            remain_ms -= dt;
        } else {
            remain_ms = 0;
            running = 0;
            if (!is_break) sessions++;
            audio_tone(1320, 140);
            reset_timer(1 - is_break);
        }
    }

    uint32_t sec = (remain_ms + 999u) / 1000u;
    uint32_t mm = sec / 60u;
    uint32_t ss = sec % 60u;
    char tstr[8];
    tstr[0] = (char)('0' + (mm / 10) % 10);
    tstr[1] = (char)('0' + (mm % 10));
    tstr[2] = ':';
    tstr[3] = (char)('0' + (ss / 10) % 10);
    tstr[4] = (char)('0' + (ss % 10));
    tstr[5] = 0;

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, is_break ? "POMODORO: BREAK" : "POMODORO: FOCUS",
             is_break ? COL_GREEN : COL_ORANGE, COL_SLATE);

    char sstr[12] = "DONE:0";
    sstr[5] = (char)('0' + (sessions % 10));
    gfx_text(184, 4, sstr, COL_CYAN, COL_SLATE);

    uint16_t accent = face_down_paused ? COL_RED : (running ? (is_break ? COL_GREEN : COL_ORANGE) : COL_YELLOW);
    gfx_round_rect(20, 24, 200, 56, 8, COL_SLATE);
    gfx_text_scaled(56, 36, tstr, accent, COL_TRANSPARENT, 4);

    // Progress bar
    uint32_t done_ms = total_ms - remain_ms;
    int pw = (int)((done_ms * 200u) / total_ms);
    gfx_round_rect(20, 88, 200, 10, 4, COL_SLATE);
    if (pw > 3) gfx_round_rect(20, 88, pw, 10, 4, accent);

    const char* st = face_down_paused ? "FACE-DOWN AUTO-PAUSED" :
                     (running ? "Focusing... Flip down to pause" : "Paused - Press [A] to Start");
    gfx_text(20, 104, st, face_down_paused ? COL_RED : rgb565(175, 195, 215), COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Go/Pause Hold[A]Rst [B]Mode", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
