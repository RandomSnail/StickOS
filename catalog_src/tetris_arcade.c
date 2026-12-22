#include "../apps_demo/include/stickos_v1.h"

#define BW 10
#define BH 15
#define CS 8

// 7 Tetrominoes encoded as 4x4 bitmasks
static const uint16_t SHAPES[7] = {
    0x0F00, // I
    0x0660, // O
    0x0E40, // T
    0x06C0, // S
    0x0C60, // Z
    0x0E20, // J
    0x0E80  // L
};
static const uint16_t SCOLS[8] = {
    COL_BLACK, COL_CYAN, COL_YELLOW, COL_MAGENTA,
    COL_GREEN, COL_RED, COL_BLUE, COL_ORANGE
};

static uint16_t* fb = 0;
static uint8_t   board[BH][BW];
static int       px = 3, py = 0, ptype = 0, prot = 0;
static uint32_t  score = 0, best = 0;
static int       dead = 0;
static uint32_t  last_drop_ms = 0, last_tilt_ms = 0, rng = 0x51A7E123u;

static uint32_t rnd(void) {
    rng ^= sys_millis() * 2654435761u;
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}

static int cell_of(int t, int r, int x, int y) {
    int rx = x, ry = y;
    if (r == 1)      { rx = y; ry = 3 - x; }
    else if (r == 2) { rx = 3 - x; ry = 3 - y; }
    else if (r == 3) { rx = 3 - y; ry = x; }
    return (SHAPES[t] >> (15 - (ry * 4 + rx))) & 1;
}

static int fits(int t, int r, int nx, int ny) {
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            if (cell_of(t, r, x, y)) {
                int gx = nx + x, gy = ny + y;
                if (gx < 0 || gx >= BW || gy >= BH) return 0;
                if (gy >= 0 && board[gy][gx]) return 0;
            }
    return 1;
}

static void spawn_piece(void) {
    ptype = (int)(rnd() % 7);
    prot = 0; px = 3; py = -1;
    if (!fits(ptype, prot, px, py + 1)) { dead = 1; audio_tone(240, 140); }
}

static void lock_piece(void) {
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            if (cell_of(ptype, prot, x, y)) {
                int gx = px + x, gy = py + y;
                if (gy >= 0 && gy < BH && gx >= 0 && gx < BW) board[gy][gx] = (uint8_t)(ptype + 1);
            }
    int cleared = 0;
    for (int y = BH - 1; y >= 0; --y) {
        int full = 1;
        for (int x = 0; x < BW; ++x) if (!board[y][x]) { full = 0; break; }
        if (full) {
            cleared++;
            for (int yy = y; yy > 0; --yy)
                for (int x = 0; x < BW; ++x) board[yy][x] = board[yy - 1][x];
            for (int x = 0; x < BW; ++x) board[0][x] = 0;
            y++;
        }
    }
    if (cleared > 0) {
        score += (uint32_t)(cleared * 100);
        if (score > best) {
            best = score;
            int32_t fd = vfs_open("best.bin", VFS_MODE_WRITE);
            if (fd >= 0) { vfs_write(fd, &best, 4); vfs_close(fd); }
        }
        audio_tone(1560, 60);
    } else {
        score += 5;
        audio_tone(780, 18);
    }
    spawn_piece();
}

static void reset_game(void) {
    for (int y = 0; y < BH; ++y)
        for (int x = 0; x < BW; ++x) board[y][x] = 0;
    score = 0; dead = 0;
    last_drop_ms = sys_millis();
    spawn_piece();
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
    best = 0;
    int32_t fd = vfs_open("best.bin", VFS_MODE_READ);
    if (fd >= 0) { vfs_read(fd, &best, 4); vfs_close(fd); }
    reset_game();
    sys_log("tetris_arcade.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (dead) {
        if (inp & INPUT_KEY1_CLICK) reset_game();
    } else {
        if (inp & INPUT_KEY1_CLICK) {
            int nr = (prot + 1) & 3;
            if (fits(ptype, nr, px, py)) prot = nr;
        }
        if (inp & INPUT_KEY2_CLICK) {
            while (fits(ptype, prot, px, py + 1)) py++;
            lock_piece();
        }
        float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
        input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
        if ((now - last_tilt_ms) >= 135u) {
            if (ay > 0.30f && fits(ptype, prot, px + 1, py)) { px++; last_tilt_ms = now; }
            else if (ay < -0.30f && fits(ptype, prot, px - 1, py)) { px--; last_tilt_ms = now; }
        }
        uint32_t drop_ms = score > 800 ? 220u : 420u;
        if ((now - last_drop_ms) >= drop_ms) {
            last_drop_ms = now;
            if (fits(ptype, prot, px, py + 1)) py++;
            else lock_piece();
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    // Board on left (80x120 at x=12, y=6)
    int bx = 12, by = 6;
    gfx_rect(bx - 2, by - 2, BW * CS + 4, BH * CS + 4, rgb565(45, 70, 100));
    gfx_rect(bx, by, BW * CS, BH * CS, COL_BLACK);

    for (int y = 0; y < BH; ++y)
        for (int x = 0; x < BW; ++x)
            if (board[y][x]) gfx_rect(bx + x * CS, by + y * CS, CS - 1, CS - 1, SCOLS[board[y][x]]);

    if (!dead) {
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                if (cell_of(ptype, prot, x, y) && (py + y) >= 0)
                    gfx_rect(bx + (px + x) * CS, by + (py + y) * CS, CS - 1, CS - 1, SCOLS[ptype + 1]);
    }

    // Side HUD on right
    gfx_text_scaled(106, 8, "TETRIS", COL_CYAN, COL_TRANSPARENT, 2);
    gfx_round_rect(104, 30, 128, 36, 5, COL_SLATE);
    char ss[16]; fmt_u32(ss, score);
    gfx_text(112, 34, "SCORE:", rgb565(160, 185, 205), COL_SLATE);
    gfx_text_scaled(112, 46, ss, COL_YELLOW, COL_TRANSPARENT, 2);

    gfx_round_rect(104, 72, 128, 28, 5, COL_SLATE);
    char bs[18] = "BEST: "; fmt_u32(bs + 6, best);
    gfx_text(112, 82, bs, COL_GREEN, COL_SLATE);

    gfx_text(104, 106, "Tilt:Move [A]Rot", rgb565(175, 195, 215), COL_DARKBG);
    gfx_text(104, 118, "[B]Drop  HoldB:X", rgb565(175, 195, 215), COL_DARKBG);

    if (dead) {
        gfx_round_rect(36, 42, 168, 44, 6, rgb565(130, 20, 25));
        gfx_text_scaled(58, 48, "GAME OVER", COL_WHITE, COL_TRANSPARENT, 2);
        gfx_text(64, 70, "Press [A] to Retry", COL_YELLOW, rgb565(130, 20, 25));
    }
    gfx_present();
    sys_yield();
}
