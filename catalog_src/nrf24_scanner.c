#include "../apps_demo/include/stickos_v1.h"

#define CHANS 112

static uint16_t* fb = 0;
static int       present = 0, demo = 0;
static uint8_t   levels[CHANS];
static uint32_t  frame = 0;

static void probe_nrf(void) {
    // Write RF_CH=0x2A (reg 0x05 | 0x20), read back (0x05)
    uint8_t wr[2] = {0x25, 0x2A}, rx1[2] = {0, 0};
    uint8_t rd[2] = {0x05, 0x00}, rx2[2] = {0, 0};
    bus_spi_xfer(2, 2000000, wr, rx1, 2);
    present = (bus_spi_xfer(2, 2000000, rd, rx2, 2) && rx2[1] == 0x2A);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    demo = 0; frame = 0;
    for (int i = 0; i < CHANS; ++i) levels[i] = 0;
    probe_nrf();
    sys_log("nrf24_scanner.wasm initialized (Hat2 CS2=G2)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    frame++;
    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_LONG) { if (!present) demo = !demo; }
    else if (inp & INPUT_KEY1_CLICK) {
        if (!present && !demo) probe_nrf();
        else for (int i = 0; i < CHANS; ++i) levels[i] = 0;
    }

    if (present) {
        for (int ch = 0; ch < CHANS; ++ch) {
            uint8_t setc[2] = {0x25, (uint8_t)ch}, rx[2];
            bus_spi_xfer(2, 4000000, setc, rx, 2);
            uint8_t rpd[2] = {0x09, 0x00}, rrx[2] = {0, 0};
            bus_spi_xfer(2, 4000000, rpd, rrx, 2);
            if (rrx[1] & 1) {
                if (levels[ch] < 60) levels[ch] += 8;
            } else if (levels[ch] > 0) {
                levels[ch]--;
            }
        }
    } else if (demo) {
        for (int ch = 0; ch < CHANS; ++ch) {
            // Simulate Wi-Fi Ch1 (~12), Ch6 (~37), Ch11 (~62) + BLE hops
            int v = 4;
            int d1 = ch - 12; if (d1 < 0) d1 = -d1;
            int d6 = ch - 37; if (d6 < 0) d6 = -d6;
            int d11 = ch - 62; if (d11 < 0) d11 = -d11;
            if (d1 < 9)  v += (9 - d1) * 5;
            if (d6 < 9)  v += (9 - d6) * 4;
            if (d11 < 9) v += (9 - d11) * 6;
            if (((ch + (int)frame * 3) % 37) == 0) v += 24;
            levels[ch] = (uint8_t)(v > 64 ? 64 : v);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, demo ? "nRF24 2.4G [DEMO]" : "nRF24 2.4G SCANNER", demo ? COL_ORANGE : COL_CYAN, COL_SLATE);
    gfx_text(178, 4, "CS2=G2", COL_YELLOW, COL_SLATE);

    if (present || demo) {
        gfx_round_rect(6, 20, 228, 78, 4, COL_BLACK);
        for (int ch = 0; ch < CHANS; ++ch) {
            int h = levels[ch];
            if (h > 68) h = 68;
            uint16_t c = h > 44 ? COL_RED : (h > 24 ? COL_YELLOW : COL_GREEN);
            gfx_rect(8 + ch * 2, 92 - h, 2, h > 0 ? h : 1, c);
        }
        gfx_text(8,   102, "2.40G", COL_CYAN, COL_DARKBG);
        gfx_text(96,  102, "Ch6",   COL_YELLOW, COL_DARKBG);
        gfx_text(196, 102, "2.51G", COL_CYAN, COL_DARKBG);
    } else {
        gfx_round_rect(10, 24, 220, 76, 6, COL_SLATE);
        gfx_text(18, 32, "nRF24L01+ NOT FOUND (CS2=G2)", COL_ORANGE, COL_SLATE);
        gfx_text(18, 50, "MOSI=G4 SCK=G5 MISO=G6 CS2=G2", COL_WHITE, COL_SLATE);
        gfx_text(18, 68, "[A] Re-probe  Hold[A] Demo UI", COL_YELLOW, COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Clear/Retry Hold[A]Demo Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
