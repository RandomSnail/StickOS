#include "../apps_demo/include/stickos_v1.h"

#define COLS 7
#define ROWS 3

static uint16_t* fb = 0;
static uint8_t   alive[ROWS][COLS];
static int       ax_off = 16, ay_off = 20, adir = 2;
static int       px = 112;
static int       bx = -1, by = -1; // Player laser
static int       ex = -1, ey = -1; // Enemy bomb
static uint32_t  score = 0, best = 0;
static int       wave = 1, dead = 0;
static uint32_t  frame = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void spawn_wave(void) {
    for (int r = 0; r < ROWS; ++r)
        for (int c = 0; c < COLS; ++c) alive[r][c] = 1;
    ax_off = 18; ay_off = 20; adir = 2;
    bx = -1; ex = -1;
}

static void reset_game(void) {
    score = 0; wave = 1; dead = 0; px = 112;
    spawn_wave();
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    best = 0; frame = 0;
    int32_t fd = vfs_open("best.bin", VFS_MODE_READ);
    if (fd >= 0) { vfs_read(fd, &best, 4); vfs_close(fd); }
    reset_game();
    sys_log("space_invaders.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    frame++;
    uint32_t inp = input_poll();

    if (dead) {
        if (inp & INPUT_KEY1_CLICK) reset_game();
    } else {
        float iax = 0, iay = 0, iaz = 1, gx = 0, gy = 0, gz = 0;
        input_imu_read(&iax, &iay, &iaz, &gx, &gy, &gz);
        px += (int)(iay * 7.5f);
        if (inp & INPUT_KEY2_CLICK) px = (px + 34) % 216;
        if (px < 8) px = 8; if (px > 214) px = 214;

        if ((inp & INPUT_KEY1_CLICK) && bx < 0) {
            bx = px + 8; by = 104;
            audio_tone(1400, 20);
        }

        // Move player laser
        if (bx >= 0) {
            by -= 6;
            if (by < 16) bx = -1;
        }

        // Move alien formation
        if ((frame % 5) == 0) {
            ax_off += adir;
            if (ax_off < 8 || ax_off > 46) {
                adir = -adir;
                ay_off += 5;
            }
        }

        // Check laser hits & remaining aliens
        int left = 0;
        for (int r = 0; r < ROWS; ++r) {
            for (int c = 0; c < COLS; ++c) {
                if (!alive[r][c]) continue;
                left++;
                int rx = ax_off + c * 26;
                int ry = ay_off + r * 14;
                if (ry >= 98) { dead = 1; audio_tone(220, 140); }
                if (bx >= rx && bx <= rx + 16 && by >= ry && by <= ry + 10) {
                    alive[r][c] = 0;
                    bx = -1;
                    score += 20;
                    if (score > best) {
                        best = score;
                        int32_t fd = vfs_open("best.bin", VFS_MODE_WRITE);
                        if (fd >= 0) { vfs_write(fd, &best, 4); vfs_close(fd); }
                    }
                    audio_tone(880, 25);
                }
            }
        }
        if (left == 0) {
            wave++;
            audio_tone(1760, 80);
            spawn_wave();
        }

        // Occasional enemy bomb
        if (ex < 0 && (frame % 28) == 0) {
            int col = (int)((frame / 7) % COLS);
            for (int r = ROWS - 1; r >= 0; --r) {
                if (alive[r][col]) {
                    ex = ax_off + col * 26 + 8;
                    ey = ay_off + r * 14 + 10;
                    break;
                }
            }
        }
        if (ex >= 0) {
            ey += 3;
            if (ey > 118) ex = -1;
            else if (ex >= px && ex <= px + 18 && ey >= 106) {
                dead = 1; audio_tone(220, 140);
            }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 3, "INVADERS", COL_GREEN, COL_SLATE);
    char sb[16] = "S:"; fmt_u32(sb + 2, score);
    gfx_text(74, 3, sb, COL_YELLOW, COL_SLATE);
    char wb[12] = "W"; fmt_u32(wb + 1, (uint32_t)wave);
    gfx_text(142, 3, wb, COL_CYAN, COL_SLATE);
    char bb[16] = "HI:"; fmt_u32(bb + 3, best);
    gfx_text(178, 3, bb, COL_ORANGE, COL_SLATE);

    // Draw aliens
    static const uint16_t RCOLS[3] = {COL_MAGENTA, COL_CYAN, COL_GREEN};
    for (int r = 0; r < ROWS; ++r) {
        for (int c = 0; c < COLS; ++c) {
            if (!alive[r][c]) continue;
            int rx = ax_off + c * 26, ry = ay_off + r * 14;
            gfx_round_rect(rx, ry, 16, 9, 2, RCOLS[r]);
            gfx_rect(rx + 3, ry + 3, 3, 2, COL_BLACK);
            gfx_rect(rx + 10, ry + 3, 3, 2, COL_BLACK);
        }
    }

    // Player laser & enemy bomb
    if (bx >= 0) gfx_rect(bx, by, 2, 7, COL_YELLOW);
    if (ex >= 0) gfx_rect(ex, ey, 3, 6, COL_RED);

    // Player ship
    gfx_round_rect(px, 108, 18, 7, 2, COL_WHITE);
    gfx_rect(px + 7, 104, 4, 4, COL_CYAN);

    if (dead) {
        gfx_round_rect(44, 42, 152, 44, 6, rgb565(130, 20, 25));
        gfx_text_scaled(66, 48, "GAME OVER", COL_WHITE, COL_TRANSPARENT, 2);
        gfx_text(66, 70, "Press [A] to Retry", COL_YELLOW, rgb565(130, 20, 25));
    }

    gfx_rect(0, 122, STICKOS_FB_W, 13, COL_SLATE);
    gfx_text(4, 124, "Tilt/[B]Move  [A]Fire  Hold[B]Exit", rgb565(180, 200, 220), COL_SLATE);
    gfx_present();
    sys_yield();
}
