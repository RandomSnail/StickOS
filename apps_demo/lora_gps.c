#include "stickos_v1.h"

static uint16_t* fb = 0;
static uint32_t  g_lora_mhz = 868;
static char      g_msg[38] = "GPS G43/G44 + LoRa CS1 Active";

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

static void fmt_coord(char* out, const char* lbl, float deg) {
    int p = 0;
    while (lbl[p]) { out[p] = lbl[p]; p++; }
    if (deg < 0.0f) { out[p++] = '-'; deg = -deg; }
    int32_t whole = (int32_t)deg;
    int32_t frac  = (int32_t)((deg - (float)whole) * 10000.0f);
    if (frac < 0) frac = -frac;
    char w[12]; fmt_int(w, whole);
    for (int i = 0; w[i]; ++i) out[p++] = w[i];
    out[p++] = '.';
    out[p++] = (char)('0' + ((frac / 1000) % 10));
    out[p++] = (char)('0' + ((frac / 100) % 10));
    out[p++] = (char)('0' + ((frac / 10) % 10));
    out[p++] = (char)('0' + (frac % 10));
    out[p] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    g_lora_mhz = 868;
    exp_lora_gps_start(9600, g_lora_mhz);
    sys_log("lora_gps.wasm started");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    float gf[4] = {0, 0, 0, 0};
    uint32_t gu = 0, lu = 0;
    char rx32[32];
    for (int i = 0; i < 32; ++i) rx32[i] = 0;
    exp_lora_gps_poll(gf, &gu, &lu, rx32);

    int gps_fix  = (gu & 2u) ? 1 : 0;
    uint32_t sats = (gu >> 8) & 0xFFu;
    uint32_t nmea = (gu >> 16) & 0xFFFFu;
    int lora_ok  = (lu & 1u) ? 1 : 0;
    uint32_t ltx = (lu >> 8) & 0xFFu;
    uint32_t lrx = (lu >> 16) & 0xFFu;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        g_lora_mhz = (g_lora_mhz == 868) ? 915 : 868;
        exp_lora_gps_stop();
        exp_lora_gps_start(9600, g_lora_mhz);
        set_msg(g_lora_mhz == 868 ? "LoRa Band -> 868 MHz EU" : "LoRa Band -> 915 MHz US");
    }

    if (inp & INPUT_KEY1_CLICK) {
        int sent = lora_ok ? exp_lora_send("StickS3 Beacon") : 0;
        if (gps_fix) {
            int32_t fd = vfs_open("track.csv", VFS_MODE_APPEND);
            if (fd >= 0) {
                char l1[24], l2[24];
                fmt_coord(l1, "", gf[0]);
                fmt_coord(l2, ",", gf[1]);
                uint32_t n1 = 0, n2 = 0;
                while (l1[n1]) n1++; while (l2[n2]) n2++;
                vfs_write(fd, l1, n1);
                vfs_write(fd, l2, n2);
                vfs_write(fd, "\n", 1);
                vfs_close(fd);
            }
            set_msg(sent ? "LoRa TX + GPS Saved!" : "GPS Waypoint Saved!");
        } else {
            set_msg(sent ? "LoRa Beacon Sent!" : "No SX1262 / No GPS Fix");
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "LORA + GPS TRACKER", COL_CYAN, COL_SLATE);
    gfx_text(176, 4, g_lora_mhz == 868 ? "868MHz" : "915MHz", COL_YELLOW, COL_SLATE);

    // GPS Card
    gfx_rect(6, 20, 228, 46, COL_SLATE);
    char gh[36] = "GPS G43/G44: ";
    const char* gst = gps_fix ? "FIX OK " : "SEARCH ";
    int k = 13;
    for (int i = 0; gst[i]; ++i) gh[k++] = gst[i];
    gh[k++] = 'S'; gh[k++] = ':';
    char ns[8]; fmt_int(ns, (int32_t)sats);
    for (int i = 0; ns[i]; ++i) gh[k++] = ns[i];
    gh[k++] = ' '; gh[k++] = 'N'; gh[k++] = ':';
    char nn[10]; fmt_int(nn, (int32_t)nmea);
    for (int i = 0; nn[i] && k < 35; ++i) gh[k++] = nn[i];
    gh[k] = 0;
    gfx_text(10, 24, gh, gps_fix ? COL_GREEN : COL_ORANGE, COL_SLATE);

    char lat_s[24], lon_s[24];
    fmt_coord(lat_s, "LAT:", gf[0]);
    fmt_coord(lon_s, "LON:", gf[1]);
    gfx_text(10, 38, lat_s, COL_WHITE, COL_SLATE);
    gfx_text(124, 38, lon_s, COL_WHITE, COL_SLATE);

    char spd[34] = "ALT:";
    char na[8], nv[8];
    fmt_int(na, (int32_t)gf[2]);
    fmt_int(nv, (int32_t)gf[3]);
    k = 4;
    for (int i = 0; na[i]; ++i) spd[k++] = na[i];
    const char* m1 = "m  SPD:";
    for (int i = 0; m1[i]; ++i) spd[k++] = m1[i];
    for (int i = 0; nv[i]; ++i) spd[k++] = nv[i];
    const char* m2 = "km/h";
    for (int i = 0; m2[i] && k < 33; ++i) spd[k++] = m2[i];
    spd[k] = 0;
    gfx_text(10, 52, spd, rgb565(170, 200, 220), COL_SLATE);

    // LoRa Card
    gfx_rect(6, 70, 228, 34, COL_SLATE);
    char lh[36] = "SX1262 CS1: ";
    const char* lst = lora_ok ? "READY " : "ABSENT";
    k = 12;
    for (int i = 0; lst[i]; ++i) lh[k++] = lst[i];
    if (lora_ok) {
        lh[k++] = 'T'; lh[k++] = ':';
        char nt[6]; fmt_int(nt, (int32_t)ltx);
        for (int i = 0; nt[i]; ++i) lh[k++] = nt[i];
        lh[k++] = ' '; lh[k++] = 'R'; lh[k++] = ':';
        char nr[6]; fmt_int(nr, (int32_t)lrx);
        for (int i = 0; nr[i] && k < 35; ++i) lh[k++] = nr[i];
    }
    lh[k] = 0;
    gfx_text(10, 74, lh, lora_ok ? COL_GREEN : COL_ORANGE, COL_SLATE);
    gfx_text(10, 89, lora_ok ? rx32 : "Pinout: CS1=G1 DIO1=G3 BUSY=G8", COL_WHITE, COL_SLATE);

    gfx_text(6, 109, g_msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 123, STICKOS_FB_W, 12, COL_SLATE);
    gfx_text(4, 125, "[A]TX/Save [B]868/915 Hold[B]Exit", rgb565(190, 210, 225), COL_SLATE);
    gfx_present();
    sys_yield();
}
