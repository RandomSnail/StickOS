#include "stickos_v1.h"

static uint16_t* fb = 0;
static int       mode = 0; // 0 = FFT Spectrum, 1 = Chromatic Guitar Tuner, 2 = Tone Gen
static int       mic_ok = 0;
static int       tone_idx = 0;
static uint8_t   peaks[32];

static const char* NOTE_NAMES[12] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
};

// Standard Guitar E2 A2 D3 G3 B3 E4 MIDI notes: 40, 45, 50, 55, 59, 64
static const int32_t GUITAR_MIDI[6] = {40, 45, 50, 55, 59, 64};
static const char*   GUITAR_LBL[6]  = {"E2", "A2", "D3", "G3", "B3", "E4"};

// Reference tone generator table
static const uint32_t TONE_HZ[8]  = {440, 82, 110, 147, 196, 247, 330, 1000};
static const char*    TONE_NM[8]  = {"A4 440Hz", "E2  82Hz", "A2 110Hz", "D3 147Hz",
                                     "G3 196Hz", "B3 247Hz", "E4 330Hz", "TEST 1kHz"};

static void fmt_u32(char* out, const char* pre, uint32_t v, const char* suf) {
    int p = 0;
    while (pre[p]) { out[p] = pre[p]; p++; }
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) out[p++] = t[--n];
    int s = 0;
    while (suf[s]) { out[p++] = suf[s++]; }
    out[p] = 0;
}

