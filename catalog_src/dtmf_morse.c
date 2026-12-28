#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       mode = 0;      // 0 = Morse CW, 1 = Repeat Beacon, 2 = DTMF Pad
static int       msg_idx = 0;
static int       wpm_idx = 1;   // 0=10WPM, 1=15WPM, 2=22WPM
static int       dtmf_idx = 0;
static int       beacon_on = 0;
static uint32_t  next_beacon_ms = 0;
static char      custom_msg[24] = "";
static int       has_custom = 0;
static char      dial_hist[15] = "";
static int       dial_len = 0;
static char      status[38] = "[A]Send  Hld[A]Mode  [B]Next";

static const uint32_t DOT_MS[3] = { 120u, 80u, 55u };
static const char*    WPM_LBL[3] = { "10WPM", "15WPM", "22WPM" };

static const char* BUILTIN_MSG[5] = {
    "SOS", "CQ DE S3", "STICKOS", "73 DE M5", "HELP"
};

static const char* MORSE_AZ[26] = {
    ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---",
    "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-",
    "..-", "...-", ".--", "-..-", "-.--", "--.."
};
static const char* MORSE_09[10] = {
    "-----", ".----", "..---", "...--", "....-",
    ".....", "-....", "--...", "---..", "----."
};

static const char*    DTMF_KEY[12] = {"1","2","3","4","5","6","7","8","9","*","0","#"};
static const uint32_t DTMF_LO[12]  = {697,697,697, 770,770,770, 852,852,852, 941,941,941};
static const uint32_t DTMF_HI[12]  = {1209,1336,1477, 1209,1336,1477, 1209,1336,1477, 1209,1336,1477};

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

static void set_st(const char* s) {
    int i = 0; while (s[i] && i < 37) { status[i] = s[i]; i++; } status[i] = 0;
}

static const char* cur_msg(void) {
    if (has_custom && msg_idx == 5) return custom_msg;
    return BUILTIN_MSG[msg_idx % 5];
}

static const char* char_to_morse(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    if (c >= 'A' && c <= 'Z') return MORSE_AZ[c - 'A'];
    if (c >= '0' && c <= '9') return MORSE_09[c - '0'];
    return 0;
}

static void build_morse_preview(const char* txt, char* out, int max_len) {
    int k = 0;
    for (int i = 0; txt[i] && k < max_len - 2; ++i) {
        if (txt[i] == ' ') {
            if (k < max_len - 2) out[k++] = '/';
            if (k < max_len - 2) out[k++] = ' ';
            continue;
        }
        const char* m = char_to_morse(txt[i]);
        if (!m) continue;
        for (int j = 0; m[j] && k < max_len - 2; ++j) out[k++] = m[j];
        if (k < max_len - 2) out[k++] = ' ';
    }
    out[k] = 0;
}

static int sleep_ms_abort(uint32_t ms) {
    uint32_t t0 = sys_millis();
    while (sys_millis() - t0 < ms) {
        if (sys_yield()) return 1;
        uint32_t inp = input_poll();
        if (inp & INPUT_KEY2_LONG) return 1;
    }
    return 0;
}

static void send_morse_text(const char* txt) {
    uint32_t dot = DOT_MS[wpm_idx];
    for (int i = 0; txt[i]; ++i) {
        if (txt[i] == ' ') {
            if (sleep_ms_abort(dot * 5u)) return;
            continue;
        }
        const char* m = char_to_morse(txt[i]);
        if (!m) continue;
        for (int j = 0; m[j]; ++j) {
            uint32_t dur = (m[j] == '-') ? (dot * 3u) : dot;
            gfx_round_rect(10, 22, 220, 52, 8, COL_YELLOW);
            gfx_text_scaled(24, 34, txt, COL_BLACK, COL_TRANSPARENT, 3);
            gfx_present();
            audio_tone(740, dur);
            if (sleep_ms_abort(dur + 15u)) return;
            gfx_round_rect(10, 22, 220, 52, 8, COL_SLATE);
            gfx_text_scaled(24, 34, txt, COL_YELLOW, COL_TRANSPARENT, 3);
            gfx_present();
            if (sleep_ms_abort(dot)) return;
        }
        if (sleep_ms_abort(dot * 2u)) return;
    }
}

