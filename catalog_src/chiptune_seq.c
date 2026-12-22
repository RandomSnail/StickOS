#include "../apps_demo/include/stickos_v1.h"

#define STEPS 8

// C5 Pentatonic + Rest (0 = Rest)
static const uint32_t SCALE[8] = {0, 523, 587, 659, 784, 880, 1046, 1175};
static const char*    NOTE_L[8] = {"--", "C5", "D5", "E5", "G5", "A5", "C6", "D6"};

static uint8_t PATTERNS[3][STEPS] = {
    {1, 3, 4, 6, 4, 3, 2, 0}, // Retro Arp
    {1, 0, 1, 4, 5, 4, 3, 2}, // Chiptune Bounce
    {6, 5, 4, 3, 4, 5, 6, 7}  // Power-Up Run
};

static uint16_t* fb = 0;
static int       pat_idx = 0;
static int       edit_step = 0;
static int       play_step = 0;
static int       playing = 1;
static uint32_t  last_step_ms = 0;

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    pat_idx = 0; edit_step = 0; play_step = 0; playing = 1;
    last_step_ms = sys_millis();
    sys_log("chiptune_seq.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        edit_step = (edit_step + 1) % STEPS;
    }
    if (inp & INPUT_KEY1_CLICK) {
        PATTERNS[pat_idx][edit_step] = (uint8_t)((PATTERNS[pat_idx][edit_step] + 1) % 8);
        uint32_t hz = SCALE[PATTERNS[pat_idx][edit_step]];
        if (hz) audio_tone(hz, 60);
    }
    if (inp & INPUT_KEY1_LONG) {
        pat_idx = (pat_idx + 1) % 3;
        playing = 1;
    }

    if (playing && (now - last_step_ms) >= 190u) {
        last_step_ms = now;
        play_step = (play_step + 1) % STEPS;
        uint32_t hz = SCALE[PATTERNS[pat_idx][play_step]];
        if (hz) audio_tone(hz, 95);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "CHIPTUNE SEQUENCER", COL_MAGENTA, COL_SLATE);
    char pl[8] = "PAT #1";
    pl[5] = (char)('1' + pat_idx);
    gfx_text(184, 4, pl, COL_YELLOW, COL_SLATE);

    // 8 step columns with pitch bar + note label
    for (int i = 0; i < STEPS; ++i) {
        int x = 8 + i * 28;
        int n = PATTERNS[pat_idx][i];
        int is_cur = (i == play_step);
        int is_ed  = (i == edit_step);

        uint16_t bg = is_ed ? rgb565(30, 75, 130) : COL_SLATE;
        gfx_round_rect(x, 22, 24, 72, 4, bg);

        if (n > 0) {
            int h = n * 8;
            uint16_t c = is_cur ? COL_YELLOW : COL_GREEN;
            gfx_round_rect(x + 3, 88 - h, 18, h, 3, c);
        }
        gfx_text(x + 5, 98, NOTE_L[n], is_cur ? COL_YELLOW : (is_ed ? COL_CYAN : COL_WHITE), COL_DARKBG);
        if (is_cur) gfx_rect(x + 6, 108, 12, 3, COL_ORANGE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Note Hold[A]Pat [B]Step Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
