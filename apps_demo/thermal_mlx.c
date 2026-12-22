#include "stickos_v1.h"

static uint16_t* fb = 0;
static int       g_present = 0;
static int       g_demo = 0;
static int       g_palette = 0; // 0=Ironbow, 1=Rainbow, 2=Grayscale
static int       g_smooth = 1;  // 1 = 2x bilinear 64x48 smooth, 0 = raw 32x24
static int       g_frozen = 0;
static uint32_t  g_frame = 0;
static int16_t   g_temps[768];
static int16_t   g_stats[4] = {200, 380, 290, 240};

static const char* PAL_NAMES[3] = {"IRON", "RAIN", "GRAY"};

static uint16_t map_palette(int v, int pal) {
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    uint8_t r = 0, g = 0, b = 0;
    if (pal == 2) {
        r = g = b = (uint8_t)v;
    } else if (pal == 1) {
        if (v < 64)       { r = 0; g = (uint8_t)(v * 4); b = 255; }
        else if (v < 128) { r = 0; g = 255; b = (uint8_t)((127 - v) * 4); }
        else if (v < 192) { r = (uint8_t)((v - 128) * 4); g = 255; b = 0; }
        else              { r = 255; g = (uint8_t)((255 - v) * 4); b = 0; }
    } else {
        if (v < 64)       { r = (uint8_t)(v * 2); g = 0; b = (uint8_t)(v * 3 + 40); }
        else if (v < 128) { r = (uint8_t)(128 + (v - 64) * 2); g = (uint8_t)((v - 64) / 2); b = (uint8_t)(232 - (v - 64) * 3); }
        else if (v < 192) { r = 255; g = (uint8_t)(32 + (v - 128) * 3); b = 20; }
        else              { r = 255; g = (uint8_t)(224 + (v - 192) / 2); b = (uint8_t)(20 + (v - 192) * 3); }
    }
    return rgb565(r, g, b);
}

static void fmt_c10(char* out, int16_t t10) {
    int p = 0;
    if (t10 < 0) { out[p++] = '-'; t10 = (int16_t)-t10; }
    int w = t10 / 10;
    int f = t10 % 10;
    if (w >= 100) out[p++] = (char)('0' + (w / 100) % 10);
    if (w >= 10)  out[p++] = (char)('0' + (w / 10) % 10);
    out[p++] = (char)('0' + (w % 10));
    out[p++] = '.';
    out[p++] = (char)('0' + f);
    out[p++] = 'C';
    out[p]   = 0;
}

