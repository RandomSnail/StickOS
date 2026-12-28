#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static const uint32_t SIDES[7] = {4, 6, 8, 10, 12, 20, 100};
static const char*    NAMES[7] = {"d4 ", "d6 ", "d8 ", "d10", "d12", "d20", "d100"};

// Roll modes: 0=1x, 1=2x, 2=3x, 3=4x, 4=ADV(2d KH1), 5=DIS(2d KL1)
static int      die_idx = 5;
static int      rmode = 0;
static uint32_t dice_vals[4] = {20, 0, 0, 0};
static uint32_t total_val = 20;
static uint32_t hist[5] = {0, 0, 0, 0, 0};
static int      roll_anim = 0;
static uint32_t last_shake_ms = 0;

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char* put_u32(char* p, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) *p++ = t[n - 1 - i];
    *p = 0;
    return p;
}

static int num_dice(void) {
    if (rmode <= 3) return rmode + 1;
    return 2;
}

static void roll_once(void) {
    int n = num_dice();
    uint32_t s = SIDES[die_idx];
    uint32_t sum = 0;
    for (int i = 0; i < n; ++i) {
        dice_vals[i] = (sys_trng() % s) + 1u;
        sum += dice_vals[i];
    }
    if (rmode == 4) total_val = (dice_vals[0] > dice_vals[1]) ? dice_vals[0] : dice_vals[1];
    else if (rmode == 5) total_val = (dice_vals[0] < dice_vals[1]) ? dice_vals[0] : dice_vals[1];
    else total_val = sum;
}

static void start_roll(void) {
    roll_anim = 12;
    audio_tone(920, 24);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    die_idx = 5; rmode = 0; roll_anim = 0; last_shake_ms = 0;
    dice_vals[0] = 20; total_val = 20;
    for (int i = 0; i < 5; ++i) hist[i] = 0;
    sys_log("dice_rng.wasm v2 initialized (HW TRNG)");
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
    if (inp & INPUT_KEY1_LONG) {
        rmode = (rmode + 1) % 6;
        roll_once();
        audio_tone(1100 + (uint32_t)rmode * 80u, 22);
    }
    if (inp & INPUT_KEY2_CLICK) {
        die_idx = (die_idx + 1) % 7;
        roll_anim = 0;
        roll_once();
        audio_tone(840, 16);
    }

    if (roll_anim > 0) {
        roll_once();
        roll_anim--;
        if (roll_anim == 0) {
            for (int i = 4; i > 0; --i) hist[i] = hist[i - 1];
            hist[0] = total_val;
            uint32_t max_r = (rmode <= 3) ? (SIDES[die_idx] * (uint32_t)num_dice()) : SIDES[die_idx];
            uint32_t min_r = (rmode <= 3) ? (uint32_t)num_dice() : 1u;
            if (total_val == max_r)      audio_tone(1760, 85);
            else if (total_val == min_r) audio_tone(300, 100);
            else                         audio_tone(1240, 38);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "RPG DICE TRNG", COL_CYAN, COL_SLATE);

    char mode_tag[16];
    if (rmode <= 3) {
        char* mp = put_u32(mode_tag, (uint32_t)(rmode + 1));
        put_str(mp, NAMES[die_idx]);
    } else if (rmode == 4) {
        put_str(put_str(mode_tag, "ADV "), NAMES[die_idx]);
    } else {
        put_str(put_str(mode_tag, "DIS "), NAMES[die_idx]);
    }
    uint16_t mcol = (rmode == 4) ? rgb565(20, 105, 50) : ((rmode == 5) ? rgb565(135, 35, 35) : rgb565(30, 80, 140));
    gfx_round_rect(158, 2, 78, 12, 3, mcol);
    gfx_text(166, 4, mode_tag, COL_YELLOW, mcol);

    // Die selector strip
    for (int i = 0; i < 7; ++i) {
        int x = 6 + i * 33;
        int sel = (i == die_idx);
        uint16_t bg = sel ? rgb565(25, 85, 145) : COL_SLATE;
        gfx_round_rect(x, 19, 30, 13, 3, bg);
        gfx_text(x + 3, 22, NAMES[i], sel ? COL_YELLOW : rgb565(150, 170, 190), bg);
    }

    // Main result card
    uint32_t max_r = (rmode <= 3) ? (SIDES[die_idx] * (uint32_t)num_dice()) : SIDES[die_idx];
    uint32_t min_r = (rmode <= 3) ? (uint32_t)num_dice() : 1u;
    int is_crit = (roll_anim == 0 && total_val == max_r);
    int is_fumb = (roll_anim == 0 && total_val == min_r);
    uint16_t vcol = roll_anim > 0 ? COL_CYAN : (is_crit ? COL_GREEN : (is_fumb ? COL_RED : COL_WHITE));

    gfx_round_rect(22, 36, 196, 52, 8, COL_SLATE);
    char vbuf[10]; put_u32(vbuf, total_val);
    int len = 0; while (vbuf[len]) len++;
    int tx = 120 - (len * 12);
    gfx_text_scaled(tx, 43, vbuf, vcol, COL_TRANSPARENT, 4);

    if (is_crit)      gfx_text(162, 42, "CRIT!", COL_GREEN, COL_SLATE);
    else if (is_fumb) gfx_text(158, 42, "FAIL!", COL_RED, COL_SLATE);

    // Multi-die breakdown inside bottom of card
    int n = num_dice();
    if (n > 1) {
        char bdn[34];
        char* bp = put_str(bdn, "[");
        for (int i = 0; i < n; ++i) {
            if (i > 0) bp = put_str(bp, rmode >= 4 ? " / " : "+");
            bp = put_u32(bp, dice_vals[i]);
        }
        put_str(bp, "]");
        gfx_text(32, 76, bdn, COL_YELLOW, COL_SLATE);
    }

    // History strip
    char hline[40];
    char* hp = put_str(hline, "LAST:");
    for (int i = 0; i < 5 && hist[i] > 0; ++i) {
        *hp++ = ' ';
        hp = put_u32(hp, hist[i]);
    }
    gfx_text(10, 96, hline, rgb565(175, 195, 215), COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]/Shk Roll Hld[A]Qty [B]Die Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
