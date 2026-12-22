#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int recording = 0;
static int take_num = 1;
static uint32_t rec_bytes = 0, last_saved_bytes = 0;
static uint8_t vu_hist[48];
static int vu_pos = 0;

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0]='0'; o[1]=0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    recording = 0;
    take_num = 1;
    rec_bytes = 0;
    last_saved_bytes = 0;
    vu_pos = 0;
    for (int i = 0; i < 48; ++i) vu_hist[i] = 0;
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) {
        if (!recording) {
            char fn[24] = "memo_01.wav";
            fn[5] = (char)('0' + (take_num / 10) % 10);
            fn[6] = (char)('0' + (take_num % 10));
            if (audio_wav_start("voice_memo", fn)) {
                recording = 1;
                rec_bytes = 0;
            }
        } else {
            last_saved_bytes = audio_wav_stop();
            recording = 0;
            take_num++;
            if (take_num > 99) take_num = 1;
            audio_tone(1200, 50);
        }
    }

    if (recording) {
        uint32_t rms = 0;
        int32_t tot = audio_wav_pump(&rms);
        if (tot < 0) {
            last_saved_bytes = audio_wav_stop();
            recording = 0;
            take_num++;
        } else {
            rec_bytes = (uint32_t)tot;
            uint32_t h = rms / 90u;
            if (h > 44u) h = 44u;
            vu_hist[vu_pos] = (uint8_t)h;
            vu_pos = (vu_pos + 1) % 48;
        }
    }

    int has_sd = vfs_has_sd();
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "WAV VOICE MEMO", COL_CYAN, COL_SLATE);
    gfx_text(146, 4, has_sd ? "SD 2MB" : "FL 128K", has_sd ? COL_GREEN : COL_YELLOW, COL_SLATE);

    // Status pill
    uint16_t sbg = recording ? rgb565(170, 24, 24) : COL_SLATE;
    gfx_round_rect(6, 20, 228, 22, 4, sbg);
    gfx_text(12, 27, recording ? "REC 16kHz 16-bit PCM..." : "IDLE (Press [A] to Record)",
             COL_WHITE, sbg);

    // Scrolling VU waveform box
    gfx_round_rect(6, 46, 228, 48, 4, rgb565(12, 20, 30));
    for (int i = 0; i < 48; ++i) {
        int idx = (vu_pos + i) % 48;
        int h = vu_hist[idx];
        int x = 14 + i * 4;
        if (h > 0) {
            uint16_t c = (h > 30) ? COL_RED : ((h > 16) ? COL_YELLOW : COL_GREEN);
            gfx_rect(x, 70 - h / 2, 3, h, c);
        } else {
            gfx_rect(x, 70, 3, 1, rgb565(40, 55, 70));
        }
    }

    char kb[12], sec[12];
    uint32_t bytes = recording ? rec_bytes : last_saved_bytes;
    fmt_u(kb, bytes / 1024u);
    fmt_u(sec, bytes / 32000u); // 16000 Hz * 2 bytes/sample
    gfx_text(8, 100, "Size:", COL_CYAN, COL_DARKBG);
    gfx_text(44, 100, kb, COL_WHITE, COL_DARKBG);
    gfx_text(74, 100, "KB   Dur:", COL_CYAN, COL_DARKBG);
    gfx_text(134, 100, sec, COL_YELLOW, COL_DARKBG);
    gfx_text(158, 100, "s", COL_YELLOW, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Rec/Stop  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
