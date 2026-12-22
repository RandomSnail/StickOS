#include "stickos_v1.h"

static uint16_t* fb = 0;
static uint32_t  g_flags = 0, g_bat_pct = 0, g_bat_mv = 0;
static int32_t   g_i2c_cnt = 0;
static char      g_hat_str[24] = "None";
static char      g_status[38] = "[A]Rescan [B]EXT_5V";
static uint8_t   g_peek_buf[8];
static int       g_peek_ok = 0;
static uint8_t   g_peek_addr = 0;

static void set_msg(const char* s) {
    int i = 0;
    while (s[i] && i < 37) { g_status[i] = s[i]; i++; }
    g_status[i] = 0;
}

static void fmt_hex2(char* out, uint8_t v) {
    const char* H = "0123456789ABCDEF";
    out[0] = H[(v >> 4) & 0xF];
    out[1] = H[v & 0xF];
}

static void fmt_u32(char* out, uint32_t v) {
    char tmp[12]; int n = 0;
    if (v == 0) { out[0] = '0'; out[1] = 0; return; }
    while (v > 0 && n < 10) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = tmp[n - 1 - i];
    out[n] = 0;
}

static void do_scan(void) {
    g_i2c_cnt = bus_scan_all(&g_flags, &g_bat_pct, &g_bat_mv, g_hat_str);
    g_peek_ok = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    do_scan();
    set_msg("[A]Rescan [B]EXT_5V Hold[A]Peek");
    sys_log("bus_explorer.wasm started");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) {
        do_scan();
        set_msg("Bus scan complete!");
    }

    if (inp & INPUT_KEY2_CLICK) {
        int want = (g_flags & BUS_FLAG_EXT5V_ON) ? 0 : 1;
        int rc = bus_rail_ext5v((uint32_t)want);
        if (rc == 1) {
            g_flags |= BUS_FLAG_EXT5V_ON;
            set_msg("EXT_5V -> ON (Guarded OK)");
        } else if (rc == 0) {
            g_flags &= ~BUS_FLAG_EXT5V_ON;
            set_msg("EXT_5V -> OFF");
        } else {
            g_flags &= ~BUS_FLAG_EXT5V_ON;
            set_msg("BLOCKED: Battery < 15% Guard!");
        }
    }

    if (inp & INPUT_KEY1_LONG) {
        if (g_i2c_cnt > 0) {
            uint32_t addr = 0, who = 0;
            char nm[28];
            if (bus_i2c_get(0, &addr, &who, nm)) {
                g_peek_addr = (uint8_t)addr;
                g_peek_ok = bus_i2c_read(addr, 0x00, g_peek_buf, 8);
                set_msg(g_peek_ok ? "Peeked Reg 0x00..0x07" : "I2C Reg Read Failed");
            }
        } else {
            set_msg("No I2C device to peek");
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "BUS & HAT2 EXPLORER", COL_CYAN, COL_SLATE);

    // EXT_5V pill
    int ext_on = (g_flags & BUS_FLAG_EXT5V_ON) ? 1 : 0;
    int guarded = (g_flags & BUS_FLAG_EXT5V_GUARD) ? 1 : 0;
    uint16_t pill_col = ext_on ? COL_ORANGE : (guarded ? COL_RED : rgb565(35, 55, 70));
    gfx_rect(164, 2, 72, 12, pill_col);
    gfx_text(168, 4, ext_on ? "5V: ON" : (guarded ? "5V:LOCK" : "5V: OFF"), COL_WHITE, pill_col);

    // Hat2 SPI status strip
    gfx_text(6, 20, "HAT2 SPI3:", COL_YELLOW, COL_DARKBG);
    gfx_text(70, 20, (g_flags & BUS_FLAG_SD_MOUNTED) ? "SD:OK" : "SD:--",
             (g_flags & BUS_FLAG_SD_MOUNTED) ? COL_GREEN : rgb565(130, 140, 150), COL_DARKBG);
    gfx_text(114, 20, "HAT:", COL_YELLOW, COL_DARKBG);
    gfx_text(140, 20, g_hat_str, COL_WHITE, COL_DARKBG);

    // Grove I2C devices list
    char hdr[32] = "GROVE I2C (G9/G10): ";
    char num[8]; fmt_u32(num, (uint32_t)g_i2c_cnt);
    int p = 20;
    for (int i = 0; num[i] && p < 30; ++i) hdr[p++] = num[i];
    hdr[p] = 0;
    gfx_text(6, 34, hdr, COL_CYAN, COL_DARKBG);

    if (g_i2c_cnt == 0) {
        gfx_rect(6, 48, 228, 34, COL_SLATE);
        gfx_text(12, 54, "No Grove I2C units detected.", COL_WHITE, COL_SLATE);
        gfx_text(12, 68, "Supports PN532/MLX90640/ToF/Env", rgb565(160, 180, 200), COL_SLATE);
    } else {
        int show = g_i2c_cnt > 4 ? 4 : g_i2c_cnt;
        for (int i = 0; i < show; ++i) {
            uint32_t addr = 0, who = 0;
            char nm[28];
            bus_i2c_get((uint32_t)i, &addr, &who, nm);
            char row[36];
            row[0] = '0'; row[1] = 'x';
            fmt_hex2(row + 2, (uint8_t)addr);
            row[4] = ' ';
            int k = 5;
            for (int j = 0; nm[j] && k < 35; ++j) row[k++] = nm[j];
            row[k] = 0;
            int y = 47 + i * 12;
            gfx_text(8, y, row, COL_GREEN, COL_DARKBG);
        }
    }

    if (g_peek_ok) {
        char hx[36] = "0x";
        fmt_hex2(hx + 2, g_peek_addr);
        hx[4] = ':'; hx[5] = ' ';
        int k = 6;
        for (int i = 0; i < 8 && k < 33; ++i) {
            fmt_hex2(hx + k, g_peek_buf[i]);
            k += 2;
            hx[k++] = ' ';
        }
        hx[k] = 0;
        gfx_rect(6, 95, 228, 12, rgb565(20, 40, 60));
        gfx_text(8, 97, hx, COL_YELLOW, rgb565(20, 40, 60));
    } else {
        // Show Battery Guard threshold info
        char bt[38] = "BAT: ";
        char n1[8]; fmt_u32(n1, g_bat_pct);
        int k = 5;
        for (int i = 0; n1[i]; ++i) bt[k++] = n1[i];
        bt[k++] = '%'; bt[k++] = ' ';
        char n2[8]; fmt_u32(n2, g_bat_mv);
        for (int i = 0; n2[i]; ++i) bt[k++] = n2[i];
        const char* tail = "mV (Guard>=15%)";
        for (int i = 0; tail[i] && k < 37; ++i) bt[k++] = tail[i];
        bt[k] = 0;
        gfx_text(6, 97, bt, rgb565(170, 200, 220), COL_DARKBG);
    }

    gfx_text(6, 111, g_status, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 123, STICKOS_FB_W, 12, COL_SLATE);
    gfx_text(4, 125, "[A]Scan [B]5V Hold[A]Peek Hold[B]Exit", rgb565(190, 210, 225), COL_SLATE);
    gfx_present();
    sys_yield();
}