static void gen_demo_thermal(void) {
    int cx = 16 + (int)(((g_frame / 2) % 16) - 8);
    int cy = 12 + (int)(((g_frame / 3) % 10) - 5);
    int16_t mn = 3000, mx = -1000;
    for (int y = 0; y < 24; ++y) {
        for (int x = 0; x < 32; ++x) {
            int dx = x - cx, dy = y - cy;
            int d2 = dx * dx + dy * dy;
            int t = 215 + (2400 / (d2 + 12));
            if (x > 22 && y > 15) t += 65;
            g_temps[y * 32 + x] = (int16_t)t;
            if (t < mn) mn = (int16_t)t;
            if (t > mx) mx = (int16_t)t;
        }
    }
    g_stats[0] = mn;
    g_stats[1] = mx;
    g_stats[2] = g_temps[12 * 32 + 16];
    g_stats[3] = 240;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    g_present = exp_mlx_probe();
    g_demo = 0; g_palette = 0; g_smooth = 1; g_frozen = 0; g_frame = 0;
    sys_log("thermal_mlx.wasm v2 started (2x bilinear smooth + Ironbow)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    g_frame++;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        g_palette = (g_palette + 1) % 3;
    }
    if (inp & INPUT_KEY1_LONG) {
        if (!g_present) {
            g_demo = !g_demo;
        } else {
            g_smooth = !g_smooth;
        }
    } else if (inp & INPUT_KEY1_CLICK) {
        if (!g_present && !g_demo) {
            g_present = exp_mlx_probe();
        } else if (g_demo) {
            g_smooth = !g_smooth;
        } else {
            g_frozen = !g_frozen;
        }
    }

    if (g_present && !g_frozen) {
        if (!exp_mlx_read(g_temps, g_stats)) g_present = 0;
    } else if (g_demo && !g_frozen) {
        gen_demo_thermal();
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 3, g_demo ? "MLX90640 [DEMO]" : "MLX90640 THERMAL",
             g_demo ? COL_ORANGE : COL_CYAN, COL_SLATE);
    gfx_text(146, 3, g_smooth ? "2xSM" : "RAW ", COL_GREEN, COL_SLATE);
    gfx_text(196, 3, PAL_NAMES[g_palette], COL_YELLOW, COL_SLATE);

    if (g_present || g_demo) {
        int32_t span = (int32_t)g_stats[1] - (int32_t)g_stats[0];
        if (span < 10) span = 10;

        if (g_smooth) {
            // Smooth 2x bilinear 64x48 -> 3x2 px = 192x96 at (4, 18)
            for (int sy = 0; sy < 48; ++sy) {
                int y0 = sy >> 1;
                int y1 = (y0 < 23) ? (y0 + 1) : 23;
                int fy = sy & 1;
                for (int sx = 0; sx < 64; ++sx) {
                    int x0 = sx >> 1;
                    int x1 = (x0 < 31) ? (x0 + 1) : 31;
                    int fx = sx & 1;
                    int32_t t00 = g_temps[y0 * 32 + x0];
                    int32_t t10 = g_temps[y0 * 32 + x1];
                    int32_t t01 = g_temps[y1 * 32 + x0];
                    int32_t t11 = g_temps[y1 * 32 + x1];
                    int32_t top = fx ? ((t00 + t10) >> 1) : t00;
                    int32_t bot = fx ? ((t01 + t11) >> 1) : t01;
                    int32_t t   = fy ? ((top + bot) >> 1) : top;
                    int32_t v   = (t - (int32_t)g_stats[0]) * 255 / span;
                    uint16_t col = map_palette((int)v, g_palette);
                    int px = 4 + sx * 3;
                    int py = 18 + sy * 2;
                    uint16_t* r0 = &fb[py * STICKOS_FB_W + px];
                    uint16_t* r1 = &fb[(py + 1) * STICKOS_FB_W + px];
                    r0[0] = col; r0[1] = col; r0[2] = col;
                    r1[0] = col; r1[1] = col; r1[2] = col;
                }
            }
        } else {
            for (int y = 0; y < 24; ++y) {
                for (int x = 0; x < 32; ++x) {
                    int32_t v = ((int32_t)g_temps[y * 32 + x] - (int32_t)g_stats[0]) * 255 / span;
                    uint16_t col = map_palette((int)v, g_palette);
                    int px = 4 + x * 6;
                    int py = 18 + y * 4;
                    for (int dy = 0; dy < 4; ++dy) {
                        uint16_t* row = &fb[(py + dy) * STICKOS_FB_W + px];
                        row[0] = col; row[1] = col; row[2] = col;
                        row[3] = col; row[4] = col; row[5] = col;
                    }
                }
            }
        }

        // Crosshair
        int cx = 4 + 96, cy = 18 + 48;
        gfx_rect(cx - 5, cy, 11, 1, COL_WHITE);
        gfx_rect(cx, cy - 5, 1, 11, COL_WHITE);

        // Right scale bar & stats
        for (int sy = 0; sy < 48; ++sy) {
            uint16_t c = map_palette(255 - (sy * 255 / 47), g_palette);
            gfx_rect(200, 18 + sy, 8, 1, c);
        }
        char s_max[10], s_min[10], s_ctr[10];
        fmt_c10(s_max, g_stats[1]);
        fmt_c10(s_min, g_stats[0]);
        fmt_c10(s_ctr, g_stats[2]);
        gfx_text(211, 18, "HI", COL_RED, COL_DARKBG);
        gfx_text(211, 58, "LO", COL_CYAN, COL_DARKBG);
        gfx_text(200, 72, s_max, COL_RED, COL_DARKBG);
        gfx_text(200, 86, s_ctr, COL_WHITE, COL_DARKBG);
        gfx_text(200, 100, s_min, COL_CYAN, COL_DARKBG);
    } else {
        gfx_round_rect(8, 22, 224, 82, 5, COL_SLATE);
        gfx_text(14, 28, "MLX90640 NOT FOUND @0x33", COL_ORANGE, COL_SLATE);
        gfx_text(14, 44, "Connect Thermal Unit -> Grove", COL_WHITE, COL_SLATE);
        gfx_text(14, 58, "Port.A SDA=G9 SCL=G10 (3.3V)", COL_CYAN, COL_SLATE);
        gfx_text(14, 76, "[A] Re-probe  Hold[A] Demo UI", COL_YELLOW, COL_SLATE);
    }

    gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 124, "[A]Smth/Frz [B]Pal Hold[B]Exit", rgb565(190, 210, 225), COL_SLATE);
    gfx_present();
    sys_yield();
}
