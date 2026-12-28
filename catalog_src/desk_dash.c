#include "../apps_demo/include/stickos_v1.h"

// Multi-Mode Desk Stand Dashboard: Clock + 16-Band Mini-FFT + Night Mode + Telemetry
// Persists clock offset, 12h/24h preference, and view mode to /data/desk_dash/cfg.bin
static uint16_t* fb = 0;
static int       mic_ok = 0;
static uint32_t  t_off_sec = 12u * 3600u;
static uint32_t  boot_ms = 0;
static int       view_mode = 0; // 0=Clock+EQ, 1=Night Clock, 2=Room Telemetry
static int       fmt_12h = 0;
static uint32_t  peak_db10 = 300;
static uint32_t  min_db10  = 900;

typedef struct {
    uint32_t magic;
    uint32_t off_sec;
    uint32_t view;
    uint32_t h12;
} dash_cfg_t;

static void save_cfg(void) {
    dash_cfg_t c = {0xD4580001u, t_off_sec, (uint32_t)view_mode, (uint32_t)fmt_12h};
    int32_t fd = vfs_open("cfg.bin", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, &c, sizeof(c)); vfs_close(fd); }
}

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    boot_ms = sys_millis();
    peak_db10 = 300; min_db10 = 900;
    dash_cfg_t c;
    int32_t fd = vfs_open("cfg.bin", VFS_MODE_READ);
    if (fd >= 0) {
        if (vfs_read(fd, &c, sizeof(c)) == (int32_t)sizeof(c) && c.magic == 0xD4580001u) {
            t_off_sec = c.off_sec % 86400u;
            view_mode = (int)(c.view % 3u);
            fmt_12h   = (int)(c.h12 & 1u);
        }
        vfs_close(fd);
    }
    mic_ok = audio_mic_start();
    sys_log("desk_dash.wasm initialized (3 modes + VFS save)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!mic_ok) mic_ok = audio_mic_start();

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_LONG) {
        view_mode = (view_mode + 1) % 3;
        save_cfg();
        audio_tone(1200, 30);
    } else if (inp & INPUT_KEY1_CLICK) {
        if (view_mode == 2) {
            peak_db10 = 300; min_db10 = 900;
            audio_tone(900, 25);
        } else {
            t_off_sec = (t_off_sec + 3600u) % 86400u;
            save_cfg();
        }
    }
    if (inp & INPUT_KEY2_CLICK) {
        if (view_mode == 1) {
            fmt_12h = !fmt_12h;
            save_cfg();
        } else {
            t_off_sec = (t_off_sec + 60u) % 86400u;
            save_cfg();
        }
    }

    uint32_t up_s = (sys_millis() - boot_ms) / 1000u;
    uint32_t tot  = (t_off_sec + up_s) % 86400u;
    uint32_t hh24 = tot / 3600u, mm = (tot / 60u) % 60u, ss = tot % 60u;
    uint32_t hh   = fmt_12h ? ((hh24 % 12u) ? (hh24 % 12u) : 12u) : hh24;

    char clk[10];
    clk[0] = (char)('0' + (hh / 10)); clk[1] = (char)('0' + (hh % 10));
    clk[2] = (ss & 1) ? ':' : ' ';
    clk[3] = (char)('0' + (mm / 10)); clk[4] = (char)('0' + (mm % 10));
    clk[5] = 0;

    uint8_t bins[32]; uint32_t phz = 0, db10 = 320;
    for (int i = 0; i < 32; ++i) bins[i] = 0;
    audio_fft_read(bins, &phz, &db10);
    if (db10 > peak_db10) peak_db10 = db10;
    if (db10 > 150 && db10 < min_db10) min_db10 = db10;

    int32_t bat = sys_battery_pct();
    if (bat < 0) bat = 0; if (bat > 100) bat = 100;

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);

    if (view_mode == 0) {
        // Mode 0: Desk Clock + Live 16-Band Spectrum + Battery
        gfx_round_rect(8, 6, 224, 54, 9, COL_SLATE);
        gfx_text_scaled(26, 15, clk, COL_CYAN, COL_TRANSPARENT, 4);
        char sec_s[4] = {(char)('0' + ss / 10), (char)('0' + ss % 10), 0};
        gfx_text_scaled(164, 28, sec_s, COL_YELLOW, COL_TRANSPARENT, 2);
        if (fmt_12h) gfx_text(196, 14, hh24 >= 12 ? "PM" : "AM", COL_ORANGE, COL_SLATE);

        // Live 16-band spectrum card
        gfx_round_rect(8, 65, 134, 50, 6, COL_SLATE);
        for (int i = 0; i < 16; ++i) {
            int h = (bins[i] * 38) / 255;
            if (h < 2) h = 2;
            uint16_t c = (h > 28) ? COL_ORANGE : (h > 16 ? COL_GREEN : COL_CYAN);
            gfx_rect(14 + i * 8, 109 - h, 6, h, c);
        }

        // Battery + dB card
        gfx_round_rect(148, 65, 84, 50, 6, COL_SLATE);
        char bstr[10] = "BAT "; fmt_u32(bstr + 4, (uint32_t)bat);
        int bl = 0; while (bstr[bl]) bl++; bstr[bl++] = '%'; bstr[bl] = 0;
        gfx_text(154, 71, bstr, bat > 25 ? COL_GREEN : COL_RED, COL_SLATE);
        gfx_round_rect(154, 83, 72, 8, 2, COL_BLACK);
        int bw = (int)((bat * 68) / 100);
        if (bw > 2) gfx_round_rect(156, 85, bw, 4, 1, bat > 25 ? COL_GREEN : COL_RED);

        char dbs[12]; fmt_u32(dbs, db10 / 10u);
        int dl = 0; while (dbs[dl]) dl++; dbs[dl++] = ' '; dbs[dl++] = 'd'; dbs[dl++] = 'B'; dbs[dl] = 0;
        gfx_text(154, 98, dbs, COL_YELLOW, COL_SLATE);

        gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
        gfx_text(4, 124, "[A]+1h [B]+1m Hold[A]Mode", rgb565(180, 200, 220), COL_SLATE);
    } else if (view_mode == 1) {
        // Mode 1: Minimalist Warm Amber Night Clock
        uint16_t amb = rgb565(255, 145, 30);
        uint16_t dim = rgb565(90, 48, 12);
        gfx_text_scaled(44, 30, clk, amb, COL_TRANSPARENT, 4);
        if (fmt_12h) gfx_text_scaled(186, 44, hh24 >= 12 ? "PM" : "AM", dim, COL_TRANSPARENT, 2);

        // Smooth seconds progress bar
        gfx_round_rect(20, 86, 200, 8, 3, rgb565(28, 16, 6));
        int sw = (int)((ss * 196u) / 59u);
        if (sw > 2) gfx_round_rect(22, 88, sw, 4, 2, amb);

        char info[24] = "NIGHT | BAT:"; fmt_u32(info + 12, (uint32_t)bat);
        int il = 0; while (info[il]) il++; info[il++] = '%'; info[il] = 0;
        gfx_text(64, 102, info, dim, COL_BLACK);

        gfx_rect(0, 121, STICKOS_FB_W, 14, rgb565(20, 12, 5));
        gfx_text(4, 124, "[A]+1h [B]12/24h Hold[A]Mode", dim, rgb565(20, 12, 5));
    } else {
        // Mode 2: Room Acoustics, Tilt & Session Telemetry
        gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 4, "DESK TELEMETRY", COL_CYAN, COL_SLATE);
        gfx_text(174, 4, clk, COL_YELLOW, COL_SLATE);

        char cur_s[10], pk_s[10], mn_s[10], hz_s[10];
        fmt_u32(cur_s, db10 / 10u); fmt_u32(pk_s, peak_db10 / 10u);
        fmt_u32(mn_s, min_db10 < 900 ? min_db10 / 10u : db10 / 10u);
        fmt_u32(hz_s, phz);

        gfx_round_rect(8, 22, 110, 44, 5, COL_SLATE);
        gfx_text(14, 26, "NOISE (dB)", rgb565(150, 175, 200), COL_SLATE);
        gfx_text_scaled(14, 38, cur_s, db10 > 650 ? COL_RED : COL_GREEN, COL_TRANSPARENT, 3);

        gfx_round_rect(122, 22, 110, 44, 5, COL_SLATE);
        gfx_text(128, 26, "MIN / PEAK dB", rgb565(150, 175, 200), COL_SLATE);
        gfx_text(128, 40, mn_s, COL_CYAN, COL_SLATE);
        gfx_text(162, 40, "/", COL_WHITE, COL_SLATE);
        gfx_text(174, 40, pk_s, COL_ORANGE, COL_SLATE);
        gfx_text(128, 54, "PK Hz:", rgb565(150, 175, 200), COL_SLATE);
        gfx_text(168, 54, hz_s, COL_YELLOW, COL_SLATE);

        // Mini tilt bubble & uptime
        gfx_round_rect(8, 72, 224, 42, 5, COL_SLATE);
        int bx = 46 + (int)(ay * 22.0f); if (bx < 22) bx = 22; if (bx > 70) bx = 70;
        int by = 93 + (int)(ax * 12.0f); if (by < 80) by = 80; if (by > 106) by = 106;
        gfx_round_rect(18, 78, 56, 30, 5, COL_BLACK);
        gfx_rect(45, 78, 2, 30, rgb565(30, 50, 70));
        gfx_rect(18, 92, 56, 2, rgb565(30, 50, 70));
        gfx_round_rect(bx - 4, by - 4, 8, 8, 4, COL_CYAN);

        char ups[18] = "UPTIME: "; fmt_u32(ups + 8, up_s);
        int ul = 0; while (ups[ul]) ul++; ups[ul++] = 's'; ups[ul] = 0;
        gfx_text(84, 80, ups, COL_WHITE, COL_SLATE);
        char b2[16] = "BATTERY: "; fmt_u32(b2 + 9, (uint32_t)bat);
        int b2l = 0; while (b2[b2l]) b2l++; b2[b2l++] = '%'; b2[b2l] = 0;
        gfx_text(84, 96, b2, bat > 25 ? COL_GREEN : COL_RED, COL_SLATE);

        gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
        gfx_text(4, 124, "[A]ZeroPk [B]+1m Hold[A]Mode", COL_WHITE, COL_SLATE);
    }

    gfx_present();
    sys_yield();
}
