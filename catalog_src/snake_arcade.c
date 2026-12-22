#include "../apps_demo/include/stickos_v1.h"

#define GRID_W 24
#define GRID_H 11
#define CELL   10
#define MAX_LEN 120

static uint16_t* fb = 0;
static int8_t    sx[MAX_LEN], sy[MAX_LEN];
static int       slen = 4;
static int       dir = 0; // 0=R, 1=D, 2=L, 3=U
static int8_t    fx = 14, fy = 5;
static uint32_t  score = 0, best = 0;
static int       dead = 0;
static uint32_t  last_step_ms = 0;
static uint32_t  rng = 0xCAFEBABEu;

static uint32_t rnd(void) {
    rng ^= sys_millis() * 1103515245u + 12345u;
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

static void spawn_food(void) {
    fx = (int8_t)(rnd() % GRID_W);
    fy = (int8_t)(rnd() % GRID_H);
}

static void reset_game(void) {
    slen = 4; dir = 0; score = 0; dead = 0;
    for (int i = 0; i < slen; ++i) { sx[i] = (int8_t)(8 - i); sy[i] = 5; }
    spawn_food();
    last_step_ms = sys_millis();
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    best = 0;
    int32_t fd = vfs_open("best.bin", VFS_MODE_READ);
    if (fd >= 0) { vfs_read(fd, &best, 4); vfs_close(fd); }
    reset_game();
    sys_log("snake_arcade.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (dead) {
        if (inp & INPUT_KEY1_CLICK) reset_game();
    } else {
        // Button steer: [A]=Turn Left, [B]=Turn Right
        if (inp & INPUT_KEY1_CLICK) dir = (dir + 3) & 3;
        if (inp & INPUT_KEY2_CLICK) dir = (dir + 1) & 3;

        // Also support BMI270 tilt steer!
        float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
        input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
        float aax = ax < 0 ? -ax : ax;
        float aay = ay < 0 ? -ay : ay;
        if (aay > 0.38f && aay > aax) {
            int want = (ay > 0) ? 0 : 2;
            if (((want + 2) & 3) != dir) dir = want;
        } else if (aax > 0.38f && aax > aay) {
            int want = (ax > 0) ? 1 : 3;
            if (((want + 2) & 3) != dir) dir = want;
        }

        uint32_t step_ms = (score > 12) ? 95u : (145u - score * 4u);
        if (now - last_step_ms >= step_ms) {
            last_step_ms = now;
            int8_t nx = sx[0], ny = sy[0];
            if (dir == 0) nx++;
            else if (dir == 1) ny++;
            else if (dir == 2) nx--;
            else ny--;

            if (nx < 0) nx = GRID_W - 1;
            if (nx >= GRID_W) nx = 0;
            if (ny < 0) ny = GRID_H - 1;
            if (ny >= GRID_H) ny = 0;

            for (int i = 0; i < slen - 1; ++i) {
                if (sx[i] == nx && sy[i] == ny) { dead = 1; audio_tone(260, 140); break; }
            }
            if (!dead) {
                int ate = (nx == fx && ny == fy);
                if (ate && slen < MAX_LEN - 1) slen++;
                for (int i = slen - 1; i > 0; --i) { sx[i] = sx[i - 1]; sy[i] = sy[i - 1]; }
                sx[0] = nx; sy[0] = ny;
                if (ate) {
                    score++;
                    if (score > best) {
                        best = score;
                        int32_t fd = vfs_open("best.bin", VFS_MODE_WRITE);
                        if (fd >= 0) { vfs_write(fd, &best, 4); vfs_close(fd); }
                    }
                    audio_tone(1480, 35);
                    spawn_food();
                }
            }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 3, "SNAKE ARCADE", COL_GREEN, COL_SLATE);

    char sb[24] = "SCR:";
    fmt_u32(sb + 4, score);
    gfx_text(104, 3, sb, COL_YELLOW, COL_SLATE);

    char bb[24] = "HI:";
    fmt_u32(bb + 3, best);
    gfx_text(176, 3, bb, COL_CYAN, COL_SLATE);

    // Arena background (240x110 at y=15)
    gfx_rect(0, 15, 240, 110, rgb565(8, 14, 22));
    gfx_round_rect(fx * CELL + 1, 15 + fy * CELL + 1, CELL - 2, CELL - 2, 3, COL_RED);
    for (int i = slen - 1; i >= 0; --i) {
        uint16_t col = (i == 0) ? COL_YELLOW : COL_GREEN;
        gfx_round_rect(sx[i] * CELL + 1, 15 + sy[i] * CELL + 1, CELL - 2, CELL - 2, 2, col);
    }

    if (dead) {
        gfx_round_rect(44, 42, 152, 48, 6, rgb565(120, 20, 25));
        gfx_text_scaled(66, 50, "GAME OVER", COL_WHITE, COL_TRANSPARENT, 2);
        gfx_text(68, 72, "Press [A] to Retry", COL_YELLOW, rgb565(120, 20, 25));
    }

    gfx_rect(0, 125, STICKOS_FB_W, 10, COL_SLATE);
    gfx_text(4, 126, "Tilt or [A]Left [B]Right | Hold[B]Exit", rgb565(180, 200, 220), COL_SLATE);
    gfx_present();
    sys_yield();
}