static void fmt_cents(char* out, int32_t c) {
    int p = 0;
    if (c > 0) out[p++] = '+';
    else if (c < 0) { out[p++] = '-'; c = -c; }
    else out[p++] = ' ';
    if (c >= 10) out[p++] = (char)('0' + (c / 10) % 10);
    out[p++] = (char)('0' + (c % 10));
    out[p++] = 'c';
    out[p]   = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0;
    tone_idx = 0;
    for (int i = 0; i < 32; ++i) peaks[i] = 0;
    mic_ok = audio_mic_start();
    sys_log("fft_tuner.wasm v2 initialized (FFT + 3x Guitar Tuner + Tone Gen)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_CLICK) {
        mode = (mode + 1) % 3;
        if (mode == 2) {
            if (mic_ok) { audio_mic_stop(); mic_ok = 0; }
        } else {
            if (!mic_ok) mic_ok = audio_mic_start();
        }
    }

    if (mode == 2) {
        if (inp & INPUT_KEY2_CLICK) {
            tone_idx = (tone_idx + 1) % 8;
        }
        if (inp & INPUT_KEY1_LONG) {
            audio_tone(TONE_HZ[tone_idx], 450);
        }
    } else if (!mic_ok) {
        mic_ok = audio_mic_start();
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);

    if (mode == 0) {
        // --- Mode 0: 32-Band FFT Spectrum Analyzer ---
        uint8_t bins[32];
        uint32_t peak_hz = 0, db_x10 = 200;
        for (int i = 0; i < 32; ++i) bins[i] = 0;
        audio_fft_read(bins, &peak_hz, &db_x10);

        char hdr_hz[16], hdr_db[16];
        fmt_u32(hdr_hz, "", peak_hz, "Hz");
        fmt_u32(hdr_db, "", db_x10 / 10, "dB");

        gfx_text(4, 4, "FFT SPECTRUM", COL_CYAN, COL_SLATE);
        gfx_text(114, 4, hdr_hz, COL_YELLOW, COL_SLATE);
        gfx_text(192, 4, hdr_db, COL_GREEN, COL_SLATE);

        const int base_y = 113;
        const int max_h  = 90;
        for (int i = 0; i < 32; ++i) {
            int h = (bins[i] * max_h) / 255;
            if (h > peaks[i]) peaks[i] = (uint8_t)h;
            else if (peaks[i] > 1) peaks[i] -= 2;

            int x = 8 + i * 7;
            uint16_t col = COL_CYAN;
            if (i >= 24)      col = COL_RED;
            else if (i >= 16) col = COL_YELLOW;
            else if (i >= 8)  col = COL_GREEN;

            if (h > 0) gfx_rect(x, base_y - h, 5, h, col);
            if (peaks[i] > 1) gfx_rect(x, base_y - peaks[i], 5, 2, COL_WHITE);
        }
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]Tuner/Tone     Hold[B]Exit", COL_WHITE, COL_SLATE);

    } else if (mode == 1) {
        // --- Mode 1: Huge 3x Chromatic Guitar Tuner ---
        float freq = 0.0f;
        int32_t cents = 0, midi = -1;
        uint32_t rms = 0;
        audio_pitch_read(&freq, &cents, &midi, &rms);

        gfx_text(4, 4, "GUITAR TUNER", COL_GREEN, COL_SLATE);
        gfx_text(136, 4, "ES8311 OFFLINE", COL_CYAN, COL_SLATE);

        // Closest standard guitar string highlight bar
        int closest_s = -1;
        int best_d = 999;
        if (midi >= 12) {
            for (int i = 0; i < 6; ++i) {
                int d = midi - GUITAR_MIDI[i];
                if (d < 0) d = -d;
                if (d < best_d) { best_d = d; closest_s = i; }
            }
        }
        for (int i = 0; i < 6; ++i) {
            int sx = 8 + i * 38;
            int hi = (i == closest_s && best_d <= 2);
            uint16_t bg = hi ? rgb565(20, 95, 55) : COL_SLATE;
            gfx_round_rect(sx, 20, 34, 13, 3, bg);
            gfx_text(sx + 10, 23, GUITAR_LBL[i], hi ? COL_WHITE : rgb565(135, 150, 170), bg);
        }

        if (midi >= 12 && midi <= 108 && freq > 50.0f) {
            int note_idx = midi % 12;
            int octave   = (midi / 12) - 1;
            int in_tune  = (cents >= -6 && cents <= 6);

            char nstr[6]; int np = 0;
            nstr[np++] = NOTE_NAMES[note_idx][0];
            if (NOTE_NAMES[note_idx][1]) nstr[np++] = NOTE_NAMES[note_idx][1];
            nstr[np++] = (char)('0' + (octave % 10));
            nstr[np] = 0;

            char cstr[10], fstr[16];
            fmt_cents(cstr, cents);
            fmt_u32(fstr, "", (uint32_t)(freq + 0.5f), " Hz");

            uint16_t col = in_tune ? COL_GREEN : ((cents < 0) ? COL_CYAN : COL_ORANGE);
            gfx_round_rect(12, 38, 108, 36, 5, COL_SLATE);
            gfx_text_scaled(28, 46, nstr, col, COL_TRANSPARENT, 3);

            gfx_round_rect(128, 38, 100, 36, 5, COL_SLATE);
            gfx_text_scaled(138, 43, fstr, COL_WHITE, COL_TRANSPARENT, 1);
            gfx_text_scaled(138, 56, in_tune ? "IN TUNE" : cstr, col, COL_TRANSPARENT, 2);

            // Precision needle gauge (-50c .. 0 .. +50c)
            gfx_round_rect(16, 82, 208, 16, 4, COL_SLATE);
            gfx_rect(119, 78, 2, 24, COL_GREEN);
            int nx = 120 + (cents * 96) / 50;
            if (nx < 22) nx = 22;
            if (nx > 218) nx = 218;
            gfx_round_rect(nx - 4, 80, 9, 20, 2, col);
            gfx_text(16, 103, "-50c", rgb565(130, 150, 170), COL_BLACK);
            gfx_text(196, 103, "+50c", rgb565(130, 150, 170), COL_BLACK);
        } else {
            gfx_round_rect(24, 46, 192, 34, 5, COL_SLATE);
            gfx_text(44, 59, "Pluck a string or hum...", rgb565(160, 180, 200), COL_SLATE);
            gfx_round_rect(20, 90, 200, 10, 3, COL_SLATE);
            gfx_rect(119, 86, 2, 18, COL_GREEN);
        }
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]Tone Gen       Hold[B]Exit", COL_WHITE, COL_SLATE);

    } else {
        // --- Mode 2: Acoustic Reference Tone Generator (AW8737) ---
        gfx_text(4, 4, "TONE GENERATOR", COL_ORANGE, COL_SLATE);
        gfx_text(146, 4, "AW8737 SPKR", COL_YELLOW, COL_SLATE);

        gfx_round_rect(18, 26, 204, 46, 6, COL_SLATE);
        gfx_text_scaled(44, 40, TONE_NM[tone_idx], COL_YELLOW, COL_TRANSPARENT, 2);

        gfx_text(30, 82, "Hold [A] to play reference tone", COL_CYAN, COL_BLACK);
        gfx_text(30, 96, "Press [B] to cycle pitch", rgb565(160, 180, 200), COL_BLACK);

        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]FFT Hold[A]Play [B]Pitch", COL_WHITE, COL_SLATE);
    }

    gfx_present();
    sys_yield();
}
