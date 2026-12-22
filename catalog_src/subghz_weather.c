#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       present = 0, demo = 0;
static uint32_t  ver = 0;
static uint32_t  pkt_cnt = 0;
static char      last_hex[28] = "Waiting 433.92MHz OOK...";
static char      last_info[34] = "Weather / TPMS / Doorbell";

static void put_hex2(char* out, uint8_t v) {
    const char* H = "0123456789ABCDEF";
    out[0] = H[(v >> 4) & 0xF];
    out[1] = H[v & 0xF];
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    present = exp_cc1101_probe(&ver);
    demo = 0; pkt_cnt = 0;
    sys_log("subghz_weather.wasm initialized (433.92 MHz OOK Decoder)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) { if (!present) demo = !demo; }
    else if (inp & INPUT_KEY1_CLICK) {
        if (!present && !demo) {
            present = exp_cc1101_probe(&ver);
        } else if (present) {
            uint16_t us[128];
            int32_t n = exp_cc1101_capture(1, us, 128, 700); // Band 1 = 433.92 MHz
            if (n >= 16) {
                // Decode OOK pulse-width modulated bits (long pulse > 650us = 1, short = 0)
                uint8_t bytes[8] = {0,0,0,0,0,0,0,0};
                int nb = 0;
                for (int i = 0; i + 1 < n && nb < 64; i += 2) {
                    if (us[i] > 650) bytes[nb >> 3] |= (uint8_t)(1u << (7 - (nb & 7)));
                    nb++;
                }
                int k = 0;
                for (int i = 0; i < 6; ++i) {
                    put_hex2(last_hex + k, bytes[i]); k += 2; last_hex[k++] = ' ';
                }
                last_hex[k] = 0;
                pkt_cnt++;
                int32_t fd = vfs_open("sensors.txt", VFS_MODE_APPEND);
                if (fd >= 0) { vfs_write(fd, last_hex, (uint32_t)k); vfs_write(fd, "\n", 1); vfs_close(fd); }
                audio_tone(1480, 35);
            }
        } else if (demo) {
            const char* dh = "A4 2C 19 88 0F E1";
            int i = 0; while (dh[i]) { last_hex[i] = dh[i]; i++; } last_hex[i] = 0;
            const char* di = "Temp: 21.4C  RH: 52%  [DEMO]";
            i = 0; while (di[i]) { last_info[i] = di[i]; i++; } last_info[i] = 0;
            pkt_cnt++;
            audio_tone(1480, 35);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, demo ? "433 SENSOR [DEMO]" : "433MHz OOK DECODER", demo ? COL_ORANGE : COL_CYAN, COL_SLATE);

    if (present || demo) {
        gfx_round_rect(8, 22, 224, 52, 6, COL_SLATE);
        gfx_text(14, 28, "LAST DECODED OOK FRAME:", rgb565(150, 175, 200), COL_SLATE);
        gfx_text(14, 44, last_hex, COL_GREEN, COL_SLATE);
        gfx_text(14, 58, last_info, COL_YELLOW, COL_SLATE);
        gfx_text(10, 88, "Logs to /data/subghz_weather/", rgb565(150, 175, 200), COL_DARKBG);
    } else {
        gfx_round_rect(10, 24, 220, 76, 6, COL_SLATE);
        gfx_text(18, 32, "CC1101 NOT FOUND (CS1=G1)", COL_ORANGE, COL_SLATE);
        gfx_text(18, 50, "433.92MHz Weather/TPMS RX", COL_WHITE, COL_SLATE);
        gfx_text(18, 68, "[A] Re-probe  Hold[A] Demo UI", COL_YELLOW, COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Capture Hold[A]Demo Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
