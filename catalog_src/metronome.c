#include "../apps_demo/include/stickos_v1.h"

// Pro Musician's Metronome: Tap-Tempo + Fine BPM + Subdivisions + Time Signatures + VFS Save
static uint16_t* fb = 0;
static uint32_t  bpm = 120;
static int       running = 1;
static int       sig_idx = 2; // 0=2/4, 1=3/4, 2=4/4, 3=6/8
static int       subdiv  = 1; // 1=Quarter, 2=Eighth, 3=Triplet
static int       mode    = 0; // 0=Perform (Tap/Sig), 1=Tune (+5BPM / Subdiv / Mute)
static int       cur_beat = 0, cur_sub = 0;
static uint32_t  last_tick_ms = 0;
static uint32_t  flash_until_ms = 0;
static uint32_t  last_tap_ms = 0;
static int       silent_mode = 0;

static const uint8_t SIG_BEATS[4] = {2, 3, 4, 6};
static const char*   SIG_LBL[4]   = {"2/4", "3/4", "4/4", "6/8"};
static const char*   SUB_LBL[3]   = {"1/4 ", "1/8 ", "TRIP"};

typedef struct { uint32_t magic, bpm, sig, sub, silent; } metro_cfg_t;

static void save_cfg(void) {
    metro_cfg_t c = {0x3E700001u, bpm, (uint32_t)sig_idx, (uint32_t)subdiv, (uint32_t)silent_mode};
    int32_t fd = vfs_open("metro.bin", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, &c, sizeof(c)); vfs_close(fd); }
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
    bpm = 120; running = 1; sig_idx = 2; subdiv = 1; mode = 0;
    cur_beat = 0; cur_sub = 0; silent_mode = 0; last_tap_ms = 0;
    metro_cfg_t c;
    int32_t fd = vfs_open("metro.bin", VFS_MODE_READ);
    if (fd >= 0) {
        if (vfs_read(fd, &c, sizeof(c)) == (int32_t)sizeof(c) && c.magic == 0x3E700001u) {
            if (c.bpm >= 40 && c.bpm <= 240) bpm = c.bpm;
            sig_idx = (int)(c.sig % 4u);
            subdiv  = (c.sub >= 1 && c.sub <= 3) ? (int)c.sub : 1;
            silent_mode = (int)(c.silent & 1u);
        }
        vfs_close(fd);
    }
    last_tick_ms = sys_millis();
    sys_log("metronome.wasm initialized (subdivisions + fine BPM + VFS)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        mode = 1 - mode;
        audio_tone(mode ? 1320 : 960, 25);
    } else if (mode == 0) {
        if (inp & INPUT_KEY1_CLICK) {
            uint32_t dt = now - last_tap_ms;
            last_tap_ms = now;
            if (dt >= 250 && dt <= 1500) {
                bpm = 60000u / dt;
                if (bpm < 40) bpm = 40; if (bpm > 240) bpm = 240;
                save_cfg();
            } else {
                running = !running;
            }
        }
        if (inp & INPUT_KEY2_CLICK) {
            sig_idx = (sig_idx + 1) % 4;
            cur_beat = 0; cur_sub = 0;
            save_cfg();
        }
    } else {
        if (inp & INPUT_KEY1_CLICK) {
            bpm += 5; if (bpm > 240) bpm = 40;
            save_cfg();
        }
        if (inp & INPUT_KEY2_CLICK) {
            subdiv = (subdiv % 3) + 1;
            if (subdiv == 1) silent_mode = !silent_mode;
            cur_sub = 0;
            save_cfg();
        }
    }

    int beats = SIG_BEATS[sig_idx];
    uint32_t beat_ms = 60000u / bpm;
    uint32_t sub_ms  = beat_ms / (uint32_t)subdiv;
    if (sub_ms < 40u) sub_ms = 40u;

    if (running && (now - last_tick_ms) >= sub_ms) {
        last_tick_ms = now;
        cur_sub = (cur_sub + 1) % subdiv;
        if (cur_sub == 0) {
            cur_beat = (cur_beat + 1) % beats;
            flash_until_ms = now + 85u;
            if (!silent_mode) audio_tone(cur_beat == 0 ? 1860 : 1180, 26);
        } else {
            if (!silent_mode) audio_tone(780, 14);
        }
    }

    int flash = (now < flash_until_ms);
    uint16_t bg = (flash && cur_beat == 0) ? rgb565(30, 75, 40) : COL_DARKBG;
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, bg);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, mode ? "METRO [TUNE]" : "METRO [PLAY]", mode ? COL_YELLOW : COL_CYAN, COL_SLATE);
    gfx_text(96, 4, SUB_LBL[subdiv - 1], COL_MAGENTA, COL_SLATE);
    gfx_text(136, 4, silent_mode ? "MUTE" : "SND ", silent_mode ? COL_ORANGE : COL_GREEN, COL_SLATE);
    gfx_text(196, 4, SIG_LBL[sig_idx], COL_YELLOW, COL_SLATE);

    gfx_round_rect(14, 21, 212, 48, 8, COL_SLATE);
    char bs[8]; fmt_u32(bs, bpm);
    gfx_text_scaled(30, 30, bs, flash ? COL_YELLOW : COL_WHITE, COL_TRANSPARENT, 4);
    gfx_text_scaled(134, 34, "BPM", COL_CYAN, COL_TRANSPARENT, 2);
    char ms_s[12]; fmt_u32(ms_s, beat_ms);
    int ml = 0; while (ms_s[ml]) ml++; ms_s[ml++] = 'm'; ms_s[ml++] = 's'; ms_s[ml] = 0;
    gfx_text(134, 54, ms_s, rgb565(160, 185, 205), COL_SLATE);

    int gap = 216 / beats;
    for (int i = 0; i < beats; ++i) {
        int x = 12 + i * gap, w = gap - 6;
        uint16_t col = (i == cur_beat && running) ? (i == 0 ? COL_ORANGE : COL_GREEN) : COL_SLATE;
        gfx_round_rect(x, 76, w, 18, 5, col);
    }

    uint32_t phase = ((now - last_tick_ms) * 200u) / sub_ms;
    if (phase > 200) phase = 200;
    int px = (cur_beat & 1) ? (220 - (int)phase) : (20 + (int)phase);
    gfx_round_rect(18, 102, 204, 8, 3, COL_SLATE);
    gfx_round_rect(px - 8, 100, 16, 12, 4, COL_CYAN);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, mode ? "[A]+5BPM [B]Sub/Mute Hold[A]Play" : "[A]Tap/Go [B]Sig Hold[A]Tune", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
