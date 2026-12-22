#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       has_scd = 0, has_bme = 0, demo = 0;
static uint32_t  co2_ppm = 420;
static int32_t   temp_c10 = 235, hum_pct = 48;
static uint16_t  hist[48];
static int       hi = 0;
static uint32_t  frame = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void probe(void) {
    uint8_t b = 0;
    has_bme = (bus_i2c_read(0x76, 0xD0, &b, 1) && (b == 0x58 || b == 0x60 || b == 0x61));
    uint8_t tx[2] = {0x21, 0xB1}; // SCD41 Start Periodic Measurement
    has_scd = bus_i2c_xfer(0x62, tx, 2, 0, 0);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    demo = 0; hi = 0; frame = 0;
    for (int i = 0; i < 48; ++i) hist[i] = 450;
    probe();
    sys_log("air_quality.wasm initialized (SCD41 @0x62 / BME @0x76)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    frame++;
    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_LONG) { if (!has_scd && !has_bme) demo = !demo; }
    else if (inp & INPUT_KEY1_CLICK) { if (!has_scd && !has_bme && !demo) probe(); }

    if (has_scd && (frame % 30) == 0) {
        uint8_t tx[2] = {0xEC, 0x05}, rx[9];
        if (bus_i2c_xfer(0x62, tx, 2, rx, 9)) {
            co2_ppm  = (uint32_t)((rx[0] << 8) | rx[1]);
            uint16_t tr = (uint16_t)((rx[3] << 8) | rx[4]);
            uint16_t hr = (uint16_t)((rx[6] << 8) | rx[7]);
            temp_c10 = -450 + (int32_t)(((uint32_t)tr * 1750u) / 65535u);
            hum_pct  = (int32_t)(((uint32_t)hr * 100u) / 65535u);
        }
    } else if (demo) {
        co2_ppm  = 640 + ((frame * 9) % 480);
        temp_c10 = 238;
        hum_pct  = 46;
    }

    if (has_scd || has_bme || demo) {
        hist[hi] = (uint16_t)(co2_ppm > 2000 ? 2000 : co2_ppm);
        hi = (hi + 1) % 48;
    }

    uint16_t qcol = co2_ppm < 800 ? COL_GREEN : (co2_ppm < 1200 ? COL_YELLOW : COL_RED);
    const char* qlbl = co2_ppm < 800 ? "GOOD " : (co2_ppm < 1200 ? "FAIR " : "VENT!");

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, demo ? "AIR QUALITY [DEMO]" : "AIR QUALITY & CO2", demo ? COL_ORANGE : COL_CYAN, COL_SLATE);

    if (has_scd || has_bme || demo) {
        gfx_round_rect(182, 2, 54, 12, 3, qcol);
        gfx_text(190, 4, qlbl, COL_BLACK, qcol);

        char cs[16]; fmt_u32(cs, co2_ppm);
        int l = 0; while (cs[l]) l++;
        cs[l++]='p'; cs[l++]='p'; cs[l++]='m'; cs[l]=0;
        gfx_round_rect(8, 22, 140, 40, 6, COL_SLATE);
        gfx_text_scaled(16, 32, cs, qcol, COL_TRANSPARENT, 2);

        char ts[14] = "T:23.8C";
        ts[2] = (char)('0' + (temp_c10 / 100) % 10);
        ts[3] = (char)('0' + (temp_c10 / 10) % 10);
        ts[5] = (char)('0' + (temp_c10 % 10));
        char hs[12] = "RH:46%";
        hs[3] = (char)('0' + (hum_pct / 10) % 10);
        hs[4] = (char)('0' + (hum_pct % 10));
        gfx_round_rect(154, 22, 80, 40, 6, COL_SLATE);
        gfx_text(162, 28, ts, COL_WHITE, COL_SLATE);
        gfx_text(162, 44, hs, COL_CYAN, COL_SLATE);

        gfx_round_rect(8, 68, 224, 44, 4, COL_BLACK);
        for (int i = 0; i < 48; ++i) {
            int idx = (hi + i) % 48;
            int h = (hist[idx] * 38) / 2000;
            if (h < 2) h = 2;
            uint16_t c = hist[idx] < 800 ? COL_GREEN : (hist[idx] < 1200 ? COL_YELLOW : COL_RED);
            gfx_rect(16 + i * 4, 108 - h, 3, h, c);
        }
    } else {
        gfx_round_rect(10, 24, 220, 76, 6, COL_SLATE);
        gfx_text(18, 32, "NO SCD41/BME688 ON GROVE", COL_ORANGE, COL_SLATE);
        gfx_text(18, 50, "Connect @0x62 or @0x76 (G9/10)", COL_WHITE, COL_SLATE);
        gfx_text(18, 68, "[A] Re-probe  Hold[A] Demo UI", COL_YELLOW, COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Retry Hold[A]Demo  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
