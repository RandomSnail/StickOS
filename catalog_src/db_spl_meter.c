#include "../apps_demo/include/stickos_v1.h"

#define HIST_N 56

static uint16_t* fb = 0;
static int       mic_ok = 0;
static uint16_t  hist[HIST_N]; // dB x10
static int       h_idx = 0;
static uint32_t  peak_db10 = 0;
static uint32_t  sum_db10 = 0;
static uint32_t  cnt_samples = 0;
static uint32_t  thresh_db = 80;
static char      msg[36] = "[A]Save CSV  [B]Reset Peak";

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void fmt_db10(char* out, uint32_t db10) {
    int p = 0;
    uint32_t w = db10 / 10u, f = db10 % 10u;
    if (w >= 100) out[p++] = (char)('0' + (w / 100) % 10);
    if (w >= 10)  out[p++] = (char)('0' + (w / 10) % 10);
    out[p++] = (char)('0' + (w % 10));
    out[p++] = '.';
    out[p++] = (char)('0' + f);
    out[p] = 0;
}

static void set_msg(const char* s) {
    int i = 0; while (s[i] && i < 35) { msg[i] = s[i]; i++; } msg[i] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mic_ok = audio_mic_start();
    for (int i = 0; i < HIST_N; ++i) hist[i] = 300;
    h_idx = 0; peak_db10 = 0; sum_db10 = 0; cnt_samples = 0; thresh_db = 80;
    sys_log("db_spl_meter.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!mic_ok) mic_ok = audio_mic_start();

    uint8_t bins[32];
    uint32_t peak_hz = 0, db10 = 320;
    audio_fft_read(bins, &peak_hz, &db10);
    if (db10 < 250) db10 = 250;
    if (db10 > 1150) db10 = 1150;

    hist[h_idx] = (uint16_t)db10;
    h_idx = (h_idx + 1) % HIST_N;
    if (db10 > peak_db10) peak_db10 = db10;
    sum_db10 += db10;
    cnt_samples++;
    uint32_t avg_db10 = sum_db10 / cnt_samples;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        peak_db10 = db10; sum_db10 = db10; cnt_samples = 1;
        set_msg("Peak & Average Reset");
    }
    if (inp & INPUT_KEY1_LONG) {
        thresh_db = (thresh_db == 70) ? 80 : ((thresh_db == 80) ? 90 : 70);
        set_msg("Alert Threshold Updated");
    } else if (inp & INPUT_KEY1_CLICK) {
        int32_t fd = vfs_open("spl_log.csv", VFS_MODE_APPEND);
        if (fd >= 0) {
            char line[32]; int p = 0;
            char a[8], b[8]; fmt_db10(a, db10); fmt_db10(b, peak_db10);
            for (int i = 0; a[i]; ++i) line[p++] = a[i];
            line[p++] = ',';
            for (int i = 0; b[i]; ++i) line[p++] = b[i];
            line[p++] = '\n';
            vfs_write(fd, line, (uint32_t)p);
            vfs_close(fd);
            set_msg("Appended to spl_log.csv!");
        }
    }

    int loud = (db10 >= thresh_db * 10u);
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, loud ? rgb565(135, 25, 25) : COL_SLATE);
    gfx_text(4, 4, "dB SPL METER", COL_CYAN, loud ? rgb565(135, 25, 25) : COL_SLATE);
    char ths[12] = "LIM:";
    fmt_u32(ths + 4, thresh_db);
    gfx_text(178, 4, ths, COL_YELLOW, loud ? rgb565(135, 25, 25) : COL_SLATE);

    // Big live dB card + Peak/Avg card
    uint16_t dcol = loud ? COL_RED : (db10 > 650 ? COL_YELLOW : COL_GREEN);
    gfx_round_rect(6, 20, 128, 42, 6, COL_SLATE);
    char dbs[10]; fmt_db10(dbs, db10);
    gfx_text_scaled(14, 28, dbs, dcol, COL_TRANSPARENT, 3);
    gfx_text(108, 46, "dB", COL_WHITE, COL_SLATE);

    gfx_round_rect(140, 20, 94, 42, 6, COL_SLATE);
    char pks[16] = "PK: "; fmt_db10(pks + 4, peak_db10);
    char avs[16] = "AV: "; fmt_db10(avs + 4, avg_db10);
    gfx_text(146, 27, pks, COL_ORANGE, COL_SLATE);
    gfx_text(146, 44, avs, COL_CYAN, COL_SLATE);

    // Scrolling dB sparkline graph (y = 66..102)
    gfx_round_rect(6, 66, 228, 36, 4, COL_BLACK);
    for (int i = 0; i < HIST_N; ++i) {
        int idx = (h_idx + i) % HIST_N;
        int v = (int)hist[idx] - 250; // 0..900
        if (v < 0) v = 0; if (v > 900) v = 900;
        int h = (v * 32) / 900;
        if (h < 1) h = 1;
        uint16_t bc = (hist[idx] >= thresh_db * 10u) ? COL_RED : (hist[idx] > 650 ? COL_YELLOW : COL_GREEN);
        gfx_rect(9 + i * 4, 100 - h, 3, h, bc);
    }

    gfx_text(6, 106, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Log Hold[A]Lim [B]Rst Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
