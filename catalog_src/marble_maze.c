#include "../apps_demo/include/stickos_v1.h"

#define MW 16
#define MH 8
#define TILE 14

// 3 handcrafted labyrinths: '#' wall, 'S' start, 'G' goal
static const char* MAPS[3][MH] = {
    {
        "################",
        "#S   #    #   G#",
        "# ## # ## # ## #",
        "# #    #    #  #",
        "# # #### #### ##",
        "#      #       #",
        "### ##   ##### #",
        "################"
    },
    {
        "################",
        "#S#      #    G#",
        "# # #### # ### #",
        "#   #  # #   # #",
        "### # ## ### # #",
        "#   #      #   #",
        "# #######  ### #",
        "################"
    },
    {
        "################",
        "#S  #   #     G#",
        "## ## # # #### #",
        "#     #   #    #",
        "# ##### ### ## #",
        "#   #     # #  #",
        "# #   ###   #  #",
        "################"
    }
};

static uint16_t* fb = 0;
static int       lvl = 0;
static float     bx = 22.0f, by = 22.0f, vx = 0.0f, vy = 0.0f;
static uint32_t  t_start = 0;
static int       won_flash = 0;

static void load_level(int l) {
    lvl = l % 3;
    vx = 0.0f; vy = 0.0f;
    bx = 1.5f * TILE; by = 1.5f * TILE;
    for (int r = 0; r < MH; ++r)
        for (int c = 0; c < MW; ++c)
            if (MAPS[lvl][r][c] == 'S') {
                bx = (c + 0.5f) * TILE;
                by = (r + 0.5f) * TILE;
            }
    t_start = sys_millis();
}

static int is_wall(float px, float py) {
    int c = (int)(px / TILE);
    int r = (int)(py / TILE);
    if (c < 0 || c >= MW || r < 0 || r >= MH) return 1;
    return MAPS[lvl][r][c] == '#';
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
    won_flash = 0;
    load_level(0);
    sys_log("marble_maze.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_CLICK) load_level(lvl);
    if (inp & INPUT_KEY2_CLICK) load_level(lvl + 1);

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);

    vx = vx * 0.88f + ay * 0.95f;
    vy = vy * 0.88f + ax * 0.95f;
    if (vx > 2.8f) vx = 2.8f; if (vx < -2.8f) vx = -2.8f;
    if (vy > 2.8f) vy = 2.8f; if (vy < -2.8f) vy = -2.8f;

    float nx = bx + vx;
    float ny = by + vy;
    const float rad = 4.0f;

    if (!is_wall(nx - rad, by - rad) && !is_wall(nx + rad, by - rad) &&
        !is_wall(nx - rad, by + rad) && !is_wall(nx + rad, by + rad)) {
        bx = nx;
    } else {
        vx = -vx * 0.3f;
    }
    if (!is_wall(bx - rad, ny - rad) && !is_wall(bx + rad, ny - rad) &&
        !is_wall(bx - rad, ny + rad) && !is_wall(bx + rad, ny + rad)) {
        by = ny;
    } else {
        vy = -vy * 0.3f;
    }

    int gc = (int)(bx / TILE), gr = (int)(by / TILE);
    if (gc >= 0 && gc < MW && gr >= 0 && gr < MH && MAPS[lvl][gr][gc] == 'G') {
        audio_tone(1560, 80);
        won_flash = 16;
        load_level(lvl + 1);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 14, COL_SLATE);
    char hdr[20] = "MARBLE MAZE L1/3";
    hdr[13] = (char)('1' + lvl);
    gfx_text(4, 3, hdr, COL_CYAN, COL_SLATE);

    uint32_t sec = (sys_millis() - t_start) / 1000u;
    char tb[12] = "T:";
    fmt_u32(tb + 2, sec);
    gfx_text(184, 3, tb, COL_YELLOW, COL_SLATE);

    int ox = 8, oy = 15;
    for (int r = 0; r < MH; ++r) {
        for (int c = 0; c < MW; ++c) {
            char ch = MAPS[lvl][r][c];
            int px = ox + c * TILE, py = oy + r * TILE;
            if (ch == '#') {
                gfx_round_rect(px, py, TILE - 1, TILE - 1, 2, rgb565(45, 75, 110));
            } else if (ch == 'G') {
                gfx_round_rect(px + 2, py + 2, TILE - 5, TILE - 5, 3, COL_YELLOW);
            }
        }
    }

    // Glowing silver/cyan marble
    int mx = ox + (int)bx - 4, my = oy + (int)by - 4;
    gfx_round_rect(mx, my, 9, 9, 4, won_flash ? COL_GREEN : COL_CYAN);
    gfx_rect(mx + 2, my + 2, 2, 2, COL_WHITE);
    if (won_flash > 0) won_flash--;

    gfx_rect(0, 125, STICKOS_FB_W, 10, COL_SLATE);
    gfx_text(4, 126, "Tilt to Roll | [A]Rst [B]Next Lvl", rgb565(180, 200, 220), COL_SLATE);
    gfx_present();
    sys_yield();
}
