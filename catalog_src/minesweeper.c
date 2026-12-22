#include "../apps_demo/include/stickos_v1.h"

#define MW 8
#define MH 5
#define MINES 6

static uint16_t* fb = 0;
static uint8_t   mine[MH][MW];
static uint8_t   vis[MH][MW]; // 0=hidden, 1=open, 2=flagged
static uint8_t   adj[MH][MW];
static int       cx = 0, cy = 0, state = 0; // 0=play, 1=win, 2=boom
static uint32_t  rng = 0xB00B1E55u;

static uint32_t rnd(void) {
    rng ^= sys_millis() * 1664525u + 1013904223u;
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}

static void reset_board(void) {
    for (int r = 0; r < MH; ++r)
        for (int c = 0; c < MW; ++c) { mine[r][c] = 0; vis[r][c] = 0; adj[r][c] = 0; }
    int placed = 0;
    while (placed < MINES) {
        int r = (int)(rnd() % MH), c = (int)(rnd() % MW);
        if (!mine[r][c]) { mine[r][c] = 1; placed++; }
    }
    for (int r = 0; r < MH; ++r)
        for (int c = 0; c < MW; ++c) {
            uint8_t cnt = 0;
            for (int dr = -1; dr <= 1; ++dr)
                for (int dc = -1; dc <= 1; ++dc) {
                    int nr = r + dr, nc = c + dc;
                    if (nr >= 0 && nr < MH && nc >= 0 && nc < MW && mine[nr][nc]) cnt++;
                }
            adj[r][c] = cnt;
        }
    cx = 0; cy = 0; state = 0;
}

static void reveal(int r, int c) {
    if (r < 0 || r >= MH || c < 0 || c >= MW || vis[r][c] != 0) return;
    vis[r][c] = 1;
    if (mine[r][c]) { state = 2; audio_tone(240, 140); return; }
    if (adj[r][c] == 0) {
        for (int dr = -1; dr <= 1; ++dr)
            for (int dc = -1; dc <= 1; ++dc)
                if (dr || dc) reveal(r + dr, c + dc);
    }
    int safe_left = 0;
    for (int rr = 0; rr < MH; ++rr)
        for (int cc = 0; cc < MW; ++cc)
            if (!mine[rr][cc] && vis[rr][cc] != 1) safe_left++;
    if (safe_left == 0) { state = 1; audio_tone(1760, 100); }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    reset_board();
    sys_log("minesweeper.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (state != 0) {
        if (inp & INPUT_KEY1_CLICK) reset_board();
    } else {
        if (inp & INPUT_KEY2_CLICK) {
            cx++;
            if (cx >= MW) { cx = 0; cy = (cy + 1) % MH; }
        }
        if (inp & INPUT_KEY1_LONG) {
            if (vis[cy][cx] == 0) vis[cy][cx] = 2;
            else if (vis[cy][cx] == 2) vis[cy][cx] = 0;
            audio_tone(920, 25);
        } else if (inp & INPUT_KEY1_CLICK) {
            if (vis[cy][cx] == 0) {
                reveal(cy, cx);
                if (state == 0) audio_tone(1250, 20);
            }
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "MINESWEEPER", COL_CYAN, COL_SLATE);
    gfx_text(146, 4, state == 1 ? "CLEARED!" : (state == 2 ? "BOOM!" : "6 MINES"),
             state == 1 ? COL_GREEN : (state == 2 ? COL_RED : COL_YELLOW), COL_SLATE);

    static const uint16_t NCOLS[6] = {COL_WHITE, COL_CYAN, COL_GREEN, COL_YELLOW, COL_ORANGE, COL_RED};
    for (int r = 0; r < MH; ++r) {
        for (int c = 0; c < MW; ++c) {
            int x = 12 + c * 27, y = 20 + r * 19;
            int sel = (r == cy && c == cx);
            uint16_t bg = COL_SLATE;
            if (vis[r][c] == 1)      bg = mine[r][c] ? COL_RED : rgb565(18, 28, 42);
            else if (vis[r][c] == 2) bg = rgb565(120, 50, 20);
            if (sel && state == 0)   bg = rgb565(35, 95, 165);

            gfx_round_rect(x, y, 24, 16, 3, bg);
            if (vis[r][c] == 2) {
                gfx_text(x + 9, y + 4, "F", COL_YELLOW, bg);
            } else if (vis[r][c] == 1 || (state == 2 && mine[r][c])) {
                if (mine[r][c]) {
                    gfx_text(x + 9, y + 4, "*", COL_WHITE, bg);
                } else if (adj[r][c] > 0) {
                    char ch[2] = {(char)('0' + adj[r][c]), 0};
                    gfx_text(x + 9, y + 4, ch, NCOLS[adj[r][c] > 5 ? 5 : adj[r][c]], bg);
                }
            }
        }
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, state ? "[A]New Game       Hold[B]Exit" : "[A]Dig Hold[A]Flag [B]Next", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