static void load_custom_msg(void) {
    int32_t fd = vfs_open("msg.txt", VFS_MODE_READ);
    if (fd < 0) { has_custom = 0; return; }
    char buf[32];
    int32_t n = vfs_read(fd, buf, 23);
    vfs_close(fd);
    if (n <= 0) { has_custom = 0; return; }
    int k = 0;
    for (int i = 0; i < n && k < 20; ++i) {
        char c = buf[i];
        if (c == '\r' || c == '\n') break;
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        custom_msg[k++] = c;
    }
    custom_msg[k] = 0;
    has_custom = (k > 0);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; msg_idx = 0; wpm_idx = 1; dtmf_idx = 0;
    beacon_on = 0; next_beacon_ms = 0; dial_len = 0; dial_hist[0] = 0;
    load_custom_msg();
    sys_log("dtmf_morse.wasm v2 initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();
    int total_msgs = has_custom ? 6 : 5;

    if (inp & INPUT_KEY1_LONG) {
        mode = (mode + 1) % 3;
        beacon_on = 0;
        if (mode == 0) set_st("Single-Shot Morse CW (msg.txt ok)");
        else if (mode == 1) set_st("Auto-Loop CW Beacon + WPM Tune");
        else set_st("12-Key DTMF Tone Pad & Dialer");
        audio_tone(960 + (uint32_t)mode * 180u, 22);
    } else if (inp & INPUT_KEY2_CLICK) {
        if (mode == 0) {
            msg_idx = (msg_idx + 1) % total_msgs;
            audio_tone(820, 15);
        } else if (mode == 1) {
            wpm_idx = (wpm_idx + 1) % 3;
            audio_tone(1000 + (uint32_t)wpm_idx * 150u, 18);
        } else {
            dtmf_idx = (dtmf_idx + 1) % 12;
            audio_tone(880, 12);
        }
    } else if (inp & INPUT_KEY1_CLICK) {
        if (mode == 0) {
            set_st("Sending Morse CW...");
            send_morse_text(cur_msg());
            set_st("CW Transmission Complete!");
        } else if (mode == 1) {
            beacon_on = !beacon_on;
            next_beacon_ms = now;
            set_st(beacon_on ? "Auto-Beacon LOOP ACTIVE!" : "Auto-Beacon Stopped");
            audio_tone(beacon_on ? 1400 : 520, 30);
        } else {
            audio_tone(DTMF_LO[dtmf_idx], 70);
            sleep_ms_abort(72);
            audio_tone(DTMF_HI[dtmf_idx], 105);
            if (dial_len < 14) {
                dial_hist[dial_len++] = DTMF_KEY[dtmf_idx][0];
                dial_hist[dial_len] = 0;
            } else {
                for (int i = 0; i < 13; ++i) dial_hist[i] = dial_hist[i + 1];
                dial_hist[13] = DTMF_KEY[dtmf_idx][0];
                dial_hist[14] = 0;
            }
            char fb_s[32];
            char* fp = put_str(fb_s, "DTMF ");
            fp = put_str(fp, DTMF_KEY[dtmf_idx]);
            fp = put_str(fp, ": ");
            fp = put_u(fp, DTMF_LO[dtmf_idx]);
            fp = put_str(fp, "+");
            fp = put_u(fp, DTMF_HI[dtmf_idx]);
            put_str(fp, "Hz");
            set_st(fb_s);
        }
    }

    if (mode == 1 && beacon_on && now >= next_beacon_ms) {
        send_morse_text(cur_msg());
        next_beacon_ms = sys_millis() + 3500u;
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    const char* hdr = (mode == 0) ? "MORSE CW BEACON" :
                      (mode == 1) ? "CW LOOP BEACON" : "DTMF TONE PAD";
    gfx_text(4, 4, hdr, COL_CYAN, COL_SLATE);
    gfx_text(182, 4, mode < 2 ? WPM_LBL[wpm_idx] : "DUAL-F", COL_YELLOW, COL_SLATE);

    if (mode < 2) {
        const char* txt = cur_msg();
        uint16_t cbg = (mode == 1 && beacon_on) ? rgb565(120, 48, 12) : COL_SLATE;
        gfx_round_rect(10, 22, 220, 52, 8, cbg);
        gfx_text_scaled(20, 34, txt, COL_YELLOW, COL_TRANSPARENT, 3);
        char mprev[38];
        build_morse_preview(txt, mprev, 37);
        gfx_text(10, 82, mprev, COL_GREEN, COL_DARKBG);
        if (mode == 1) {
            gfx_text(10, 94, beacon_on ? "LOOP: ON (every 3.5s)  [B]WPM" : "LOOP: OFF  [A]Start  [B]WPM",
                     beacon_on ? COL_ORANGE : COL_CYAN, COL_DARKBG);
        }
    } else {
        for (int i = 0; i < 12; ++i) {
            int col = i % 4, row = i / 4;
            int x = 14 + col * 54, y = 20 + row * 23;
            int sel = (i == dtmf_idx);
            uint16_t bg = sel ? rgb565(25, 95, 165) : COL_SLATE;
            gfx_round_rect(x, y, 48, 19, 4, bg);
            gfx_text_scaled(x + 18, y + 2, DTMF_KEY[i], sel ? COL_YELLOW : COL_WHITE, COL_TRANSPARENT, 2);
        }
        char dl[24];
        put_str(put_str(dl, "DIAL: "), dial_len ? dial_hist : "(none)");
        gfx_text(10, 91, dl, COL_CYAN, COL_DARKBG);
    }

    gfx_text(8, 105, status, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Emit Hld[A]Mode [B]Next Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
