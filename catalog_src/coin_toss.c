#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int flipping = 0, flip_frames = 0;
static int result = 0; // 0=HEADS, 1=TAILS
static uint32_t heads_cnt = 0, tails_cnt = 0;
static uint32_t last_shake_ms = 0;

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0]='0'; o[1]=0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

static void trigger_flip(void) {
    flipping = 1;
    flip_frames = 18;
    result = (int)(sys_trng() & 1u);
    audio_tone(1200, 35);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    flipping = 0; flip_frames = 0;
    heads_cnt = 0; tails_cnt = 0; last_shake_ms = 0;
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) trigger_flip();
    if (inp & INPUT_KEY2_CLICK) { heads_cnt = 0; tails_cnt = 0; }

    float ax=0, ay=0, az=1, gx=0, gy=0, gz=0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    if (!flipping && (ax*ax + ay*ay + az*az) > 4.2f && (now - last_shake_ms >= 700)) {
        last_shake_ms = now;
        trigger_flip();
    }

    if (flipping) {
        flip_frames--;
        if (flip_frames <= 0) {
            flipping = 0;
            if (result == 0) heads_cnt++; else tails_cnt++;
            audio_tone(result == 0 ? 1560 : 980, 75);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "SHAKE COIN TOSS", COL_CYAN, COL_SLATE);
    gfx_text(162, 4, "HW TRNG", COL_GREEN, COL_SLATE);

    // Animated spinning coin disc
    int cx = 76, cy = 66;
    int rx = 34;
    if (flipping) {
        int ph = flip_frames % 6;
        rx = (ph == 0 || ph == 5) ? 32 : ((ph == 1 || ph == 4) ? 18 : 6);
    }
    int shown = flipping ? (flip_frames & 1) : result;
    uint16_t rim  = shown ? rgb565(180, 195, 215) : rgb565(240, 195, 40);
    uint16_t face = shown ? rgb565(85, 105, 130)  : rgb565(185, 135, 20);
    gfx_round_rect(cx - rx, cy - 34, rx * 2, 68, rx > 12 ? 16 : 3, rim);
    if (rx > 10) {
        gfx_round_rect(cx - rx + 4, cy - 30, (rx - 4) * 2, 60, rx > 14 ? 12 : 2, face);
        gfx_text_scaled(cx - 8, cy - 11, shown ? "T" : "H", COL_WHITE, face, 3);
    }

    // Result & stats panel
    gfx_text_scaled(132, 30, flipping ? "FLIP!" : (result ? "TAILS" : "HEADS"),
                    flipping ? COL_YELLOW : (result ? COL_CYAN : COL_GREEN), COL_DARKBG, 2);

    char hb[12], tb[12]; fmt_u(hb, heads_cnt); fmt_u(tb, tails_cnt);
    gfx_text(132, 64, "Heads:", COL_YELLOW, COL_DARKBG); gfx_text(178, 64, hb, COL_WHITE, COL_DARKBG);
    gfx_text(132, 80, "Tails:", COL_CYAN, COL_DARKBG);   gfx_text(178, 80, tb, COL_WHITE, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]/Shake Flip [B]Reset Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
