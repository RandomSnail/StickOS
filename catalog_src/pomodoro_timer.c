#include "../apps_demo/include/stickos_v1.h"

// Pomodoro Focus Suite: 4 Presets + Face-Down Auto-Pause + Persisted Session Streaks
static uint16_t* fb = 0;
static int       preset_idx = 0; // 0=25/5, 1=50/10, 2=15/3, 3=5/1
static int       is_break = 0;
static int       running = 0;
static int       face_down_paused = 0;
static uint32_t  remain_ms = 25u * 60u * 1000u;
static uint32_t  total_ms  = 25u * 60u * 1000u;
static uint32_t  last_ms   = 0;
static uint32_t  sessions_done = 0;
static uint32_t  total_focus_min = 0;
static uint32_t  celebrate_until = 0;

static const uint8_t  WORK_MIN[4] = {25, 50, 15, 5};
static const uint8_t  BRK_MIN[4]  = {5,  10, 3,  1};
static const char*    PLBL[4]     = {"25/5 ", "50/10", "15/3 ", "5/1  "};

typedef struct {
    uint32_t magic;
    uint32_t sessions;
    uint32_t focus_min;
    uint32_t preset;
} pomo_stats_t;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void save_stats(void) {
    pomo_stats_t s = {0x90300001u, sessions_done, total_focus_min, (uint32_t)preset_idx};
    int32_t fd = vfs_open("stats.bin", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, &s, sizeof(s)); vfs_close(fd); }
}

static void reset_timer(int brk) {
    is_break = brk;
    uint32_t mins = brk ? BRK_MIN[preset_idx] : WORK_MIN[preset_idx];
    total_ms = mins * 60u * 1000u;
    remain_ms = total_ms;
    running = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    sessions_done = 0; total_focus_min = 0; preset_idx = 0; celebrate_until = 0;
    pomo_stats_t s;
    int32_t fd = vfs_open("stats.bin", VFS_MODE_READ);
    if (fd >= 0) {
        if (vfs_read(fd, &s, sizeof(s)) == (int32_t)sizeof(s) && s.magic == 0x90300001u) {
            sessions_done   = s.sessions;
            total_focus_min = s.focus_min;
            preset_idx      = (int)(s.preset % 4u);
        }
        vfs_close(fd);
    }
    reset_timer(0);
    last_ms = sys_millis();
    sys_log("pomodoro_timer.wasm initialized (4 presets + VFS streak)");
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
        audio_tone(running ? 1180 : 740, 40);
    }
    if (inp & INPUT_KEY1_LONG) {
        if (running) {
            reset_timer(is_break);
            audio_tone(620, 60);
        } else {
            reset_timer(1 - is_break);
            audio_tone(980, 40);
        }
    }
    if (inp & INPUT_KEY2_CLICK) {
        if (!running) {
            preset_idx = (preset_idx + 1) % 4;
            reset_timer(0);
            save_stats();
            audio_tone(1000 + (uint32_t)preset_idx * 150u, 30);
        } else {
            reset_timer(1 - is_break);
        }
    }

    if (running && !face_down_paused) {
        if (remain_ms > dt) {
            remain_ms -= dt;
        } else {
            remain_ms = 0;
            running = 0;
            if (!is_break) {
                sessions_done++;
                total_focus_min += WORK_MIN[preset_idx];
                save_stats();
            }
            celebrate_until = now + 2200u;
            audio_tone(1046, 90);
            reset_timer(1 - is_break);
        }
    }

    uint32_t sec = (remain_ms + 999u) / 1000u;
    uint32_t mm = sec / 60u, ss = sec % 60u;
    char tstr[8];
    tstr[0] = (char)('0' + (mm / 10) % 10);
    tstr[1] = (char)('0' + (mm % 10));
    tstr[2] = ':';
    tstr[3] = (char)('0' + (ss / 10) % 10);
    tstr[4] = (char)('0' + (ss % 10));
    tstr[5] = 0;

    int cel = (now < celebrate_until);
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, cel ? rgb565(14, 48, 28) : COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, is_break ? "POMODORO BREAK" : "POMODORO FOCUS",
             is_break ? COL_GREEN : COL_ORANGE, COL_SLATE);
    gfx_text(122, 4, PLBL[preset_idx], COL_YELLOW, COL_SLATE);

    char sstr[14] = "S:"; fmt_u32(sstr + 2, sessions_done);
    gfx_text(184, 4, sstr, COL_CYAN, COL_SLATE);

    uint16_t accent = face_down_paused ? COL_RED : (running ? (is_break ? COL_GREEN : COL_ORANGE) : COL_YELLOW);
    gfx_round_rect(18, 22, 204, 52, 8, COL_SLATE);
    gfx_text_scaled(56, 33, tstr, accent, COL_TRANSPARENT, 4);

    // Segmented progress bar
    uint32_t done_ms = total_ms - remain_ms;
    int pw = (int)((done_ms * 200u) / total_ms);
    gfx_round_rect(18, 80, 204, 12, 4, COL_SLATE);
    if (pw > 3) gfx_round_rect(20, 82, pw, 8, 3, accent);

    char fstat[36] = "Total Focus: ";
    fmt_u32(fstat + 13, total_focus_min);
    int fl = 0; while (fstat[fl]) fl++;
    fstat[fl++] = 'm'; fstat[fl] = 0;

    if (cel) {
        gfx_text(20, 99, "SESSION COMPLETE! Take a breather!", COL_GREEN, rgb565(14, 48, 28));
    } else if (face_down_paused) {
        gfx_text(20, 99, "FACE-DOWN AUTO-PAUSED", COL_RED, COL_DARKBG);
    } else {
        gfx_text(20, 99, fstat, rgb565(175, 195, 215), COL_DARKBG);
        gfx_text(146, 99, running ? "RUNNING" : "PAUSED ", running ? COL_GREEN : COL_YELLOW, COL_DARKBG);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, running ? "[A]Pause Hold[A]Rst [B]Skip" : "[A]Start Hold[A]Brk [B]Preset", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
