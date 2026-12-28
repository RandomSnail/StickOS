#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int recording = 0;
static int view_list = 0;
static int vox_armed = 0;
static int take_num = 1;
static uint32_t rec_bytes = 0, last_saved_bytes = 0;
static uint32_t peak_rms = 0, clip_until_ms = 0;
static uint8_t vu_hist[52];
static int vu_pos = 0;
static char active_fn[20] = "memo_01.wav";
static char file_list_buf[256];
static int saved_count = 0;

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char* put_u(char* p, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { *p++ = '0'; *p = 0; return p; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    while (k--) *p++ = t[k];
    *p = 0;
    return p;
}

static char* put_2d(char* p, uint32_t v) {
    *p++ = (char)('0' + ((v / 10u) % 10u));
    *p++ = (char)('0' + (v % 10u));
    *p = 0;
    return p;
}

static void refresh_take_index(void) {
    file_list_buf[0] = 0;
    int32_t n = vfs_list(file_list_buf, sizeof(file_list_buf) - 1);
    if (n < 0) n = 0;
    file_list_buf[n] = 0;
    int max_num = 0;
    saved_count = 0;
    const char* p = file_list_buf;
    while (*p) {
        while (*p == '\n' || *p == '\r' || *p == ' ') p++;
        if (!*p) break;
        const char* s = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        int len = (int)(p - s);
        if (len >= 11 && s[0]=='m' && s[1]=='e' && s[2]=='m' && s[3]=='o' && s[4]=='_') {
            saved_count++;
            if (s[5] >= '0' && s[5] <= '9' && s[6] >= '0' && s[6] <= '9') {
                int v = (s[5] - '0') * 10 + (s[6] - '0');
                if (v > max_num) max_num = v;
            }
        }
    }
    take_num = (max_num >= 99) ? 1 : (max_num + 1);
}

static void make_fn(int num) {
    put_str(active_fn, "memo_01.wav");
    active_fn[5] = (char)('0' + ((num / 10) % 10));
    active_fn[6] = (char)('0' + (num % 10));
}

static void start_rec(void) {
    make_fn(take_num);
    if (audio_wav_start("voice_memo", active_fn)) {
        recording = 1;
        vox_armed = 0;
        view_list = 0;
        rec_bytes = 0;
        peak_rms = 0;
        audio_tone(1320, 25);
    }
}

static void stop_rec(void) {
    last_saved_bytes = audio_wav_stop();
    recording = 0;
    audio_tone(920, 40);
    refresh_take_index();
    make_fn(take_num);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    recording = 0; view_list = 0; vox_armed = 0;
    rec_bytes = 0; last_saved_bytes = 0; peak_rms = 0;
    clip_until_ms = 0; vu_pos = 0;
    for (int i = 0; i < 52; ++i) vu_hist[i] = 0;
    refresh_take_index();
    make_fn(take_num);
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) {
        if (!recording) start_rec();
        else stop_rec();
    }
    if (inp & INPUT_KEY1_LONG) {
        if (!recording) {
            vox_armed = !vox_armed;
            if (vox_armed) audio_mic_start();
            else audio_mic_stop();
            audio_tone(vox_armed ? 1480 : 620, 28);
        }
    }
    if (inp & INPUT_KEY2_CLICK) {
        if (!recording) {
            view_list = !view_list;
            if (view_list) refresh_take_index();
            audio_tone(880, 18);
        }
    }

    if (vox_armed && !recording) {
        uint8_t bins[32]; uint32_t phz = 0, db10 = 0;
        if (audio_fft_read(bins, &phz, &db10) && db10 >= 620u) {
            audio_mic_stop();
            start_rec();
        }
    }

    if (recording) {
        uint32_t rms = 0;
        int32_t tot = audio_wav_pump(&rms);
        if (tot < 0) {
            stop_rec();
        } else {
            rec_bytes = (uint32_t)tot;
            if (rms > peak_rms) peak_rms = rms;
            if (rms > 3600u) clip_until_ms = now + 500u;
            uint32_t h = rms / 85u;
            if (h > 42u) h = 42u;
            vu_hist[vu_pos] = (uint8_t)h;
            vu_pos = (vu_pos + 1) % 52;
        }
    }

    int has_sd = vfs_has_sd();
    uint32_t cap_bytes = has_sd ? (2048u * 1024u) : (128u * 1024u);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, view_list ? "SAVED VOICE MEMOS" : "WAV VOICE MEMO", COL_CYAN, COL_SLATE);
    gfx_text(148, 4, has_sd ? "SD 2MB" : "FL 128K", has_sd ? COL_GREEN : COL_YELLOW, COL_SLATE);

    if (view_list && !recording) {
        gfx_round_rect(6, 20, 228, 94, 5, rgb565(12, 20, 30));
        char hdr[28];
        put_str(put_u(put_str(hdr, "Files in VFS: "), (uint32_t)saved_count), " WAV");
        gfx_text(12, 25, hdr, COL_YELLOW, rgb565(12, 20, 30));
        const char* p = file_list_buf;
        int row = 0;
        while (*p && row < 6) {
            while (*p == '\n' || *p == '\r' || *p == ' ') p++;
            if (!*p) break;
            char line[34]; int k = 0;
            while (*p && *p != '\n' && *p != '\r') {
                if (k < 33) line[k++] = *p;
                p++;
            }
            line[k] = 0;
            gfx_text(14, 40 + row * 12, line, (row & 1) ? COL_CYAN : COL_WHITE, rgb565(12, 20, 30));
            row++;
        }
        if (row == 0) {
            gfx_text(14, 56, "(No .wav memos saved yet)", rgb565(140, 160, 180), rgb565(12, 20, 30));
        }
    } else {
        // Status pill
        uint16_t sbg = recording ? rgb565(170, 24, 24) : (vox_armed ? rgb565(150, 95, 12) : COL_SLATE);
        gfx_round_rect(6, 20, 228, 20, 4, sbg);
        char st[36];
        if (recording) {
            put_str(put_str(st, "REC "), active_fn);
        } else if (vox_armed) {
            put_str(st, "VOX ARMED: Speak to auto-rec!");
        } else {
            put_str(put_str(st, "NEXT: "), active_fn);
        }
        gfx_text(12, 26, st, COL_WHITE, sbg);
        if (now < clip_until_ms) {
            gfx_text(192, 26, "CLIP!", COL_YELLOW, sbg);
        } else {
            char cnt_s[12];
            put_str(put_u(put_str(cnt_s, "#"), (uint32_t)saved_count), " WAV");
            gfx_text(184, 26, cnt_s, COL_YELLOW, sbg);
        }

        // Scrolling VU waveform box
        uint16_t wbg = rgb565(10, 16, 26);
        gfx_round_rect(6, 44, 228, 44, 4, wbg);
        for (int i = 0; i < 52; ++i) {
            int idx = (vu_pos + i) % 52;
            int h = vu_hist[idx];
            int x = 14 + i * 4;
            if (h > 0) {
                uint16_t c = (h > 28) ? COL_RED : ((h > 14) ? COL_YELLOW : COL_GREEN);
                gfx_rect(x, 66 - h / 2, 3, h, c);
            } else {
                gfx_rect(x, 66, 3, 1, rgb565(35, 50, 68));
            }
        }

        // Capacity bar
        uint32_t bytes = recording ? rec_bytes : last_saved_bytes;
        uint32_t fill_w = (bytes >= cap_bytes) ? 224u : ((bytes * 224u) / cap_bytes);
        gfx_round_rect(6, 91, 228, 7, 2, COL_SLATE);
        if (fill_w > 2u) gfx_rect(8, 93, (int)fill_w, 3, fill_w > 190u ? COL_RED : COL_CYAN);

        // Elapsed MM:SS.t + KB readout
        uint32_t tenths = bytes / 3200u; // 16kHz * 2B = 32000 B/s -> 3200 B/0.1s
        uint32_t sec = tenths / 10u;
        char info[40];
        char* ip = put_str(info, "DUR ");
        ip = put_2d(ip, (sec / 60u) % 100u);
        *ip++ = ':';
        ip = put_2d(ip, sec % 60u);
        *ip++ = '.';
        *ip++ = (char)('0' + (tenths % 10u));
        ip = put_str(ip, "  ");
        ip = put_u(ip, bytes / 1024u);
        put_str(ip, " KB");
        gfx_text(8, 103, info, COL_YELLOW, COL_DARKBG);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Rec Hld[A]VOX [B]Files Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
