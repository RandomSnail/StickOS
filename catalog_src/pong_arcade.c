#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static float     py = 56.0f, ay_pos = 56.0f;
static float     bx = 120.0f, by = 68.0f, vx = 2.8f, vy = 1.6f;
static int       p_score = 0, ai_score = 0, over = 0;

static void serve(int dir) {
    bx = 120.0f; by = 68.0f;
    vx = dir > 0 ? 2.9f : -2.9f;
    vy = ((sys_millis() & 1u) ? 1.7f : -1.7f);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    py = 56.0f; ay_pos = 56.0f; p_score = 0; ai_score = 0; over = 0;
    serve(1);
    sys_log("pong_arcade.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (over) {
        if (inp & INPUT_KEY1_CLICK) { p_score = 0; ai_score = 0; over = 0; serve(1); }
    } else {
        float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
        input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
        py += ax * 5.2f;
        if (inp & INPUT_KEY1_DOWN) py -= 3.6f;
        if (inp & INPUT_KEY2_DOWN) py += 3.6f;
        if (py < 18.0f) py = 18.0f;
        if (py > 96.0f) py = 96.0f;

        // Smart AI opponent
        float ai_center = ay_pos + 13.0f;
        if (by > ai_center + 3.0f) ay_pos += 2.2f;
        else if (by < ai_center - 3.0f) ay_pos -= 2.2f;
        if (ay_pos < 18.0f) ay_pos = 18.0f;
        if (ay_pos > 96.0f) ay_pos = 96.0f;

        bx += vx; by += vy;
        if (by < 18.0f)  { by = 18.0f; vy = -vy; audio_tone(660, 15); }
        if (by > 116.0f) { by = 116.0f; vy = -vy; audio_tone(660, 15); }

        // Player paddle (x = 12..17)
        if (bx <= 19.0f && bx >= 10.0f && by >= py - 2.0f && by <= py + 28.0f && vx < 0) {
            vx = -vx * 1.05f;
            if (vx > 5.4f) vx = 5.4f;
            vy = (by - (py + 13.0f)) * 0.18f;
            audio_tone(1200, 20);
        }
        // AI paddle (x = 223..228)
        if (bx >= 220.0f && bx <= 230.0f && by >= ay_pos - 2.0f && by <= ay_pos + 28.0f && vx > 0) {
            vx = -vx * 1.04f;
            if (vx < -5.4f) vx = -5.4f;
            vy = (by - (ay_pos + 13.0f)) * 0.16f;
            audio_tone(920, 20);
        }

        if (bx < 0.0f) {
            ai_score++; audio_tone(320, 75);
            if (ai_score >= 7) over = 2; else serve(1);
        } else if (bx > 240.0f) {
            p_score++; audio_tone(1600, 65);
            if (p_score >= 7) over = 1; else serve(-1);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 15, COL_SLATE);
    gfx_text(6, 4, "PONG", COL_CYAN, COL_SLATE);
    char sc[12] = "0  -  0";
    sc[0] = (char)('0' + (p_score % 10));
    sc[6] = (char)('0' + (ai_score % 10));
    gfx_text(98, 4, sc, COL_YELLOW, COL_SLATE);
    gfx_text(182, 4, "First 7", COL_GREEN, COL_SLATE);

    for (int y = 18; y < 120; y += 8) gfx_rect(119, y, 2, 4, rgb565(50, 70, 95));

    gfx_round_rect(12, (int)py, 6, 26, 2, COL_CYAN);
    gfx_round_rect(222, (int)ay_pos, 6, 26, 2, COL_ORANGE);
    gfx_round_rect((int)bx - 3, (int)by - 3, 6, 6, 2, COL_WHITE);

    if (over) {
        gfx_round_rect(42, 44, 156, 44, 6, over == 1 ? rgb565(20, 95, 50) : rgb565(125, 25, 30));
        gfx_text_scaled(66, 50, over == 1 ? "YOU WIN!" : "CPU WINS", COL_WHITE, COL_TRANSPARENT, 2);
        gfx_text(66, 72, "Press [A] to Replay", COL_YELLOW, COL_TRANSPARENT);
    }

    gfx_rect(0, 123, STICKOS_FB_W, 12, COL_SLATE);
    gfx_text(4, 125, "Tilt or [A]Up [B]Down | Hold[B]Exit", rgb565(180, 200, 220), COL_SLATE);
    gfx_present();
    sys_yield();
}
