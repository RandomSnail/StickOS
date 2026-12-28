#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int mode = 0; // 0=COIN TOSS, 1=BEST OF 3, 2=8-BALL ORACLE
static int flipping = 0, flip_frames = 0;
static int result = 0; // 0=HEADS, 1=TAILS (or 0..11 for 8-ball)
static uint32_t heads_cnt = 0, tails_cnt = 0;
static int streak_side = -1, streak_len = 0;
static int bo3_h = 0, bo3_t = 0;
static uint32_t last_shake_ms = 0;

static const char* ORACLE_TXT[12] = {
    "YES! DO IT", "IT IS CERTAIN", "SIGNS SAY YES", "MOST LIKELY",
    "OUTLOOK GOOD", "ASK AGAIN", "MAYBE LATER", "HARD TO TELL",
    "DO NOT COUNT", "MY REPLY: NO", "VERY DOUBTFUL", "NO CHANCE"
};

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char* put_u(char* p, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { *p++ = '0'; *p = 0; return p; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    while (k--) *p++ = t[k];
    *p = 0;
    return p;
}

static void save_stats(void) {
    int32_t fd = vfs_open("tally.bin", VFS_MODE_WRITE);
    if (fd >= 0) {
        uint32_t d[2] = { heads_cnt, tails_cnt };
        vfs_write(fd, d, 8);
        vfs_close(fd);
    }
}

static void load_stats(void) {
    int32_t fd = vfs_open("tally.bin", VFS_MODE_READ);
    if (fd >= 0) {
        uint32_t d[2] = { 0, 0 };
        if (vfs_read(fd, d, 8) == 8) { heads_cnt = d[0]; tails_cnt = d[1]; }
        vfs_close(fd);
    }
}

static void trigger_flip(void) {
    if (mode == 1 && (bo3_h >= 2 || bo3_t >= 2)) { bo3_h = 0; bo3_t = 0; }
    flipping = 1;
    flip_frames = 18;
    result = (mode == 2) ? (int)(sys_trng() % 12u) : (int)(sys_trng() & 1u);
    audio_tone(1200, 30);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; flipping = 0; flip_frames = 0; result = 0;
    heads_cnt = 0; tails_cnt = 0; streak_side = -1; streak_len = 0;
    bo3_h = 0; bo3_t = 0; last_shake_ms = 0;
    load_stats();
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        mode = (mode + 1) % 3;
        flipping = 0;
        if (mode == 1) { bo3_h = 0; bo3_t = 0; }
        audio_tone(960 + (uint32_t)mode * 180u, 22);
    } else if (inp & INPUT_KEY1_CLICK) {
        trigger_flip();
    }
    if (inp & INPUT_KEY2_CLICK) {
        if (mode == 0) { heads_cnt = 0; tails_cnt = 0; streak_len = 0; save_stats(); }
        else if (mode == 1) { bo3_h = 0; bo3_t = 0; }
        else { trigger_flip(); }
        audio_tone(720, 20);
    }

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    if (!flipping && (ax * ax + ay * ay + az * az) > 4.2f && (now - last_shake_ms >= 700u)) {
        last_shake_ms = now;
        trigger_flip();
    }

    if (flipping) {
        flip_frames--;
        if (flip_frames <= 0) {
            flipping = 0;
            if (mode == 2) {
                audio_tone(result < 5 ? 1480 : (result < 8 ? 980 : 480), 65);
            } else {
                if (result == 0) { heads_cnt++; if (mode == 1) bo3_h++; }
                else             { tails_cnt++; if (mode == 1) bo3_t++; }
                if (streak_side == result) streak_len++;
                else { streak_side = result; streak_len = 1; }
                save_stats();
                if (mode == 1 && (bo3_h >= 2 || bo3_t >= 2)) audio_tone(1760, 110);
                else audio_tone(result == 0 ? 1560 : 980, 65);
            }
        }
    }

    static const char* TITLES[3] = { "DECISION: COIN TOSS", "DECISION: BEST OF 3", "DECISION: 8-BALL" };
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, TITLES[mode], COL_CYAN, COL_SLATE);
    gfx_text(188, 4, "TRNG", COL_GREEN, COL_SLATE);

    if (mode == 2) {
        // Magic 8-Ball UI
        gfx_round_rect(12, 22, 216, 86, 12, rgb565(18, 20, 32));
        uint16_t ocol = (result < 5) ? COL_GREEN : ((result < 8) ? COL_YELLOW : COL_RED);
        if (flipping) {
            gfx_text_scaled(44, 52, "SHAKING...", COL_CYAN, COL_TRANSPARENT, 2);
        } else {
            gfx_round_rect(26, 34, 188, 62, 10, rgb565(24, 34, 62));
            gfx_text(80, 40, "THE 8-BALL SAYS:", COL_CYAN, rgb565(24, 34, 62));
            gfx_text_scaled(36, 58, ORACLE_TXT[result], ocol, COL_TRANSPARENT, 2);
        }
    } else {
        // Spinning coin disc
        int cx = 64, cy = 66;
        int rx = 32;
        if (flipping) {
            int ph = flip_frames % 6;
            rx = (ph == 0 || ph == 5) ? 30 : ((ph == 1 || ph == 4) ? 16 : 6);
        }
        int shown = flipping ? (flip_frames & 1) : result;
        uint16_t rim  = shown ? rgb565(180, 195, 215) : rgb565(240, 195, 40);
        uint16_t face = shown ? rgb565(85, 105, 130)  : rgb565(185, 135, 20);
        gfx_round_rect(cx - rx, cy - 32, rx * 2, 64, rx > 12 ? 14 : 3, rim);
        if (rx > 10) {
            gfx_round_rect(cx - rx + 4, cy - 28, (rx - 4) * 2, 56, rx > 14 ? 10 : 2, face);
            gfx_text_scaled(cx - 8, cy - 11, shown ? "T" : "H", COL_WHITE, face, 3);
        }

        gfx_text_scaled(114, 24, flipping ? "FLIP!" : (result ? "TAILS" : "HEADS"),
                        flipping ? COL_YELLOW : (result ? COL_CYAN : COL_GREEN), COL_DARKBG, 2);

        if (mode == 0) {
            uint32_t tot = heads_cnt + tails_cnt;
            uint32_t hpct = tot ? ((heads_cnt * 100u) / tot) : 50u;
            char l1[24], l2[24], l3[24];
            char* p1 = put_u(put_str(l1, "H: "), heads_cnt);
            put_str(put_u(put_str(p1, " ("), hpct), "%)");
            put_u(put_str(l2, "T: "), tails_cnt);
            char* p3 = put_str(l3, "Streak: ");
            p3 = put_u(p3, (uint32_t)streak_len);
            if (streak_len > 0) put_str(p3, streak_side ? "T" : "H");
            gfx_text(114, 54, l1, COL_YELLOW, COL_DARKBG);
            gfx_text(114, 70, l2, COL_CYAN, COL_DARKBG);
            gfx_text(114, 86, l3, COL_GREEN, COL_DARKBG);
        } else {
            // Best-of-3 scoreboard
            gfx_text(114, 52, "HEADS:", COL_YELLOW, COL_DARKBG);
            for (int i = 0; i < 2; ++i)
                gfx_round_rect(162 + i * 22, 50, 16, 12, 3, i < bo3_h ? COL_GREEN : COL_SLATE);
            gfx_text(114, 70, "TAILS:", COL_CYAN, COL_DARKBG);
            for (int i = 0; i < 2; ++i)
                gfx_round_rect(162 + i * 22, 68, 16, 12, 3, i < bo3_t ? COL_CYAN : COL_SLATE);
            if (bo3_h >= 2 || bo3_t >= 2) {
                gfx_text(114, 90, bo3_h >= 2 ? "HEADS WINS!" : "TAILS WINS!", COL_YELLOW, COL_DARKBG);
            } else {
                gfx_text(114, 90, "First to 2!", rgb565(150, 175, 200), COL_DARKBG);
            }
        }
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]/Shk Go Hld[A]Mode [B]Rst Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
