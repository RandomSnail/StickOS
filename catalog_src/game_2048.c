#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static uint16_t  grid[4][4];
static int       dir_idx = 0; // 0=RIGHT, 1=DOWN, 2=LEFT, 3=UP
static uint32_t  score = 0, best = 0;
static uint32_t  rng = 0x2048BEEFu;

static const char* DIR_STR[4] = {"RIGHT >", "DOWN  v", "LEFT  <", "UP    ^"};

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

static void spawn_tile(void) {
    int empty[16], cnt = 0;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (grid[r][c] == 0) empty[cnt++] = r * 4 + c;
    if (cnt == 0) return;
    int pick = empty[rnd() % (uint32_t)cnt];
    grid[pick / 4][pick % 4] = ((rnd() % 10u) == 0) ? 4 : 2;
}

static int slide_line(uint16_t ln[4]) {
    uint16_t orig[4] = {ln[0], ln[1], ln[2], ln[3]};
    uint16_t tmp[4] = {0, 0, 0, 0};
    int k = 0;
    for (int i = 0; i < 4; ++i) if (ln[i]) tmp[k++] = ln[i];
    for (int i = 0; i < 3; ++i) {
        if (tmp[i] && tmp[i] == tmp[i + 1]) {
            tmp[i] *= 2; score += tmp[i];
            tmp[i + 1] = 0;
        }
    }
    k = 0;
    for (int i = 0; i < 4; ++i) ln[i] = 0;
    for (int i = 0; i < 4; ++i) if (tmp[i]) ln[k++] = tmp[i];
    for (int i = 0; i < 4; ++i) if (ln[i] != orig[i]) return 1;
    return 0;
}

static void do_move(int d) {
    int moved = 0;
    for (int i = 0; i < 4; ++i) {
        uint16_t ln[4];
        if (d == 2) { // LEFT
            for (int j = 0; j < 4; ++j) ln[j] = grid[i][j];
            moved |= slide_line(ln);
            for (int j = 0; j < 4; ++j) grid[i][j] = ln[j];
        } else if (d == 0) { // RIGHT
            for (int j = 0; j < 4; ++j) ln[j] = grid[i][3 - j];
            moved |= slide_line(ln);
            for (int j = 0; j < 4; ++j) grid[i][3 - j] = ln[j];
        } else if (d == 3) { // UP
            for (int j = 0; j < 4; ++j) ln[j] = grid[j][i];
            moved |= slide_line(ln);
            for (int j = 0; j < 4; ++j) grid[j][i] = ln[j];
        } else { // DOWN
            for (int j = 0; j < 4; ++j) ln[j] = grid[3 - j][i];
            moved |= slide_line(ln);
            for (int j = 0; j < 4; ++j) grid[3 - j][i] = ln[j];
        }
    }
    if (moved) {
        spawn_tile();
        audio_tone(1100, 22);
        if (score > best) {
            best = score;
            int32_t fd = vfs_open("best.bin", VFS_MODE_WRITE);
            if (fd >= 0) { vfs_write(fd, &best, 4); vfs_close(fd); }
        }
    }
}

static uint16_t tile_col(uint16_t v) {
    if (v == 0)    return rgb565(30, 42, 58);
    if (v == 2)    return rgb565(70, 95, 125);
    if (v == 4)    return rgb565(40, 120, 140);
    if (v == 8)    return rgb565(220, 130, 40);
    if (v == 16)   return rgb565(225, 90, 45);
    if (v == 32)   return rgb565(215, 55, 55);
    if (v == 64)   return rgb565(180, 40, 140);
    return COL_YELLOW;
}

static void reset_game(void) {
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) grid[r][c] = 0;
    score = 0;
    spawn_tile(); spawn_tile();
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    best = 0; dir_idx = 0;
    int32_t fd = vfs_open("best.bin", VFS_MODE_READ);
    if (fd >= 0) { vfs_read(fd, &best, 4); vfs_close(fd); }
    reset_game();
    sys_log("game_2048.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) dir_idx = (dir_idx + 1) & 3;
    if (inp & INPUT_KEY1_CLICK) do_move(dir_idx);
    if (inp & INPUT_KEY1_LONG)  reset_game();

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    // 4x4 grid on left (120x120 at x=6, y=7)
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            int x = 6 + c * 30, y = 7 + r * 30;
            uint16_t v = grid[r][c];
            uint16_t bg = tile_col(v);
            gfx_round_rect(x, y, 27, 27, 4, bg);
            if (v > 0) {
                char s[8]; fmt_u32(s, v);
                int len = 0; while (s[len]) len++;
                gfx_text(x + 14 - len * 3, y + 10, s, v >= 128 ? COL_BLACK : COL_WHITE, bg);
            }
        }
    }

    // Side HUD on right
    gfx_text_scaled(136, 8, "2048", COL_YELLOW, COL_TRANSPARENT, 2);
    gfx_round_rect(134, 30, 100, 26, 4, rgb565(25, 85, 145));
    gfx_text(142, 39, DIR_STR[dir_idx], COL_WHITE, rgb565(25, 85, 145));

    char ss[16] = "SCR:"; fmt_u32(ss + 4, score);
    char bs[16] = "HI :"; fmt_u32(bs + 4, best);
    gfx_text(136, 66, ss, COL_CYAN, COL_DARKBG);
    gfx_text(136, 80, bs, COL_GREEN, COL_DARKBG);

    gfx_text(136, 100, "[A]Slide [B]Dir", rgb565(175, 195, 215), COL_DARKBG);
    gfx_text(136, 114, "HoldA:Rst B:Exit", rgb565(175, 195, 215), COL_DARKBG);
    gfx_present();
    sys_yield();
}
