#include "../apps_demo/include/stickos_v1.h"

// Polished Snake Arcade: Safe Food Spawning + Golden Bonus Apple + Walls/Wrap + Tilt Toggle
#define GRID_W  24
#define GRID_H  11
#define CELL    10
#define MAX_LEN 140

static uint16_t* fb = 0;
static int8_t    sx[MAX_LEN], sy[MAX_LEN];
static int       slen = 4;
static int       dir = 0; // 0=R, 1=D, 2=L, 3=U
static int8_t    fx = 14, fy = 5;
static int8_t    gx_a = -1, gy_a = -1; // Golden bonus apple
static uint32_t  gold_until = 0;
static uint32_t  score = 0, best = 0;
static int       dead = 0;
static int       walls_mode = 0; // 0=WRAP, 1=WALLS
static int       tilt_steer = 0; // 0=Buttons-only (precise!), 1=Tilt+Buttons
static uint32_t  last_step_ms = 0;
static uint32_t  rng = 0xCAFEBABEu;

static uint32_t rnd(void) {
    rng ^= sys_trng() ^ (sys_millis() * 1103515245u + 12345u);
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

static int on_snake(int8_t x, int8_t y) {
    for (int i = 0; i < slen; ++i) if (sx[i] == x && sy[i] == y) return 1;
    return 0;
}

static void spawn_food(void) {
    for (int tries = 0; tries < 80; ++tries) {
        int8_t cx = (int8_t)(rnd() % GRID_W);
        int8_t cy = (int8_t)(rnd() % GRID_H);
        if (!on_snake(cx, cy) && !(cx == gx_a && cy == gy_a)) { fx = cx; fy = cy; return; }
    }
}

static void maybe_spawn_gold(uint32_t now) {
    if (gx_a >= 0 || (rnd() % 4u) != 0) return;
    for (int tries = 0; tries < 40; ++tries) {
        int8_t cx = (int8_t)(rnd() % GRID_W);
        int8_t cy = (int8_t)(rnd() % GRID_H);
        if (!on_snake(cx, cy) && !(cx == fx && cy == fy)) {
            gx_a = cx; gy_a = cy; gold_until = now + 7000u; return;
        }
    }
}

static void reset_game(void) {
    slen = 4; dir = 0; score = 0; dead = 0; gx_a = -1; gy_a = -1;
    for (int i = 0; i < slen; ++i) { sx[i] = (int8_t)(8 - i); sy[i] = 5; }
    spawn_food();
    last_step_ms = sys_millis();
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    best = 0; walls_mode = 0; tilt_steer = 0;
    int32_t fd = vfs_open("best.bin", VFS_MODE_READ);
    if (fd >= 0) { vfs_read(fd, &best, 4); vfs_close(fd); }
    reset_game();
    sys_log("snake_arcade.wasm initialized (gold apple + wrap/walls + tilt toggle)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (dead) {
        if (inp & INPUT_KEY1_CLICK) reset_game();
        if (inp & INPUT_KEY2_CLICK) { walls_mode = !walls_mode; audio_tone(1100, 25); }
    } else {
        if (inp & INPUT_KEY1_LONG) {
            tilt_steer = !tilt_steer;
            audio_tone(tilt_steer ? 1400 : 900, 30);
        } else {
            if (inp & INPUT_KEY1_CLICK) dir = (dir + 3) & 3; // Turn Left
            if (inp & INPUT_KEY2_CLICK) dir = (dir + 1) & 3; // Turn Right
        }

        if (tilt_steer) {
            float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
            input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
            float aax = ax < 0 ? -ax : ax, aay = ay < 0 ? -ay : ay;
            if (aay > 0.42f && aay > aax) {
                int want = (ay > 0) ? 0 : 2;
                if (((want + 2) & 3) != dir) dir = want;
            } else if (aax > 0.42f && aax > aay) {
                int want = (ax > 0) ? 1 : 3;
                if (((want + 2) & 3) != dir) dir = want;
            }
        }

        if (gx_a >= 0 && now > gold_until) { gx_a = -1; gy_a = -1; }

        uint32_t step_ms = (score > 20) ? 85u : (145u - score * 3u);
        if (now - last_step_ms >= step_ms) {
            last_step_ms = now;
            int8_t nx = sx[0], ny = sy[0];
            if (dir == 0) nx++; else if (dir == 1) ny++; else if (dir == 2) nx--; else ny--;

            if (walls_mode) {
                if (nx < 0 || nx >= GRID_W || ny < 0 || ny >= GRID_H) {
                    dead = 1; audio_tone(240, 140);
                }
            } else {
                if (nx < 0) nx = GRID_W - 1;
                if (nx >= GRID_W) nx = 0;
                if (ny < 0) ny = GRID_H - 1;
                if (ny >= GRID_H) ny = 0;
            }

            if (!dead) {
                for (int i = 0; i < slen - 1; ++i) {
                    if (sx[i] == nx && sy[i] == ny) { dead = 1; audio_tone(240, 140); break; }
                }
            }
            if (!dead) {
                int ate_norm = (nx == fx && ny == fy);
                int ate_gold = (gx_a >= 0 && nx == gx_a && ny == gy_a);
                if ((ate_norm || ate_gold) && slen < MAX_LEN - 1) slen++;
                for (int i = slen - 1; i > 0; --i) { sx[i] = sx[i - 1]; sy[i] = sy[i - 1]; }
                sx[0] = nx; sy[0] = ny;
                if (ate_norm || ate_gold) {
                    score += ate_gold ? 3u : 1u;
                    if (score > best) {
                        best = score;
                        int32_t fd = vfs_open("best.bin", VFS_MODE_WRITE);
                        if (fd >= 0) { vfs_write(fd, &best, 4); vfs_close(fd); }
                    }
                    audio_tone(ate_gold ? 1860 : 1440, ate_gold ? 55 : 30);
                    if (ate_gold) { gx_a = -1; gy_a = -1; }
                    else { spawn_food(); maybe_spawn_gold(now); }
                }
            }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 3, walls_mode ? "SNAKE WALL" : "SNAKE WRAP", walls_mode ? COL_ORANGE : COL_GREEN, COL_SLATE);

    char sb[16] = "S:"; fmt_u32(sb + 2, score);
    gfx_text(74, 3, sb, COL_YELLOW, COL_SLATE);
    char bb[16] = "HI:"; fmt_u32(bb + 3, best);
    gfx_text(122, 3, bb, COL_CYAN, COL_SLATE);
    gfx_text(184, 3, tilt_steer ? "TILT" : "BTNS", tilt_steer ? COL_MAGENTA : COL_WHITE, COL_SLATE);

    // Arena with subtle checkerboard + optional red wall border
    gfx_rect(0, 14, 240, 110, rgb565(7, 13, 21));
    if (walls_mode) {
        gfx_rect(0, 14, 240, 2, COL_RED); gfx_rect(0, 122, 240, 2, COL_RED);
        gfx_rect(0, 14, 2, 110, COL_RED); gfx_rect(238, 14, 2, 110, COL_RED);
    }

    // Normal red apple + blinking golden bonus apple
    gfx_round_rect(fx * CELL + 1, 14 + fy * CELL + 1, CELL - 2, CELL - 2, 3, COL_RED);
    gfx_rect(fx * CELL + 4, 14 + fy * CELL, 2, 2, COL_GREEN);
    if (gx_a >= 0 && ((now / 140u) & 1u)) {
        gfx_round_rect(gx_a * CELL + 1, 14 + gy_a * CELL + 1, CELL - 2, CELL - 2, 3, COL_YELLOW);
    }

    for (int i = slen - 1; i >= 0; --i) {
        uint16_t col = (i == 0) ? COL_YELLOW : ((i & 1) ? COL_GREEN : rgb565(18, 175, 85));
        gfx_round_rect(sx[i] * CELL + 1, 14 + sy[i] * CELL + 1, CELL - 2, CELL - 2, 2, col);
    }
    // Snake eyes on head
    int hx = sx[0] * CELL, hy = 14 + sy[0] * CELL;
    gfx_rect(hx + (dir == 2 ? 2 : 6), hy + 2, 2, 2, COL_BLACK);
    gfx_rect(hx + (dir == 2 ? 2 : 6), hy + 6, 2, 2, COL_BLACK);

    if (dead) {
        gfx_round_rect(36, 40, 168, 52, 6, rgb565(115, 20, 28));
        gfx_text_scaled(62, 46, "GAME OVER", COL_WHITE, COL_TRANSPARENT, 2);
        gfx_text(48, 68, "[A] Retry  [B] Wrap/Walls", COL_YELLOW, rgb565(115, 20, 28));
    }

    gfx_rect(0, 125, STICKOS_FB_W, 10, COL_SLATE);
    gfx_text(4, 126, "[A]Left [B]Right Hold[A]Tilt/Btn", rgb565(180, 200, 220), COL_SLATE);
    gfx_present();
    sys_yield();
}
