#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       present = 0, demo = 0;
static uint32_t  dist_mm = 0, dim_l = 0, dim_w = 0;
static int       step = 0; // 0=Live, 1=Captured L, 2=Captured W -> Area
static uint32_t  frame = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void probe(void) {
    uint8_t tx[2] = {0x01, 0x0F}, rx[1] = {0};
    present = (bus_i2c_xfer(0x29, tx, 2, rx, 1) && rx[0] == 0xEA) ||
              (bus_i2c_read(0x29, 0xC0, rx, 1) && rx[0] == 0xEE);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    demo = 0; dist_mm = 0; dim_l = 0; dim_w = 0; step = 0; frame = 0;
    probe();
    sys_log("tof_measure.wasm initialized (VL53L1X/L0X @0x29)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    frame++;
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) { if (!present) demo = !demo; }
    else if (inp & INPUT_KEY1_CLICK) {
        if (!present && !demo) probe();
        else {
            if (step == 0)      { dim_l = dist_mm; step = 1; audio_tone(1200, 35); }
            else if (step == 1) { dim_w = dist_mm; step = 2; audio_tone(1600, 55); }
            else                { dim_l = 0; dim_w = 0; step = 0; audio_tone(800, 30); }
        }
    }
    if (inp & INPUT_KEY2_CLICK) { dim_l = 0; dim_w = 0; step = 0; }

    if (present) {
        uint8_t d[2] = {0, 0};
        if (bus_i2c_read(0x29, 0x1E, d, 2)) {
            dist_mm = (uint32_t)((d[0] << 8) | d[1]);
        }
    } else if (demo) {
        dist_mm = 1240 + ((frame * 11) % 620);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, demo ? "LASER TAPE [DEMO]" : "TOF LASER MEASURE", demo ? COL_ORANGE : COL_CYAN, COL_SLATE);

    if (present || demo) {
        char ds[14];
        fmt_u32(ds, dist_mm / 10u);
        int l = 0; while (ds[l]) l++;
        ds[l++] = '.'; ds[l++] = (char)('0' + (dist_mm % 10u));
        ds[l++] = 'c'; ds[l++] = 'm'; ds[l] = 0;

        gfx_round_rect(12, 22, 216, 46, 7, COL_SLATE);
        gfx_text_scaled(28, 33, ds, COL_GREEN, COL_TRANSPARENT, 3);

        char a[34] = "L:--  W:--";
        if (step == 1) {
            a[0]='L'; a[1]=':'; fmt_u32(a + 2, dim_l / 10u);
            int k = 0; while (a[k]) k++;
            const char* m = "cm  [A]Capture W";
            for (int i = 0; m[i]; ++i) a[k++] = m[i]; a[k] = 0;
        } else if (step == 2) {
            uint32_t cm2 = (dim_l / 10u) * (dim_w / 10u);
            const char* p = "AREA: "; int k = 0;
            while (p[k]) { a[k] = p[k]; k++; }
            fmt_u32(a + k, cm2 / 10000u); while (a[k]) k++;
            a[k++] = '.';
            a[k++] = (char)('0' + ((cm2 / 1000u) % 10u));
            a[k++] = (char)('0' + ((cm2 / 100u) % 10u));
            a[k++] = ' '; a[k++] = 'm'; a[k++] = '2'; a[k] = 0;
        }
        gfx_round_rect(12, 74, 216, 26, 5, rgb565(20, 40, 62));
        gfx_text(20, 83, a, COL_YELLOW, rgb565(20, 40, 62));
    } else {
        gfx_round_rect(10, 24, 220, 76, 6, COL_SLATE);
        gfx_text(18, 32, "VL53L1X/L0X NOT FOUND @0x29", COL_ORANGE, COL_SLATE);
        gfx_text(18, 50, "Connect ToF Unit -> Grove G9/10", COL_WHITE, COL_SLATE);
        gfx_text(18, 68, "[A] Re-probe  Hold[A] Demo UI", COL_YELLOW, COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Cap L/W [B]Clear   Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
