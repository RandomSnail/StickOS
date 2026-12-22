#include "../apps_demo/include/stickos_v1.h"

#define HIST 52

static uint16_t* fb = 0;
static int       present = 0, demo = 0;
static uint32_t  mv = 0, ma = 0, mw = 0, mah_x10 = 0;
static uint16_t  hist[HIST];
static int       hi = 0;
static uint32_t  last_ms = 0, frame = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void fmt_v(char* out, uint32_t m) {
    int p = 0;
    uint32_t w = m / 1000u, f = (m % 1000u) / 10u;
    if (w >= 10) out[p++] = (char)('0' + (w / 10) % 10);
    out[p++] = (char)('0' + (w % 10));
    out[p++] = '.';
    out[p++] = (char)('0' + (f / 10) % 10);
    out[p++] = (char)('0' + (f % 10));
    out[p++] = 'V';
    out[p] = 0;
}

static void probe(void) {
    uint8_t id[2] = {0, 0};
    present = (bus_i2c_read(0x40, 0xFE, id, 2) && id[0] == 0x54 && id[1] == 0x49);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    demo = 0; mah_x10 = 0; hi = 0; frame = 0;
    for (int i = 0; i < HIST; ++i) hist[i] = 0;
    last_ms = sys_millis();
    probe();
    sys_log("ina226_power.wasm initialized (Grove I2C 0x40)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t dt = now - last_ms;
    last_ms = now;
    frame++;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_LONG)  { if (!present) demo = !demo; }
    else if (inp & INPUT_KEY1_CLICK) {
        if (!present && !demo) probe();
        else {
            int32_t fd = vfs_open("power.csv", VFS_MODE_APPEND);
            if (fd >= 0) {
                char l[32]; fmt_u32(l, mv);
                int p = 0; while (l[p]) p++; l[p++] = ',';
                fmt_u32(l + p, ma); while (l[p]) p++; l[p++] = '\n';
                vfs_write(fd, l, (uint32_t)p); vfs_close(fd);
                audio_tone(1400, 30);
            }
        }
    }
    if (inp & INPUT_KEY2_CLICK) mah_x10 = 0;

    if (present) {
        uint8_t vb[2] = {0, 0}, sb[2] = {0, 0};
        if (bus_i2c_read(0x40, 0x02, vb, 2) && bus_i2c_read(0x40, 0x01, sb, 2)) {
            uint16_t vraw = (uint16_t)((vb[0] << 8) | vb[1]);
            int16_t  sraw = (int16_t)((sb[0] << 8) | sb[1]);
            if (sraw < 0) sraw = (int16_t)-sraw;
            mv = ((uint32_t)vraw * 125u) / 100u;     // 1.25 mV/LSB
            ma = ((uint32_t)sraw * 25u) / 100u;      // 2.5uV/LSB across 0.01 Ohm shunt -> 0.25mA/LSB
            mw = (mv * ma) / 1000u;
        }
    } else if (demo) {
        mv = 5080 + ((frame * 7) % 40);
        ma = 380 + ((frame * 13) % 140);
        mw = (mv * ma) / 1000u;
    }

    if (present || demo) {
        if (dt < 500) mah_x10 += (ma * dt) / 360000u;
        hist[hi] = (uint16_t)(mw > 5000 ? 5000 : mw);
        hi = (hi + 1) % HIST;
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, demo ? "INA226 POWER [DEMO]" : "INA226 POWER METER", demo ? COL_ORANGE : COL_CYAN, COL_SLATE);

    if (present || demo) {
        char vs[10], as[12], ws[12];
        fmt_v(vs, mv);
        fmt_u32(as, ma); int al = 0; while (as[al]) al++; as[al++]='m'; as[al++]='A'; as[al]=0;
        fmt_u32(ws, mw); int wl = 0; while (ws[wl]) wl++; ws[wl++]='m'; ws[wl++]='W'; ws[wl]=0;

        gfx_round_rect(6, 20, 112, 34, 5, COL_SLATE);
        gfx_text_scaled(12, 28, vs, COL_YELLOW, COL_TRANSPARENT, 2);
        gfx_round_rect(122, 20, 112, 34, 5, COL_SLATE);
        gfx_text_scaled(128, 28, as, COL_CYAN, COL_TRANSPARENT, 2);

        gfx_text(8, 59, ws, COL_GREEN, COL_DARKBG);
        char mh[18] = "mAh: "; fmt_u32(mh + 5, mah_x10 / 10u);
        gfx_text(130, 59, mh, COL_ORANGE, COL_DARKBG);

        gfx_round_rect(6, 72, 228, 42, 4, COL_BLACK);
        for (int i = 0; i < HIST; ++i) {
            int idx = (hi + i) % HIST;
            int h = (hist[idx] * 38) / 3500;
            if (h > 38) h = 38; if (h < 1) h = 1;
            gfx_rect(12 + i * 4, 112 - h, 3, h, COL_GREEN);
        }
    } else {
        gfx_round_rect(10, 24, 220, 76, 6, COL_SLATE);
        gfx_text(18, 32, "INA226 NOT FOUND @0x40", COL_ORANGE, COL_SLATE);
        gfx_text(18, 50, "Connect Grove Port.A (G9/G10)", COL_WHITE, COL_SLATE);
        gfx_text(18, 68, "[A] Re-probe  Hold[A] Demo UI", COL_YELLOW, COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Log/Retry [B]Rst mAh Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
