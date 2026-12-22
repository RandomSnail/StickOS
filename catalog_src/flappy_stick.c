#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static float     by = 55.0f, vy = 0.0f;
static int       pipe_x[2] = {150, 275};
static int       pipe_gap[2] = {44, 62};
static int       scored[2] = {0, 0};
static uint32_t  score = 0, best = 0;
static int       dead = 0;
static uint32_t  rng = 0xF1A99123u;

static uint32_t rnd(void) {
    rng ^= sys_millis() * 1664525u + 1013904223u;
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void reset_game(void) {
    by = 55.0f; vy = 0.0f; score = 0; dead = 0;
    pipe_x[0] = 170; pipe_gap[0] = 48; scored[0] = 0;
    pipe_x[1] = 295; pipe_gap[1] = 66; scored[1] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    best = 0;
    int32_t fd = vfs_open("best.bin", VFS_MODE_READ);
    if (fd >= 0) { vfs_read(fd, &best, 4); vfs_close(fd); }
    reset_game();
    sys_log("flappy_stick.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (dead) {
        if (inp & INPUT_KEY1_CLICK) reset_game();
    } else {
        if (inp & INPUT_KEY1_CLICK) {
            vy = -3.6f;
            audio_tone(980, 22);
        }
        vy += 0.28f;
        if (vy > 4.2f) vy = 4.2f;
        by += vy;
        if (by < 16.0f) { by = 16.0f; vy = 0.0f; }
        if (by > 114.0f) { dead = 1; audio_tone(240, 120); }

        for (int i = 0; i < 2; ++i) {
            pipe_x[i] -= 2;
            if (pipe_x[i] < -26) {
                pipe_x[i] = 246;
                pipe_gap[i] = 36 + (int)(rnd() % 48);
                scored[i] = 0;
            }
            if (!scored[i] && pipe_x[i] + 22 < 52) {
                scored[i] = 1;
                score++;
                if (score > best) {
                    best = score;
                    int32_t fd = vfs_open("best.bin", VFS_MODE_WRITE);
                    if (fd >= 0) { vfs_write(fd, &best, 4); vfs_close(fd); }
                }
                audio_tone(1500, 30);
            }
            // Collision with bird at x=52..62, y=by..by+8
            if (pipe_x[i] < 62 && (pipe_x[i] + 22) > 52) {
                if ((int)by < (pipe_gap[i] - 20) || (int)by + 8 > (pipe_gap[i] + 20)) {
                    dead = 1; audio_tone(240, 120);
                }
            }
        }
    }

    // Sky background
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, rgb565(18, 42, 78));
    gfx_rect(0, 0, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 3, "FLAPPY STICK", COL_YELLOW, COL_SLATE);

    char sb[16] = "SCR:"; fmt_u32(sb + 4, score);
    gfx_text(108, 3, sb, COL_WHITE, COL_SLATE);
    char bb[16] = "HI:"; fmt_u32(bb + 3, best);
    gfx_text(182, 3, bb, COL_CYAN, COL_SLATE);

    // Green pipes
    for (int i = 0; i < 2; ++i) {
        int top_h = (pipe_gap[i] - 20) - 14;
        if (top_h > 0) gfx_rect(pipe_x[i], 14, 22, top_h, COL_GREEN);
        int bot_y = pipe_gap[i] + 20;
        int bot_h = 122 - bot_y;
        if (bot_h > 0) gfx_rect(pipe_x[i], bot_y, 22, bot_h, COL_GREEN);
    }

    // Bird
    gfx_round_rect(52, (int)by, 11, 9, 3, COL_YELLOW);
    gfx_rect(60, (int)by + 2, 3, 2, COL_ORANGE);
    gfx_rect(58, (int)by + 2, 2, 2, COL_BLACK);

    // Ground strip
    gfx_rect(0, 122, STICKOS_FB_W, 13, rgb565(65, 110, 40));
    gfx_text(6, 124, "[A] Flap  |  Hold [B] Exit", COL_WHITE, rgb565(65, 110, 40));

    if (dead) {
        gfx_round_rect(44, 42, 152, 44, 6, rgb565(130, 25, 25));
        gfx_text_scaled(66, 48, "CRASHED!", COL_WHITE, COL_TRANSPARENT, 2);
        gfx_text(66, 70, "Press [A] to Retry", COL_YELLOW, rgb565(130, 25, 25));
    }
    gfx_present();
    sys_yield();
}
