#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       mode = 0; // 0 = Morse CW Beacon, 1 = DTMF Tone Pad
static int       msg_idx = 0;
static int       dtmf_idx = 0;
static int       tx_active = 0;
static char      status[36] = "[A]Transmit  [B]Next Preset";

static const char* MORSE_LBL[4] = {"SOS", "CQ DE S3", "STICKOS", "HELP"};
static const char* MORSE_PAT[4] = {
    "... --- ...",
    "-.-. --.-  -.. .  ... ...--",
    "... - .. -.-. -.- --- ...",
    ".... . .-.. .--."
};

static const char* DTMF_KEY[12] = {"1","2","3","4","5","6","7","8","9","*","0","#"};
// High-tone representative audible DTMF frequencies (Hz)
static const uint32_t DTMF_HZ[12] = {
    1209, 1336, 1477,
    1209, 1336, 1477,
    1209, 1336, 1477,
    1209, 1336, 1477
};
static const uint32_t DTMF_LO[12] = {
    697, 697, 697,
    770, 770, 770,
    852, 852, 852,
    941, 941, 941
};

static void set_st(const char* s) {
    int i = 0; while (s[i] && i < 35) { status[i] = s[i]; i++; } status[i] = 0;
}

static void sleep_ms(uint32_t ms) {
    uint32_t t0 = sys_millis();
    while (sys_millis() - t0 < ms) { if (sys_yield()) return; }
}

static void play_morse(const char* pat) {
    tx_active = 1;
    for (int i = 0; pat[i]; ++i) {
        char c = pat[i];
        if (c == '.' || c == '-') {
            uint32_t dur = (c == '.') ? 95u : 285u;
            // Visual flash lamp on top half while CW tone sounds
            gfx_round_rect(12, 22, 216, 56, 8, COL_YELLOW);
            gfx_text_scaled(56, 38, MORSE_LBL[msg_idx], COL_BLACK, COL_TRANSPARENT, 3);
            gfx_present();
            audio_tone(720, dur);
            sleep_ms(dur + 20u);
            gfx_round_rect(12, 22, 216, 56, 8, COL_SLATE);
            gfx_text_scaled(56, 38, MORSE_LBL[msg_idx], COL_YELLOW, COL_TRANSPARENT, 3);
            gfx_present();
            sleep_ms(95u);
        } else {
            sleep_ms(220u);
        }
    }
    tx_active = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; msg_idx = 0; dtmf_idx = 0; tx_active = 0;
    sys_log("dtmf_morse.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        mode = 1 - mode;
        set_st(mode == 0 ? "Morse CW Visual+Audio" : "DTMF Tone Pad");
    } else if (inp & INPUT_KEY2_CLICK) {
        if (mode == 0) msg_idx = (msg_idx + 1) % 4;
        else           dtmf_idx = (dtmf_idx + 1) % 12;
    } else if (inp & INPUT_KEY1_CLICK) {
        if (mode == 0) {
            set_st("Transmitting CW Beacon...");
            play_morse(MORSE_PAT[msg_idx]);
            set_st("Morse Beacon Sent!");
        } else {
            audio_tone(DTMF_LO[dtmf_idx], 70);
            sleep_ms(75);
            audio_tone(DTMF_HZ[dtmf_idx], 110);
            set_st("DTMF Tone Emitted!");
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, mode == 0 ? "MORSE CW BEACON" : "DTMF TONE PAD", COL_CYAN, COL_SLATE);
    gfx_text(164, 4, "Hold[A]:Md", COL_YELLOW, COL_SLATE);

    if (mode == 0) {
        gfx_round_rect(12, 22, 216, 56, 8, COL_SLATE);
        gfx_text_scaled(28, 34, MORSE_LBL[msg_idx], COL_YELLOW, COL_TRANSPARENT, 3);
        gfx_text(14, 86, MORSE_PAT[msg_idx], COL_GREEN, COL_DARKBG);
    } else {
        // 4x3 keypad visual grid
        for (int i = 0; i < 12; ++i) {
            int col = i % 4, row = i / 4;
            int x = 14 + col * 54, y = 22 + row * 25;
            int sel = (i == dtmf_idx);
            uint16_t bg = sel ? rgb565(25, 95, 165) : COL_SLATE;
            gfx_round_rect(x, y, 48, 21, 4, bg);
            gfx_text_scaled(x + 18, y + 3, DTMF_KEY[i], sel ? COL_YELLOW : COL_WHITE, COL_TRANSPARENT, 2);
        }
    }

    gfx_text(6, 105, status, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Emit Hold[A]Mode [B]Next", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
