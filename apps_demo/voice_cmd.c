#include "stickos_v1.h"

static uint16_t* fb = 0;
static int       mic_ok = 0;
static uint8_t   cfg[2] = {1, 0}; // cfg[0]=sens(0..2), cfg[1]=profile(0..2)
static uint32_t  last_cmd = 0;
static uint32_t  flash_until_ms = 0;
static char      last_action[36] = "Clap/Say 1x, 2x, or 3x";

static const uint32_t THRESHOLDS[3] = {900, 1600, 2600};
static const char*    SENS_NAMES[3] = {"HIGH", "MED ", "LOW "};
static const char*    PROF_NAMES[3] = {"IR+TONE", "CHIMES ", "SILENT "};

static void set_act(const char* s) {
    int i = 0;
    while (s[i] && i < 35) { last_action[i] = s[i]; i++; }
    last_action[i] = 0;
}

static void save_cfg(void) {
    int32_t fd = vfs_open("cfg.bin", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, cfg, 2); vfs_close(fd); }
}

static void load_cfg(void) {
    int32_t fd = vfs_open("cfg.bin", VFS_MODE_READ);
    if (fd >= 0) {
        if (vfs_read(fd, cfg, 2) == 2) {
            if (cfg[0] > 2) cfg[0] = 1;
            if (cfg[1] > 2) cfg[1] = 0;
        }
        vfs_close(fd);
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    load_cfg();
    last_cmd = 0;
    flash_until_ms = 0;
    mic_ok = audio_mic_start();
    sys_log("voice_cmd.wasm v2 initialized (saved cfg + action profiles)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!mic_ok) mic_ok = audio_mic_start();

    uint32_t inp = input_poll();
    uint32_t now = sys_millis();

    if (inp & INPUT_KEY1_CLICK) {
        cfg[0] = (uint8_t)((cfg[0] + 1) % 3);
        save_cfg();
    }
    if (inp & INPUT_KEY2_CLICK) {
        cfg[1] = (uint8_t)((cfg[1] + 1) % 3);
        save_cfg();
    }

    uint32_t rms = 0;
    int8_t wave[64];
    for (int i = 0; i < 64; ++i) wave[i] = 0;

    uint32_t th = THRESHOLDS[cfg[0]];
    int32_t trig = audio_cadence_poll(th, &rms, wave);
    if (trig > 0) {
        last_cmd = (uint32_t)trig;
        if (cfg[1] == 0) {
            if (trig == 1)      { set_act("1x -> IR Power Blast!"); ir_tx_nec(0x00, 0x45); }
            else if (trig == 2) { set_act("2x -> Acoustic Chime!"); audio_tone(1320, 120); }
            else                { set_act("3x -> Visual Alert!");   flash_until_ms = now + 700; }
        } else if (cfg[1] == 1) {
            uint32_t hz = (trig == 1) ? 880 : (trig == 2 ? 1320 : 1760);
            audio_tone(hz, 110);
            set_act(trig == 1 ? "1x -> 880Hz Tone" : (trig == 2 ? "2x -> 1320Hz Tone" : "3x -> 1760Hz Tone"));
        } else {
            flash_until_ms = now + 600;
            set_act(trig == 1 ? "1x Silent Flash" : (trig == 2 ? "2x Silent Flash" : "3x Silent Flash"));
        }
    }

    uint16_t bg = (now < flash_until_ms) ? rgb565(30, 115, 60) : COL_DARKBG;
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, bg);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "VOICE CMD", COL_CYAN, COL_SLATE);
    gfx_text(74, 4, PROF_NAMES[cfg[1]], COL_GREEN, COL_SLATE);
    gfx_text(162, 4, "S:", COL_WHITE, COL_SLATE);
    gfx_text(174, 4, SENS_NAMES[cfg[0]], COL_YELLOW, COL_SLATE);

    // Waveform viewport
    gfx_round_rect(8, 21, 180, 44, 4, COL_BLACK);
    gfx_rect(10, 43, 176, 1, rgb565(35, 50, 70));
    for (int i = 0; i < 64; ++i) {
        int x = 12 + (i * 172) / 64;
        int y = 43 - (wave[i] * 18) / 127;
        if (y < 23) y = 23;
        if (y > 63) y = 63;
        int h = (y < 43) ? (43 - y) : (y - 43);
        int top = (y < 43) ? y : 43;
        gfx_rect(x, top, 2, h > 0 ? h : 1, (rms >= th) ? COL_GREEN : COL_CYAN);
    }

    // Large 2x cadence badge on the right
    uint16_t bbg = last_cmd ? rgb565(25, 85, 130) : COL_SLATE;
    gfx_round_rect(194, 21, 38, 44, 5, bbg);
    char cbuf[4] = "--";
    if (last_cmd >= 1 && last_cmd <= 9) {
        cbuf[0] = (char)('0' + last_cmd); cbuf[1] = 'x'; cbuf[2] = 0;
    }
    gfx_text_scaled(201, 35, cbuf, last_cmd ? COL_YELLOW : rgb565(130, 145, 165), COL_TRANSPARENT, 2);

    // RMS Level meter + Threshold tick
    gfx_round_rect(8, 70, 224, 9, 3, COL_SLATE);
    int lvl_w = (int)((rms * 224u) / 4000u);
    if (lvl_w > 224) lvl_w = 224;
    if (lvl_w > 0) gfx_round_rect(8, 70, lvl_w, 9, 3, (rms >= th) ? COL_GREEN : COL_YELLOW);
    int th_x = 8 + (int)((th * 224u) / 4000u);
    gfx_rect(th_x, 68, 2, 13, COL_RED);

    gfx_text(8, 86,  "1x / 2x / 3x Cadence Trigger", rgb565(150, 175, 200), bg);
    gfx_text(8, 101, last_action, last_cmd ? COL_GREEN : COL_YELLOW, bg);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Sens [B]Profile  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
