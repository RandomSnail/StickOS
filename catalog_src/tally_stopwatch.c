#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       mode = 0; // 0 = Tally Counter, 1 = Lap Stopwatch
static uint32_t  tally = 0;
static int       sw_running = 0;
static uint32_t  sw_elapsed_ms = 0;
static uint32_t  sw_last_ms = 0;
static uint32_t  laps[3] = {0, 0, 0};
static int       lap_cnt = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void fmt_time(char* out, uint32_t ms) {
    uint32_t cs = (ms / 10u) % 100u;
    uint32_t s  = (ms / 1000u) % 60u;
    uint32_t m  = (ms / 60000u) % 100u;
    out[0] = (char)('0' + (m / 10));
    out[1] = (char)('0' + (m % 10));
    out[2] = ':';
    out[3] = (char)('0' + (s / 10));
    out[4] = (char)('0' + (s % 10));
    out[5] = '.';
    out[6] = (char)('0' + (cs / 10));
    out[7] = (char)('0' + (cs % 10));
    out[8] = 0;
}

static void save_tally(void) {
    int32_t fd = vfs_open("tally.bin", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, &tally, 4); vfs_close(fd); }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; tally = 0;
    sw_running = 0; sw_elapsed_ms = 0; lap_cnt = 0;
    sw_last_ms = sys_millis();
    int32_t fd = vfs_open("tally.bin", VFS_MODE_READ);
    if (fd >= 0) { vfs_read(fd, &tally, 4); vfs_close(fd); }
    sys_log("tally_stopwatch.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t dt = now - sw_last_ms;
    sw_last_ms = now;
    if (sw_running && dt < 1000u) sw_elapsed_ms += dt;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        mode = 1 - mode;
    }

    if (mode == 0) {
        if (inp & INPUT_KEY1_CLICK) {
            tally++;
            save_tally();
            audio_tone(1320, 25);
        }
        if (inp & INPUT_KEY1_LONG) {
            tally = 0;
            save_tally();
            audio_tone(520, 60);
        }
    } else {
        if (inp & INPUT_KEY1_CLICK) {
            if (!sw_running) {
                sw_running = 1;
                audio_tone(1100, 35);
            } else {
                // Record lap on click while running!
                for (int i = 2; i > 0; --i) laps[i] = laps[i - 1];
                laps[0] = sw_elapsed_ms;
                if (lap_cnt < 3) lap_cnt++;
                audio_tone(1500, 25);
            }
        }
        if (inp & INPUT_KEY1_LONG) {
            if (sw_running) {
                sw_running = 0;
                audio_tone(700, 50);
            } else {
                sw_elapsed_ms = 0;
                lap_cnt = 0;
                audio_tone(500, 60);
            }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, mode == 0 ? "TALLY COUNTER" : "LAP STOPWATCH", COL_CYAN, COL_SLATE);
    gfx_text(176, 4, "[B]Switch", COL_YELLOW, COL_SLATE);

    if (mode == 0) {
        gfx_round_rect(22, 26, 196, 62, 8, COL_SLATE);
        char tb[16]; fmt_u32(tb, tally);
        int len = 0; while (tb[len]) len++;
        gfx_text_scaled(120 - len * 12, 43, tb, COL_GREEN, COL_TRANSPARENT, 4);
        gfx_text(34, 98, "Saved automatically to VFS", rgb565(150, 175, 200), COL_DARKBG);
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]+1 Hold[A]Zero [B]Watch Hold[B]X", COL_WHITE, COL_SLATE);
    } else {
        char ts[12]; fmt_time(ts, sw_elapsed_ms);
        gfx_round_rect(14, 22, 212, 42, 7, COL_SLATE);
        gfx_text_scaled(26, 32, ts, sw_running ? COL_GREEN : COL_YELLOW, COL_TRANSPARENT, 3);

        for (int i = 0; i < lap_cnt; ++i) {
            char lb[24] = "LAP 1: ";
            lb[4] = (char)('1' + i);
            fmt_time(lb + 7, laps[i]);
            gfx_text(18, 70 + i * 14, lb, COL_CYAN, COL_DARKBG);
        }
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]Go/Lap Hold[A]Stop/Rst [B]Tally", COL_WHITE, COL_SLATE);
    }
    gfx_present();
    sys_yield();
}
