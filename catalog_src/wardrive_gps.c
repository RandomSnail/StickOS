#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int gps_started = 0, logging = 1;
static uint32_t logged_aps = 0, last_scan_ms = 0;
static int last_ap_cnt = 0;
static float g_lat = 0.0f, g_lon = 0.0f;
static uint32_t g_sats = 0;
static int g_fix = 0;

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0]='0'; o[1]=0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

static void fmt_coord(char* o, float v) {
    int p = 0;
    if (v < 0) { o[p++] = '-'; v = -v; }
    int wh = (int)v;
    int fr = (int)((v - (float)wh) * 10000.0f);
    if (fr < 0) fr = -fr;
    char w[8]; fmt_u(w, (uint32_t)wh);
    for (int i = 0; w[i]; ++i) o[p++] = w[i];
    o[p++] = '.';
    o[p++] = (char)('0' + (fr / 1000) % 10);
    o[p++] = (char)('0' + (fr / 100) % 10);
    o[p++] = (char)('0' + (fr / 10) % 10);
    o[p++] = (char)('0' + (fr % 10));
    o[p] = 0;
}

static void run_scan_and_log(void) {
    int n = net_wifi_scan(12);
    last_ap_cnt = n > 0 ? n : 0;
    if (logging && last_ap_cnt > 0) {
        int fd = vfs_open("wigle.csv", 1);
        if (fd >= 0) {
            const char* hdr = "WigleWifi-1.4,StickOS\nSSID,CH,RSSI,Lat,Lon\n";
            vfs_write(fd, hdr, 42);
            for (int i = 0; i < last_ap_cnt; ++i) {
                char ssid[24]; uint32_t meta = 0;
                if (net_wifi_get_ap((uint32_t)i, ssid, &meta)) {
                    char line[80], la[16], lo[16];
                    fmt_coord(la, g_lat); fmt_coord(lo, g_lon);
                    int p = 0;
                    for (int k = 0; ssid[k] && k < 20; ++k) line[p++] = ssid[k];
                    line[p++] = ',';
                    uint32_t ch = (meta >> 16) & 0xFF;
                    line[p++] = (char)('0' + (ch / 10) % 10);
                    line[p++] = (char)('0' + (ch % 10));
                    line[p++] = ',';
                    for (int k = 0; la[k]; ++k) line[p++] = la[k];
                    line[p++] = ',';
                    for (int k = 0; lo[k]; ++k) line[p++] = lo[k];
                    line[p++] = '\n';
                    vfs_write(fd, line, (uint32_t)p);
                    logged_aps++;
                }
            }
            vfs_close(fd);
        }
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    gps_started = exp_lora_gps_start(9600, 868);
    logging = 1; logged_aps = 0; last_ap_cnt = 0;
    last_scan_ms = 0;
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    float gf4[4] = {0,0,0,0}; uint32_t gu = 0, lu = 0; char lrx[32];
    exp_lora_gps_poll(gf4, &gu, &lu, lrx);
    g_fix  = (gu & 2u) ? 1 : 0;
    g_sats = (gu >> 8) & 0xFFu;
    if (g_fix) { g_lat = gf4[0]; g_lon = gf4[1]; }

    if (inp & INPUT_KEY1_CLICK) {
        run_scan_and_log();
        last_scan_ms = now;
        audio_tone(1250, 35);
    }
    if (inp & INPUT_KEY2_CLICK) {
        logging = !logging;
        audio_tone(logging ? 1100 : 650, 35);
    }
    if (now - last_scan_ms >= 5000) {
        last_scan_ms = now;
        run_scan_and_log();
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "WARDRIVE GEO-MAP", COL_CYAN, COL_SLATE);
    gfx_text(154, 4, logging ? "CSV:ON" : "CSV:OFF", logging ? COL_GREEN : COL_YELLOW, COL_SLATE);

    gfx_round_rect(6, 20, 228, 42, 4, COL_SLATE);
    char la[16], lo[16], sa[8];
    fmt_coord(la, g_lat); fmt_coord(lo, g_lon); fmt_u(sa, g_sats);
    gfx_text(12, 24, g_fix ? "GPS FIX LOCKED" : "GPS NO FIX (Hat2 UART)",
             g_fix ? COL_GREEN : COL_YELLOW, COL_SLATE);
    gfx_text(178, 24, "SAT:", COL_CYAN, COL_SLATE);
    gfx_text(206, 24, sa, COL_WHITE, COL_SLATE);
    gfx_text(12, 38, "Lat:", COL_CYAN, COL_SLATE); gfx_text(42, 38, la, COL_WHITE, COL_SLATE);
    gfx_text(12, 50, "Lon:", COL_CYAN, COL_SLATE); gfx_text(42, 50, lo, COL_WHITE, COL_SLATE);

    char c1[12], c2[12];
    fmt_u(c1, (uint32_t)last_ap_cnt); fmt_u(c2, logged_aps);
    gfx_round_rect(6, 66, 110, 34, 4, COL_SLATE);
    gfx_text(12, 70, "LAST SCAN", COL_CYAN, COL_SLATE);
    gfx_text_scaled(12, 82, c1, COL_YELLOW, COL_SLATE, 2);

    gfx_round_rect(124, 66, 110, 34, 4, COL_SLATE);
    gfx_text(130, 70, "WIGLE ROWS", COL_GREEN, COL_SLATE);
    gfx_text_scaled(130, 82, c2, COL_WHITE, COL_SLATE, 2);

    gfx_text(8, 105, vfs_has_sd() ? "File: /sd/data/wardrive_gps/wigle.csv" : "File: /flash/data/wardrive_gps/wigle.csv",
             rgb565(150, 180, 200), COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]ScanNow [B]CSVLog Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
