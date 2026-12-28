#include "../apps_demo/include/stickos_v1.h"

// 16-Step Chiptune Tracker: 3 Musical Scales + Adjustable BPM + Play/Pause + VFS Pattern Save
#define STEPS 16

static const uint32_t SCALES[3][8] = {
    {0, 523, 587, 659, 784, 880, 1046, 1175}, // C5 Pentatonic
    {0, 440, 494, 523, 587, 659,  784,  880}, // A4 Natural Minor
    {0, 440, 523, 587, 622, 659,  784,  880}  // A4 Cyber Blues
};
static const char* SCALE_N[3] = {"PENT", "MIN ", "BLUE"};
static const uint16_t BPMS[4] = {100, 125, 150, 185};

static uint8_t PATTERNS[4][STEPS] = {
    {1, 3, 4, 6, 4, 3, 2, 0, 1, 3, 5, 7, 6, 4, 3, 0}, // Retro Arp
    {1, 0, 1, 4, 5, 4, 3, 2, 1, 0, 3, 4, 6, 5, 4, 0}, // Chiptune Bounce
    {6, 5, 4, 3, 4, 5, 6, 7, 7, 0, 6, 4, 5, 0, 3, 1}, // Power-Up Run
    {1, 1, 4, 0, 3, 3, 5, 0, 6, 5, 4, 3, 2, 0, 1, 0}  // Arcade Boss
};

static uint16_t* fb = 0;
static int       pat_idx = 0;
static int       scale_idx = 0;
static int       bpm_idx = 1;
static int       ctrl_mode = 0; // 0=Edit Notes, 1=Transport/BPM/Scale/Pattern
static int       ctrl_sel = 0;  // 0=Play/Pause, 1=BPM, 2=Scale, 3=Pattern
static int       edit_step = 0;
static int       play_step = 0;
static int       playing = 1;
static uint32_t  last_step_ms = 0;

typedef struct {
    uint32_t magic;
    uint8_t  pats[4][STEPS];
    uint8_t  pat, scale, bpm, pad;
} seq_save_t;

static void save_seq(void) {
    seq_save_t s;
    s.magic = 0xC4190001u;
    for (int p = 0; p < 4; ++p)
        for (int i = 0; i < STEPS; ++i) s.pats[p][i] = PATTERNS[p][i];
    s.pat = (uint8_t)pat_idx; s.scale = (uint8_t)scale_idx; s.bpm = (uint8_t)bpm_idx; s.pad = 0;
    int32_t fd = vfs_open("seq.bin", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, &s, sizeof(s)); vfs_close(fd); }
}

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
    pat_idx = 0; scale_idx = 0; bpm_idx = 1; ctrl_mode = 0; ctrl_sel = 0;
    edit_step = 0; play_step = 0; playing = 1;
    seq_save_t s;
    int32_t fd = vfs_open("seq.bin", VFS_MODE_READ);
    if (fd >= 0) {
        if (vfs_read(fd, &s, sizeof(s)) == (int32_t)sizeof(s) && s.magic == 0xC4190001u) {
            for (int p = 0; p < 4; ++p)
                for (int i = 0; i < STEPS; ++i) PATTERNS[p][i] = s.pats[p][i] & 7u;
            pat_idx = s.pat % 4; scale_idx = s.scale % 3; bpm_idx = s.bpm % 4;
        }
        vfs_close(fd);
    }
    last_step_ms = sys_millis();
    sys_log("chiptune_seq.wasm initialized (16-step tracker + VFS)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        ctrl_mode = 1 - ctrl_mode;
        audio_tone(ctrl_mode ? 1320 : 980, 30);
    } else if (ctrl_mode == 0) {
        if (inp & INPUT_KEY2_CLICK) edit_step = (edit_step + 1) % STEPS;
        if (inp & INPUT_KEY1_CLICK) {
            PATTERNS[pat_idx][edit_step] = (uint8_t)((PATTERNS[pat_idx][edit_step] + 1) % 8);
            uint32_t hz = SCALES[scale_idx][PATTERNS[pat_idx][edit_step]];
            if (hz) audio_tone(hz, 55);
            save_seq();
        }
    } else {
        if (inp & INPUT_KEY2_CLICK) ctrl_sel = (ctrl_sel + 1) % 4;
        if (inp & INPUT_KEY1_CLICK) {
            if (ctrl_sel == 0) playing = !playing;
            else if (ctrl_sel == 1) { bpm_idx = (bpm_idx + 1) % 4; save_seq(); }
            else if (ctrl_sel == 2) { scale_idx = (scale_idx + 1) % 3; save_seq(); }
            else { pat_idx = (pat_idx + 1) % 4; save_seq(); }
            audio_tone(1200, 25);
        }
    }

    uint32_t step_ms = 15000u / BPMS[bpm_idx]; // 16th note
    if (playing && (now - last_step_ms) >= step_ms) {
        last_step_ms = now;
        play_step = (play_step + 1) % STEPS;
        uint32_t hz = SCALES[scale_idx][PATTERNS[pat_idx][play_step]];
        if (hz) audio_tone(hz, step_ms > 60 ? step_ms - 35 : 40);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, ctrl_mode ? "SEQ [SYNTH CTRL]" : "SEQ [16-STEP]", ctrl_mode ? COL_YELLOW : COL_MAGENTA, COL_SLATE);
    char bs[10]; fmt_u32(bs, BPMS[bpm_idx]);
    gfx_text(132, 4, bs, COL_CYAN, COL_SLATE);
    gfx_text(158, 4, SCALE_N[scale_idx], COL_GREEN, COL_SLATE);
    char pl[6] = "P1"; pl[1] = (char)('1' + pat_idx);
    gfx_text(204, 4, pl, COL_YELLOW, COL_SLATE);

    // 16 step bars (14px stride x 16 = 224px at x=8)
    for (int i = 0; i < STEPS; ++i) {
        int x = 8 + i * 14;
        int n = PATTERNS[pat_idx][i];
        int is_cur = (i == play_step && playing);
        int is_ed  = (i == edit_step && ctrl_mode == 0);

        uint16_t bg = is_ed ? rgb565(30, 85, 150) : ((i & 3) == 0 ? rgb565(22, 34, 50) : COL_SLATE);
        gfx_round_rect(x, 20, 12, 68, 2, bg);
        if (n > 0) {
            int h = n * 8;
            uint16_t c = is_cur ? COL_YELLOW : ((i & 3) == 0 ? COL_CYAN : COL_GREEN);
            gfx_round_rect(x + 2, 86 - h, 8, h, 2, c);
        }
        if (is_cur) gfx_rect(x + 2, 90, 8, 3, COL_ORANGE);
    }

    // Bottom 4 transport pills
    const char* cl[4] = {playing ? "PLAY" : "STOP", "BPM ", SCALE_N[scale_idx], pl};
    for (int i = 0; i < 4; ++i) {
        int x = 8 + i * 57;
        int s = (ctrl_mode == 1 && ctrl_sel == i);
        uint16_t bg = s ? rgb565(30, 95, 165) : COL_SLATE;
        gfx_round_rect(x, 97, 53, 17, 4, bg);
        gfx_text(x + 12, 102, cl[i], s ? COL_YELLOW : COL_WHITE, bg);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, ctrl_mode ? "[A]Change [B]Ctrl Hold[A]Notes" : "[A]Note [B]Step Hold[A]Ctrl", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
