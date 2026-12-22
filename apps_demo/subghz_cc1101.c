#include "stickos_v1.h"

#define WF_ROWS 16

static uint16_t* fb = 0;
static int       g_present = 0;
static int       g_demo = 0;
static uint32_t  g_ver = 0;
static uint32_t  g_band = 1; // 0=315, 1=433.92, 2=868.35, 3=915 MHz
static int8_t    g_bins[32];
static uint8_t   g_wf[WF_ROWS][32];
static int       g_wf_head = 0;
static uint32_t  g_peak_khz = 433920;
static int32_t   g_peak_dbm = -110;
static uint32_t  g_frame = 0;
static char      g_msg[38] = "Probing CC1101 on Hat2 CS1...";

static const char*    BAND_NAMES[4] = {"315.0MHz", "433.9MHz", "868.3MHz", "915.0MHz"};
static const uint32_t BAND_KHZ[4]   = {315000, 433920, 868350, 915000};

static void set_msg(const char* s) {
    int i = 0;
    while (s[i] && i < 37) { g_msg[i] = s[i]; i++; }
    g_msg[i] = 0;
}

static void fmt_int(char* out, int32_t v) {
    int p = 0;
    if (v < 0) { out[p++] = '-'; v = -v; }
    char tmp[12]; int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 10) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[p++] = tmp[n - 1 - i];
    out[p] = 0;
}

static uint16_t wf_color(uint8_t v) {
    if (v > 75) return COL_RED;
    if (v > 55) return COL_ORANGE;
    if (v > 38) return COL_YELLOW;
    if (v > 22) return COL_GREEN;
    return rgb565(12, 28, (uint8_t)(48 + v * 4));
}

static void probe_hw(void) {
    g_present = exp_cc1101_probe(&g_ver);
    if (g_present) {
        g_demo = 0;
        set_msg("CC1101 Ready! [A]Cap [B]Band");
    } else {
        set_msg("No CC1101. [A]Retry Hold[A]Demo");
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    g_band = 1; g_demo = 0; g_frame = 0; g_wf_head = 0;
    for (int i = 0; i < 32; ++i) g_bins[i] = -115;
    for (int r = 0; r < WF_ROWS; ++r)
        for (int c = 0; c < 32; ++c) g_wf[r][c] = 5;
    probe_hw();
    sys_log("subghz_cc1101.wasm v2 started (Spectrum + Waterfall)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    g_frame++;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        g_band = (g_band + 1u) & 3u;
        set_msg(BAND_NAMES[g_band]);
    }
    if (inp & INPUT_KEY1_CLICK) {
        if (!g_present) {
            probe_hw();
        } else {
            uint16_t edges[128];
            set_msg("Listening OOK on G3...");
            int32_t n = exp_cc1101_capture(g_band, edges, 128, 900);
            if (n > 4) {
                int32_t fd = vfs_open("ook_last.txt", VFS_MODE_WRITE);
                if (fd >= 0) {
                    char line[24];
                    for (int i = 0; i < n; ++i) {
                        fmt_int(line, (int32_t)edges[i]);
                        int l = 0; while (line[l]) l++;
                        line[l++] = ',';
                        vfs_write(fd, line, (uint32_t)l);
                    }
                    vfs_close(fd);
                }
                set_msg("Saved OOK capture to VFS!");
            } else {
                set_msg("No OOK burst detected");
            }
        }
    }
    if (inp & INPUT_KEY1_LONG) {
        if (!g_present) {
            g_demo = !g_demo;
            set_msg(g_demo ? "DEMO Waterfall (No HW)" : "Hardware Probe Mode");
        }
    }

    if (g_present) {
        exp_cc1101_sweep(g_band, g_bins, &g_peak_khz, &g_peak_dbm);
    } else if (g_demo) {
        int peak_i = (int)((g_frame / 2) % 24) + 4;
        g_peak_dbm = -115;
        for (int i = 0; i < 32; ++i) {
            int d = i - peak_i;
            if (d < 0) d = -d;
            int noise = (int)(((g_frame * 17 + (uint32_t)i * 31) & 7u)) - 108;
            int sig = (d == 0) ? -40 : (d == 1 ? -62 : (d == 2 ? -84 : noise));
            g_bins[i] = (int8_t)sig;
            if (sig > g_peak_dbm) {
                g_peak_dbm = sig;
                g_peak_khz = BAND_KHZ[g_band] - 1600 + (uint32_t)i * 100;
            }
        }
    }

    if (g_present || g_demo) {
        g_wf_head = (g_wf_head + WF_ROWS - 1) % WF_ROWS;
        for (int i = 0; i < 32; ++i) {
            int v = (int)g_bins[i] + 120;
            if (v < 0) v = 0; if (v > 100) v = 100;
            g_wf[g_wf_head][i] = (uint8_t)v;
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, g_demo ? "SUB-GHZ [DEMO]" : "SUB-GHZ CC1101",
             g_demo ? COL_ORANGE : COL_CYAN, COL_SLATE);
    gfx_text(174, 4, BAND_NAMES[g_band], COL_YELLOW, COL_SLATE);

    if (g_present || g_demo) {
        // Upper live bar spectrum (y = 20..58)
        gfx_rect(8, 20, 224, 38, rgb565(10, 18, 28));
        for (int i = 0; i < 32; ++i) {
            int v = g_wf[g_wf_head][i];
            int h = (v * 35) / 100;
            if (h < 1) h = 1;
            gfx_rect(10 + i * 7, 57 - h, 5, h, wf_color((uint8_t)v));
        }

        // Rolling 16-row RF Waterfall below (y = 61..93, 2px per row)
        for (int r = 0; r < WF_ROWS; ++r) {
            int idx = (g_wf_head + r) % WF_ROWS;
            int y = 61 + r * 2;
            for (int c = 0; c < 32; ++c) {
                uint16_t col = wf_color(g_wf[idx][c]);
                gfx_rect(8 + c * 7, y, 7, 2, col);
            }
        }

        char pk[36] = "Peak: ";
        char n1[12], n2[12];
        fmt_int(n1, (int32_t)(g_peak_khz / 1000));
        fmt_int(n2, g_peak_dbm);
        int k = 6;
        for (int i = 0; n1[i]; ++i) pk[k++] = n1[i];
        pk[k++] = '.';
        pk[k++] = (char)('0' + ((g_peak_khz / 100) % 10));
        const char* u1 = "MHz ";
        for (int i = 0; u1[i]; ++i) pk[k++] = u1[i];
        for (int i = 0; n2[i]; ++i) pk[k++] = n2[i];
        const char* u2 = "dBm";
        for (int i = 0; u2[i] && k < 35; ++i) pk[k++] = u2[i];
        pk[k] = 0;
        gfx_text(8, 96, pk, COL_WHITE, COL_DARKBG);
    } else {
        gfx_round_rect(8, 22, 224, 74, 5, COL_SLATE);
        gfx_text(14, 28, "CC1101 NOT DETECTED ON HAT2", COL_ORANGE, COL_SLATE);
        gfx_text(14, 44, "MOSI=G4  SCK=G5  MISO=G6", COL_WHITE, COL_SLATE);
        gfx_text(14, 58, "CS1=G1   GDO0=G3 3V3_L2+GND", COL_CYAN, COL_SLATE);
        gfx_text(14, 76, "Hold [A] for Waterfall Demo", COL_YELLOW, COL_SLATE);
    }

    gfx_text(6, 108, g_msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 124, "[A]Cap/Retry [B]Band Hold[B]Exit", rgb565(190, 210, 225), COL_SLATE);
    gfx_present();
    sys_yield();
}
