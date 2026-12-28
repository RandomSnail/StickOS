#include "../apps_demo/include/stickos_v1.h"

// Polished Pong Arcade: 3 AI Difficulties + Ball Trail + Live Rally & VFS Best Rally
static uint16_t* fb = 0;
static float     py = 56.0f, ay_pos = 56.0f;
static float     bx = 120.0f, by = 68.0f, vx = 2.8f, vy = 1.6f;
static float     tx[4], ty[4];
static int       p_score = 0, ai_score = 0, over = 0;
static int       diff = 1; // 0=EASY, 1=PRO, 2=INSANE
static uint32_t  rally = 0, best_rally = 0;
static uint32_t  flash_until = 0;

static const float AI_SPD[3]   = {1.75f, 2.35f, 3.15f};
static const char* DIFF_LBL[3] = {"EASY  ", "PRO   ", "INSANE"};

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void serve(int dir) {
    bx = 120.0f; by = 68.0f;
    vx = dir > 0 ? 2.9f : -2.9f;
    vy = ((sys_trng() & 1u) ? 1.65f : -1.65f);
    rally = 0;
    for (int i = 0; i < 4; ++i) { tx[i] = bx; ty[i] = by; }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    py = 56.0f; ay_pos = 56.0f; p_score = 0; ai_score = 0; over = 0; diff = 1;
    best_rally = 0; flash_until = 0;
    int32_t fd = vfs_open("rally.bin", VFS_MODE_READ);
    if (fd >= 0) { vfs_read(fd, &best_rally, 4); vfs_close(fd); }
    serve(1);
    sys_log("pong_arcade.wasm initialized (3 AI tiers + ball trail + rally save)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        diff = (diff + 1) % 3;
        audio_tone(900 + (uint32_t)diff * 250u, 35);
    }

    if (over) {
        if (inp & INPUT_KEY1_CLICK) { p_score = 0; ai_score = 0; over = 0; serve(1); }
    } else {
        float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
        input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
        py += ax * 5.0f;
        if (inp & INPUT_KEY1_DOWN) py -= 3.8f;
        if (inp & INPUT_KEY2_DOWN) py += 3.8f;
        if (py < 17.0f) py = 17.0f;
        if (py > 95.0f) py = 95.0f;

        float ai_center = ay_pos + 13.0f;
        if (by > ai_center + 3.0f) ay_pos += AI_SPD[diff];
        else if (by < ai_center - 3.0f) ay_pos -= AI_SPD[diff];
        if (ay_pos < 17.0f) ay_pos = 17.0f;
        if (ay_pos > 95.0f) ay_pos = 95.0f;

        for (int i = 3; i > 0; --i) { tx[i] = tx[i - 1]; ty[i] = ty[i - 1]; }
        tx[0] = bx; ty[0] = by;

        bx += vx; by += vy;
        if (by < 18.0f)  { by = 18.0f; vy = -vy; audio_tone(660, 15); }
        if (by > 118.0f) { by = 118.0f; vy = -vy; audio_tone(660, 15); }

        if (bx <= 19.0f && bx >= 10.0f && by >= py - 2.0f && by <= py + 28.0f && vx < 0) {
            vx = -vx * 1.055f;
            if (vx > 5.8f) vx = 5.8f;
            vy = (by - (py + 13.0f)) * 0.20f;
            rally++;
            if (rally > best_rally) {
                best_rally = rally;
                int32_t fd = vfs_open("rally.bin", VFS_MODE_WRITE);
                if (fd >= 0) { vfs_write(fd, &best_rally, 4); vfs_close(fd); }
            }
            flash_until = now + 70u;
            audio_tone(1220, 20);
        }
        if (bx >= 220.0f && bx <= 230.0f && by >= ay_pos - 2.0f && by <= ay_pos + 28.0f && vx > 0) {
            vx = -vx * 1.045f;
            if (vx < -5.8f) vx = -5.8f;
            vy = (by - (ay_pos + 13.0f)) * 0.17f;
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
    gfx_text(4, 4, DIFF_LBL[diff], diff == 2 ? COL_RED : (diff == 1 ? COL_YELLOW : COL_GREEN), COL_SLATE);

    char sc[12] = "0 - 0";
    sc[0] = (char)('0' + (p_score % 10));
    sc[4] = (char)('0' + (ai_score % 10));
    gfx_text(96, 4, sc, COL_WHITE, COL_SLATE);

    char rs[16] = "RLY:"; fmt_u32(rs + 4, rally);
    gfx_text(154, 4, rs, COL_CYAN, COL_SLATE);
    char bs[12] = "B:"; fmt_u32(bs + 2, best_rally);
    gfx_text(204, 4, bs, COL_ORANGE, COL_SLATE);

    for (int y = 18; y < 120; y += 8) gfx_rect(119, y, 2, 4, rgb565(45, 65, 90));

    // Ball motion trail
    for (int i = 3; i >= 0; --i) {
        uint8_t br = (uint8_t)(45 + (3 - i) * 35);
        gfx_round_rect((int)tx[i] - 2, (int)ty[i] - 2, 4, 4, 1, rgb565(br, br, (uint8_t)(br + 40)));
    }

    gfx_round_rect(12, (int)py, 6, 26, 2, now < flash_until ? COL_YELLOW : COL_CYAN);
    gfx_round_rect(222, (int)ay_pos, 6, 26, 2, COL_ORANGE);
    gfx_round_rect((int)bx - 3, (int)by - 3, 6, 6, 2, COL_WHITE);

    if (over) {
        gfx_round_rect(40, 42, 160, 48, 6, over == 1 ? rgb565(20, 95, 50) : rgb565(125, 25, 30));
        gfx_text_scaled(64, 48, over == 1 ? "YOU WIN!" : "CPU WINS", COL_WHITE, COL_TRANSPARENT, 2);
        gfx_text(52, 72, "[A] Replay  Hold[A] Diff", COL_YELLOW, COL_TRANSPARENT);
    }

    gfx_rect(0, 123, STICKOS_FB_W, 12, COL_SLATE);
    gfx_text(4, 125, "Tilt/[A]Up [B]Dn Hold[A]Diff", rgb565(180, 200, 220), COL_SLATE);
    gfx_present();
    sys_yield();
}
