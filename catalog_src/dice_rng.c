#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static const uint32_t SIDES[7] = {4, 6, 8, 10, 12, 20, 100};
static const char*    NAMES[7] = {"d4 ", "d6 ", "d8 ", "d10", "d12", "d20", "d100"};

static int      die_idx = 5; // default d20
static uint32_t cur_val = 20;
static uint32_t hist[5] = {0, 0, 0, 0, 0};
static uint32_t rng_state = 0x1337C0DEu;
static int      roll_anim = 0;
static uint32_t last_shake_ms = 0;

static uint32_t next_rand(void) {
    rng_state ^= sys_millis() * 2654435761u;
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void start_roll(void) {
    roll_anim = 12;
    audio_tone(920, 30);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    die_idx = 5;
    cur_val = 20;
    roll_anim = 0;
    rng_state ^= sys_millis() + 0x9E3779B9u;
    sys_log("dice_rng.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    float mag = (ax < 0 ? -ax : ax) + (ay < 0 ? -ay : ay) + (az < 0 ? -az : az);
    if (mag > 2.3f && roll_anim == 0 && (now - last_shake_ms) > 650u) {
        last_shake_ms = now;
        start_roll();
    }

    if (inp & INPUT_KEY1_CLICK) start_roll();
    if (inp & INPUT_KEY2_CLICK) {
        die_idx = (die_idx + 1) % 7;
        cur_val = SIDES[die_idx];
        roll_anim = 0;
    }

    if (roll_anim > 0) {
        cur_val = (next_rand() % SIDES[die_idx]) + 1u;
        roll_anim--;
        if (roll_anim == 0) {
            for (int i = 4; i > 0; --i) hist[i] = hist[i - 1];
            hist[0] = cur_val;
            if (cur_val == SIDES[die_idx]) audio_tone(1760, 90);
            else if (cur_val == 1)         audio_tone(320, 110);
            else                           audio_tone(1240, 45);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "RPG DICE & RNG", COL_CYAN, COL_SLATE);
    gfx_round_rect(182, 2, 54, 12, 3, rgb565(30, 80, 140));
    gfx_text(194, 4, NAMES[die_idx], COL_YELLOW, rgb565(30, 80, 140));

    // Die selector strip
    for (int i = 0; i < 7; ++i) {
        int x = 6 + i * 33;
        int sel = (i == die_idx);
        uint16_t bg = sel ? rgb565(25, 85, 145) : COL_SLATE;
        gfx_round_rect(x, 20, 30, 13, 3, bg);
        gfx_text(x + 3, 23, NAMES[i], sel ? COL_YELLOW : rgb565(150, 170, 190), bg);
    }

    // Main die face card
    uint16_t vcol = COL_WHITE;
    if (roll_anim > 0)                  vcol = COL_CYAN;
    else if (cur_val == SIDES[die_idx]) vcol = COL_GREEN;
    else if (cur_val == 1)              vcol = COL_RED;

    gfx_round_rect(36, 38, 168, 52, 8, COL_SLATE);
    char vbuf[8]; fmt_u32(vbuf, cur_val);
    int len = 0; while (vbuf[len]) len++;
    int tx = 120 - (len * 12);
    gfx_text_scaled(tx, 50, vbuf, vcol, COL_TRANSPARENT, 4);

    // History strip
    char hline[38] = "LAST:";
    int k = 5;
    for (int i = 0; i < 5 && hist[i] > 0; ++i) {
        hline[k++] = ' ';
        char n[8]; fmt_u32(n, hist[i]);
        for (int j = 0; n[j] && k < 36; ++j) hline[k++] = n[j];
    }
    hline[k] = 0;
    gfx_text(10, 100, hline, rgb565(175, 195, 215), COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]/Shake Roll [B]Die Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
