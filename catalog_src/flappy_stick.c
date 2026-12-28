#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static float     by = 55.0f, vy = 0.0f;
static int       pipe_x[2] = {170, 295};
static int       pipe_gap[2] = {50, 66};
static int       scored[2] = {0, 0};
static uint32_t  score = 0, best = 0;
static int       dead = 0;
static int       diff = 1;  // 0=EASY, 1=NORMAL, 2=TURBO
static int       theme = 0; // 0=DAY, 1=SUNSET, 2=NEON NIGHT
static uint32_t  frame = 0;
static uint32_t  rng = 0xF1A99123u;

static const int   PIPE_SPD[3] = { 2, 2, 3 };
static const int   HALF_GAP[3] = { 24, 20, 17 };
static const char* DIFF_LBL[3] = { "EASY ", "NORM ", "TURBO" };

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
    by = 56.0f; vy = 0.0f; score = 0; dead = 0;
    pipe_x[0] = 176; pipe_gap[0] = 52; scored[0] = 0;
    pipe_x[1] = 302; pipe_gap[1] = 68; scored[1] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    best = 0; diff = 1; theme = 0; frame = 0;
    int32_t fd = vfs_open("best.bin", VFS_MODE_READ);
    if (fd >= 0) { vfs_read(fd, &best, 4); vfs_close(fd); }
    reset_game();
    sys_log("flappy_stick.wasm v2 initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();
    frame++;

    if (inp & INPUT_KEY1_LONG) {
        theme = (theme + 1) % 3;
        audio_tone(1100 + (uint32_t)theme * 160u, 18);
    }

    if (dead) {
        if (inp & INPUT_KEY2_CLICK) {
            diff = (diff + 1) % 3;
            audio_tone(880 + (uint32_t)diff * 180u, 20);
        }
        if (inp & INPUT_KEY1_CLICK) reset_game();
    } else {
        if (inp & INPUT_KEY2_CLICK) {
            diff = (diff + 1) % 3;
            audio_tone(880 + (uint32_t)diff * 180u, 18);
        }
        if (inp & INPUT_KEY1_CLICK) {
            vy = -3.45f;
            audio_tone(980, 18);
        }
        vy += 0.27f;
        if (vy > 4.2f) vy = 4.2f;
        by += vy;
        if (by < 15.0f) { by = 15.0f; vy = 0.0f; }
        if (by > 113.0f) { dead = 1; audio_tone(240, 110); }

        int hgap = HALF_GAP[diff];
        int spd = PIPE_SPD[diff];
        for (int i = 0; i < 2; ++i) {
            pipe_x[i] -= spd;
            if (pipe_x[i] < -26) {
                pipe_x[i] = 248;
                pipe_gap[i] = 36 + (int)(rnd() % 46);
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
                audio_tone(1520, 26);
            }
            if (pipe_x[i] < 62 && (pipe_x[i] + 22) > 52) {
                if ((int)by < (pipe_gap[i] - hgap) || (int)by + 8 > (pipe_gap[i] + hgap)) {
                    dead = 1; audio_tone(240, 110);
                }
            }
        }
    }

    // Sky & pipe palettes by theme
    uint16_t sky_col  = (theme == 0) ? rgb565(22, 68, 128) :
                        (theme == 1) ? rgb565(74, 34, 68)  : rgb565(8, 12, 26);
    uint16_t pipe_col = (theme == 2) ? rgb565(0, 200, 180) : rgb565(34, 175, 58);
    uint16_t lip_col  = (theme == 2) ? COL_CYAN            : rgb565(56, 220, 82);
    uint16_t gnd_col  = (theme == 1) ? rgb565(92, 52, 34)  :
                        (theme == 2) ? rgb565(24, 34, 58)  : rgb565(65, 112, 42);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, sky_col);

    // Subtle parallax clouds / stars
    for (int s = 0; s < 5; ++s) {
        int sx = (int)((240u - ((frame / 2u + (uint32_t)s * 53u) % 260u)));
        int sy = 24 + (s * 19) % 72;
        if (theme == 2) gfx_rect(sx, sy, 2, 2, COL_WHITE);
        else            gfx_round_rect(sx, sy, 20, 7, 3, theme == 0 ? rgb565(55, 108, 168) : rgb565(120, 62, 84));
    }

    // Top HUD
    gfx_rect(0, 0, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 3, "FLAPPY", COL_YELLOW, COL_SLATE);
    gfx_text(46, 3, DIFF_LBL[diff], diff == 2 ? COL_ORANGE : COL_GREEN, COL_SLATE);

    char sb[16] = "SCR:"; fmt_u32(sb + 4, score);
    gfx_text(98, 3, sb, COL_WHITE, COL_SLATE);
    char bb[16] = "HI:"; fmt_u32(bb + 3, best);
    gfx_text(178, 3, bb, COL_CYAN, COL_SLATE);

    // Pipes with protruding lip caps
    int hgap = HALF_GAP[diff];
    for (int i = 0; i < 2; ++i) {
        int top_end = pipe_gap[i] - hgap;
        int top_h = top_end - 14;
        if (top_h > 0) {
            gfx_rect(pipe_x[i], 14, 22, top_h, pipe_col);
            gfx_rect(pipe_x[i] - 2, top_end - 6, 26, 6, lip_col);
        }
        int bot_y = pipe_gap[i] + hgap;
        int bot_h = 122 - bot_y;
        if (bot_h > 0) {
            gfx_rect(pipe_x[i], bot_y, 22, bot_h, pipe_col);
            gfx_rect(pipe_x[i] - 2, bot_y, 26, 6, lip_col);
        }
    }

    // Animated bird with flapping wing
    int byi = (int)by;
    gfx_round_rect(52, byi, 12, 9, 3, COL_YELLOW);
    int wing_y = (vy < 0.0f) ? (byi + 5) : (byi + 1);
    gfx_rect(54, wing_y, 5, 3, COL_ORANGE);
    gfx_rect(62, byi + 3, 3, 2, COL_RED);
    gfx_rect(60, byi + 2, 2, 2, COL_BLACK);

    // Ground strip
    gfx_rect(0, 122, STICKOS_FB_W, 13, gnd_col);
    gfx_text(4, 124, "[A]Flap Hld[A]Sky [B]Spd Hld[B]X", COL_WHITE, gnd_col);

    if (dead) {
        gfx_round_rect(34, 36, 172, 56, 6, rgb565(120, 24, 28));
        gfx_text_scaled(56, 41, "CRASHED!", COL_WHITE, COL_TRANSPARENT, 2);

        const char* medal = (score >= 40) ? "PLATINUM" :
                            (score >= 25) ? "GOLD    " :
                            (score >= 12) ? "SILVER  " :
                            (score >= 5)  ? "BRONZE  " : "NO MEDAL";
        uint16_t mcol = (score >= 40) ? COL_CYAN :
                        (score >= 25) ? COL_YELLOW :
                        (score >= 12) ? COL_WHITE :
                        (score >= 5)  ? COL_ORANGE : rgb565(170, 170, 170);
        gfx_text(48, 63, "MEDAL:", COL_WHITE, rgb565(120, 24, 28));
        gfx_text(90, 63, medal, mcol, rgb565(120, 24, 28));
        gfx_text(48, 77, "[A] Retry  [B] Speed", COL_YELLOW, rgb565(120, 24, 28));
    }
    gfx_present();
    sys_yield();
}
