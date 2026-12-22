#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static uint32_t  bpm = 120;
static int       running = 1;
static int       beats_per_bar = 4; // 4, 3, 6
static int       cur_beat = 0;
static uint32_t  last_beat_ms = 0;
static uint32_t  flash_until_ms = 0;
static uint32_t  last_tap_ms = 0;
static int       silent_mode = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    bpm = 120; running = 1; beats_per_bar = 4; cur_beat = 0;
    silent_mode = 0; last_tap_ms = 0;
    last_beat_ms = sys_millis();
    sys_log("metronome.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    // [A] Tap-Tempo (or step BPM if >1.8s since last tap)
    if (inp & INPUT_KEY1_CLICK) {
        uint32_t dt = now - last_tap_ms;
        last_tap_ms = now;
        if (dt >= 260 && dt <= 1600) {
            bpm = 60000u / dt;
            if (bpm < 40) bpm = 40;
            if (bpm > 220) bpm = 220;
        } else {
            bpm += 10;
            if (bpm > 220) bpm = 60;
        }
        running = 1;
    }
    if (inp & INPUT_KEY1_LONG) {
        silent_mode = !silent_mode;
    }
    if (inp & INPUT_KEY2_CLICK) {
        beats_per_bar = (beats_per_bar == 4) ? 3 : ((beats_per_bar == 3) ? 6 : 4);
        cur_beat = 0;
    }

    uint32_t period_ms = 60000u / bpm;
    if (running && (now - last_beat_ms) >= period_ms) {
        last_beat_ms = now;
        cur_beat = (cur_beat + 1) % beats_per_bar;
        flash_until_ms = now + 90u;
        if (!silent_mode) {
            audio_tone(cur_beat == 0 ? 1760 : 1100, 28);
        }
    }

    int flash = (now < flash_until_ms);
    uint16_t bg = (flash && cur_beat == 0) ? rgb565(35, 85, 45) : COL_DARKBG;
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, bg);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "METRONOME", COL_CYAN, COL_SLATE);
    gfx_text(104, 4, silent_mode ? "VISUAL" : "AUDIO ", silent_mode ? COL_ORANGE : COL_GREEN, COL_SLATE);
    char sig[6] = {(char)('0' + beats_per_bar), '/', '4', 0};
    gfx_text(204, 4, sig, COL_YELLOW, COL_SLATE);

    // Big 4x BPM display
    gfx_round_rect(20, 22, 200, 48, 8, COL_SLATE);
    char bs[8]; fmt_u32(bs, bpm);
    gfx_text_scaled(44, 31, bs, flash ? COL_YELLOW : COL_WHITE, COL_TRANSPARENT, 4);
    gfx_text_scaled(146, 45, "BPM", COL_CYAN, COL_TRANSPARENT, 2);

    // Beat indicator pills
    int gap = 216 / beats_per_bar;
    for (int i = 0; i < beats_per_bar; ++i) {
        int x = 12 + i * gap;
        int w = gap - 6;
        int active = (i == cur_beat);
        uint16_t col = active ? (i == 0 ? COL_ORANGE : COL_GREEN) : COL_SLATE;
        gfx_round_rect(x, 78, w, 18, 5, col);
    }

    // Smooth pendulum swing bar
    uint32_t phase = ((now - last_beat_ms) * 200u) / period_ms;
    if (phase > 200) phase = 200;
    int px = (cur_beat & 1) ? (220 - (int)phase) : (20 + (int)phase);
    gfx_round_rect(18, 103, 204, 8, 3, COL_SLATE);
    gfx_round_rect(px - 8, 101, 16, 12, 4, COL_CYAN);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]TapBPM Hold[A]Mute [B]Sig", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
