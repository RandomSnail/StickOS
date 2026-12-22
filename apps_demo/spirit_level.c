#include "stickos_v1.h"

// Persistent state retained in PSRAM across Slot A/B hot-swaps
static uint16_t* fb = 0;
static float smooth_x = 0.0f;
static float smooth_y = 0.0f;
static float zero_x = 0.0f;
static float zero_y = 0.0f;
static uint32_t frame_count = 0;

static float f_abs(float v) { return v < 0.0f ? -v : v; }

static void draw_circle(int cx, int cy, int r, uint16_t col, int filled) {
    int r2 = r * r;
    int r_in2 = (r - 1) * (r - 1);
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < 0 || y >= STICKOS_FB_H) continue;
        for (int dx = -r; dx <= r; ++dx) {
            int x = cx + dx;
            if (x < 0 || x >= STICKOS_FB_W) continue;
            int d2 = dx * dx + dy * dy;
            if (filled ? (d2 <= r2) : (d2 <= r2 && d2 >= r_in2)) {
                fb[y * STICKOS_FB_W + x] = col;
            }
        }
    }
}

static void fmt_deg(char* out, const char* prefix, float deg) {
    int p = 0;
    while (prefix[p]) { out[p] = prefix[p]; p++; }
    if (deg < 0.0f) { out[p++] = '-'; deg = -deg; }
    else            { out[p++] = '+'; }
    int tenths = (int)(deg * 10.0f + 0.5f);
    int whole = tenths / 10;
    int frac  = tenths % 10;
    if (whole >= 10) out[p++] = (char)('0' + (whole / 10) % 10);
    else             out[p++] = ' ';
    out[p++] = (char)('0' + (whole % 10));
    out[p++] = '.';
    out[p++] = (char)('0' + frac);
    out[p++] = 'd';
    out[p]   = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    smooth_x = 0.0f;
    smooth_y = 0.0f;
    zero_x = 0.0f;
    zero_y = 0.0f;
    frame_count = 0;
    sys_log("spirit_level.wasm initialized in PSRAM");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    uint32_t inp = input_poll();
    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);

    // KEY1 zeroes/calibrates current surface
    if (inp & INPUT_KEY1_CLICK) {
        zero_x = ax;
        zero_y = ay;
        sys_log("Spirit level zero calibrated");
    }

    float tx = ax - zero_x;
    float ty = ay - zero_y;

    // Low-pass filter for silky bubble motion
    smooth_x = smooth_x * 0.80f + tx * 0.20f;
    smooth_y = smooth_y * 0.80f + ty * 0.20f;

    // Approximate pitch/roll degrees from g-force (~57.3 deg/rad)
    float pitch_deg = smooth_x * 57.3f;
    float roll_deg  = smooth_y * 57.3f;
    if (pitch_deg > 90.0f) pitch_deg = 90.0f;
    if (pitch_deg < -90.0f) pitch_deg = -90.0f;
    if (roll_deg > 90.0f) roll_deg = 90.0f;
    if (roll_deg < -90.0f) roll_deg = -90.0f;

    int is_level = (f_abs(pitch_deg) < 2.0f && f_abs(roll_deg) < 2.0f);

    // Clear framebuffer
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);

    // Header bar
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "WASM: SPIRIT LEVEL", COL_CYAN, COL_SLATE);
    gfx_text(162, 4, is_level ? "LEVEL!" : "TILT  ", is_level ? COL_GREEN : COL_YELLOW, COL_SLATE);

    // Dual-axis target bullseye on left
    const int cx = 74;
    const int cy = 74;
    const int outer_r = 46;
    draw_circle(cx, cy, outer_r, is_level ? COL_GREEN : rgb565(60, 110, 140), 0);
    draw_circle(cx, cy, 26, rgb565(40, 60, 80), 0);
    draw_circle(cx, cy, 10, is_level ? COL_GREEN : rgb565(70, 90, 110), 0);

    // Crosshairs
    gfx_rect(cx - outer_r, cy, outer_r * 2 + 1, 1, rgb565(45, 65, 85));
    gfx_rect(cx, cy - outer_r, 1, outer_r * 2 + 1, rgb565(45, 65, 85));

    // Bubble floats UPHILL in rotation(1): uphill projection = (-ay, -ax)
    int bx = cx - (int)(smooth_y * 68.0f);
    int by = cy - (int)(smooth_x * 68.0f);
    int dx = bx - cx;
    int dy = by - cy;
    int max_d = outer_r - 9;
    int d2 = dx * dx + dy * dy;
    if (d2 > max_d * max_d) {
        // Clamp along vector
        float scale = (float)max_d / (float)(d2 > 0 ? d2 : 1);
        // Simple fast inverse-sqrt approximation via 2 Newton steps
        float x = (float)d2;
        float g = (float)max_d;
        for (int i = 0; i < 4; ++i) g = 0.5f * (g + x / g);
        scale = (float)max_d / g;
        bx = cx + (int)(dx * scale);
        by = cy + (int)(dy * scale);
    }

    uint16_t bub_col = is_level ? COL_GREEN : COL_CYAN;
    draw_circle(bx, by, 9, bub_col, 1);
    draw_circle(bx - 3, by - 3, 2, COL_WHITE, 1);

    // Right-side numeric panel
    char line1[20], line2[20];
    fmt_deg(line1, "P: ", pitch_deg);
    fmt_deg(line2, "R: ", roll_deg);

    gfx_text(136, 28, line1, COL_WHITE, COL_DARKBG);
    gfx_text(136, 44, line2, COL_WHITE, COL_DARKBG);

    // Horizontal mini bar for pitch (uphill = -smooth_x)
    gfx_rect(136, 66, 94, 8, COL_SLATE);
    int bar_x = 136 + 47 - (int)(smooth_x * 42.0f);
    if (bar_x < 138) bar_x = 138;
    if (bar_x > 224) bar_x = 224;
    gfx_rect(bar_x - 3, 66, 7, 8, bub_col);

    // Horizontal mini bar for roll (uphill = -smooth_y)
    gfx_rect(136, 82, 94, 8, COL_SLATE);
    int bar_y = 136 + 47 - (int)(smooth_y * 42.0f);
    if (bar_y < 138) bar_y = 138;
    if (bar_y > 224) bar_y = 224;
    gfx_rect(bar_y - 3, 82, 7, 8, bub_col);

    gfx_text(136, 98,  "[A] Zero Cal",  rgb565(160, 180, 200), COL_DARKBG);
    gfx_text(136, 110, "2x[B] Swap",    rgb565(130, 160, 190), COL_DARKBG);
    gfx_text(136, 122, "Hold[B] Exit",  rgb565(130, 160, 190), COL_DARKBG);

    frame_count++;
    gfx_present();
    sys_yield();
}
