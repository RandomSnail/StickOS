#include "stickos_v1.h"

#define MAX_BALLS 6

typedef struct {
    float x, y;
    float vx, vy;
    int   r;
    uint16_t col;
} ball_t;

// Persistent physics state in PSRAM (survives <50ms Slot A/B hot-swaps!)
static uint16_t* fb = 0;
static ball_t balls[MAX_BALLS];
static int ball_count = 3;
static uint32_t bounces = 0;
static uint32_t palette_idx = 0;

static const uint16_t PALETTE[6] = {
    COL_CYAN, COL_GREEN, COL_YELLOW, COL_ORANGE, COL_MAGENTA, COL_RED
};

static void draw_filled_circle(int cx, int cy, int r, uint16_t col) {
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < 17 || y >= STICKOS_FB_H - 1) continue;
        for (int dx = -r; dx <= r; ++dx) {
            int x = cx + dx;
            if (x < 1 || x >= STICKOS_FB_W - 1) continue;
            if (dx * dx + dy * dy <= r2) {
                fb[y * STICKOS_FB_W + x] = col;
            }
        }
    }
}

static void fmt_u32(char* out, const char* prefix, uint32_t v) {
    int p = 0;
    while (prefix[p]) { out[p] = prefix[p]; p++; }
    char tmp[12];
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 10) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) out[p++] = tmp[--n];
    out[p] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    bounces = 0;
    palette_idx = 0;
    ball_count = 4;

    for (int i = 0; i < MAX_BALLS; ++i) {
        balls[i].x  = 40.0f + i * 32.0f;
        balls[i].y  = 40.0f + (i % 3) * 24.0f;
        balls[i].vx = (i % 2 == 0) ? 2.4f : -2.1f;
        balls[i].vy = (i % 3 == 0) ? 1.8f : -2.3f;
        balls[i].r  = 7 + (i % 3) * 2;
        balls[i].col = PALETTE[i % 6];
    }
    sys_log("bouncing_ball.wasm initialized in PSRAM");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    uint32_t inp = input_poll();
    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);

    // KEY1 nudges all balls upward & cycles colors
    if (inp & INPUT_KEY1_CLICK) {
        palette_idx = (palette_idx + 1) % 6;
        for (int i = 0; i < ball_count; ++i) {
            balls[i].vx += (i % 2 == 0) ? 2.8f : -2.8f;
            balls[i].vy -= 3.5f;
            balls[i].col = PALETTE[(i + palette_idx) % 6];
        }
        sys_log("Nudge boost!");
    }

    // Downhill gravity in rotation(1): screen (+sx, +sy) = (+ay, +ax)
    float gx_acc = ay * 0.32f;
    float gy_acc = ax * 0.32f;

    // Clear arena
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);

    // Border walls
    gfx_rect(0, 16, STICKOS_FB_W, 1, rgb565(60, 90, 120));
    gfx_rect(0, STICKOS_FB_H - 1, STICKOS_FB_W, 1, rgb565(60, 90, 120));
    gfx_rect(0, 16, 1, STICKOS_FB_H - 16, rgb565(60, 90, 120));
    gfx_rect(STICKOS_FB_W - 1, 16, 1, STICKOS_FB_H - 16, rgb565(60, 90, 120));

    // Update & render balls
    for (int i = 0; i < ball_count; ++i) {
        ball_t* b = &balls[i];
        b->vx = (b->vx + gx_acc) * 0.992f;
        b->vy = (b->vy + gy_acc) * 0.992f;

        // Clamp max speed
        if (b->vx > 7.0f) b->vx = 7.0f;
        if (b->vx < -7.0f) b->vx = -7.0f;
        if (b->vy > 7.0f) b->vy = 7.0f;
        if (b->vy < -7.0f) b->vy = -7.0f;

        b->x += b->vx;
        b->y += b->vy;

        float min_x = (float)(b->r + 2);
        float max_x = (float)(STICKOS_FB_W - b->r - 2);
        float min_y = (float)(18 + b->r);
        float max_y = (float)(STICKOS_FB_H - b->r - 2);

        if (b->x < min_x) { b->x = min_x; b->vx = -b->vx * 0.88f; bounces++; }
        if (b->x > max_x) { b->x = max_x; b->vx = -b->vx * 0.88f; bounces++; }
        if (b->y < min_y) { b->y = min_y; b->vy = -b->vy * 0.88f; bounces++; }
        if (b->y > max_y) { b->y = max_y; b->vy = -b->vy * 0.88f; bounces++; }

        draw_filled_circle((int)b->x, (int)b->y, b->r, b->col);
        draw_filled_circle((int)b->x - b->r / 3, (int)b->y - b->r / 3, 2, COL_WHITE);
    }

    // Header HUD
    char hud[24];
    fmt_u32(hud, "HITS:", bounces);
    gfx_text(4, 4, "BOUNCE (HoldB=Exit)", COL_YELLOW, COL_SLATE);
    gfx_text(162, 4, hud, COL_GREEN, COL_SLATE);

    gfx_present();
    sys_yield();
}
