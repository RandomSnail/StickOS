#include "../apps_demo/include/stickos_v1.h"

// Multi-Band Sub-GHz OOK Decoder (315 / 433.92 / 868.35 MHz) with Pulse Graph & Rolling Log
#define LOG_N 3

static uint16_t* fb = 0;
static int       present = 0, demo = 0, band_idx = 1; // 0=315, 1=433.92, 2=868.35
static uint32_t  ver = 0, pkt_cnt = 0;
static char      log_hex[LOG_N][28];
static uint16_t  last_us[32];
static int       last_edges = 0;

static const char* BAND_LBL[3] = {"315MHz", "433MHz", "868MHz"};

static void put_hex2(char* out, uint8_t v) {
    const char* H = "0123456789ABCDEF";
    out[0] = H[(v >> 4) & 0xF]; out[1] = H[v & 0xF];
}

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0] = '0'; o[1] = 0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

static void push_log(const char* hex) {
    for (int r = LOG_N - 1; r > 0; --r)
        for (int i = 0; i < 28; ++i) log_hex[r][i] = log_hex[r - 1][i];
    int i = 0; while (hex[i] && i < 27) { log_hex[0][i] = hex[i]; i++; } log_hex[0][i] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    present = exp_cc1101_probe(&ver);
    demo = 0; band_idx = 1; pkt_cnt = 0; last_edges = 0;
    for (int r = 0; r < LOG_N; ++r) log_hex[r][0] = 0;
    push_log("Press [A] to capture OOK");
    sys_log("subghz_weather.wasm initialized (3 bands + pulse plot + log)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        band_idx = (band_idx + 1) % 3;
        audio_tone(1000 + (uint32_t)band_idx * 150u, 25);
    }
    if (inp & INPUT_KEY1_LONG) {
        if (!present) demo = !demo;
    } else if (inp & INPUT_KEY1_CLICK) {
        if (!present && !demo) {
            present = exp_cc1101_probe(&ver);
        } else if (present) {
            uint16_t us[128];
            int32_t n = exp_cc1101_capture((uint32_t)band_idx, us, 128, 700);
            if (n >= 16) {
                last_edges = n > 32 ? 32 : (int)n;
                for (int i = 0; i < last_edges; ++i) last_us[i] = us[i];
                uint8_t bytes[8] = {0,0,0,0,0,0,0,0};
                int nb = 0;
                for (int i = 0; i + 1 < n && nb < 64; i += 2) {
                    if (us[i] > 650) bytes[nb >> 3] |= (uint8_t)(1u << (7 - (nb & 7)));
                    nb++;
                }
                char hex[28]; int k = 0;
                for (int i = 0; i < 6; ++i) { put_hex2(hex + k, bytes[i]); k += 2; hex[k++] = ' '; }
                hex[k] = 0;
                push_log(hex);
                pkt_cnt++;
                int32_t fd = vfs_open("sensors.txt", VFS_MODE_APPEND);
                if (fd >= 0) {
                    vfs_write(fd, BAND_LBL[band_idx], 6); vfs_write(fd, " ", 1);
                    vfs_write(fd, hex, (uint32_t)k); vfs_write(fd, "\n", 1);
                    vfs_close(fd);
                }
                audio_tone(1480, 35);
            }
        } else if (demo) {
            uint32_t r = sys_trng();
            char hex[28]; int k = 0;
            for (int i = 0; i < 6; ++i) {
                put_hex2(hex + k, (uint8_t)((r >> ((i * 5) & 24)) ^ (i * 37)));
                k += 2; hex[k++] = ' ';
            }
            hex[k] = 0;
            push_log(hex);
            last_edges = 28;
            for (int i = 0; i < 28; ++i) last_us[i] = ((r >> (i & 15)) & 1u) ? 950u : 380u;
            pkt_cnt++;
            audio_tone(1480, 35);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, demo ? "SUBGHZ [DEMO]" : "SUBGHZ OOK RX", demo ? COL_ORANGE : COL_CYAN, COL_SLATE);
    gfx_text(112, 4, BAND_LBL[band_idx], COL_YELLOW, COL_SLATE);
    char pc[10] = "RX:"; fmt_u(pc + 3, pkt_cnt);
    gfx_text(176, 4, pc, COL_GREEN, COL_SLATE);

    if (present || demo) {
        // Pulse timing mini-waveform
        gfx_round_rect(6, 20, 228, 34, 4, rgb565(8, 16, 26));
        if (last_edges > 0) {
            for (int i = 0; i < last_edges && i < 28; ++i) {
                int h = (int)((last_us[i] * 26u) / 1400u);
                if (h < 3) h = 3; if (h > 26) h = 26;
                gfx_rect(10 + i * 8, 50 - h, 6, h, (i & 1) ? COL_CYAN : COL_GREEN);
            }
        } else {
            gfx_text(14, 33, "OOK pulse widths plot here", rgb565(120, 145, 170), rgb565(8, 16, 26));
        }

        // Rolling 3-frame log
        gfx_round_rect(6, 58, 228, 56, 4, COL_SLATE);
        gfx_text(10, 62, "DECODED FRAMES (sensors.txt):", rgb565(150, 175, 200), COL_SLATE);
        for (int r = 0; r < LOG_N; ++r) {
            if (log_hex[r][0]) gfx_text(10, 74 + r * 12, log_hex[r], r == 0 ? COL_YELLOW : COL_WHITE, COL_SLATE);
        }
    } else {
        gfx_round_rect(10, 24, 220, 76, 6, COL_SLATE);
        gfx_text(18, 32, "CC1101 NOT FOUND (CS1=G1)", COL_ORANGE, COL_SLATE);
        gfx_text(18, 50, "315/433/868 MHz Weather & TPMS", COL_WHITE, COL_SLATE);
        gfx_text(18, 68, "[A] Re-probe  Hold[A] Demo UI", COL_YELLOW, COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Capture [B]Band Hold[A]Demo", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
