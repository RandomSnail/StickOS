#include "../apps_demo/include/stickos_v1.h"

#define WAVE_N 110

static uint16_t* fb = 0;
static int16_t   wave[WAVE_N]; // mg delta
static int       w_idx = 0;
static float     prev_ax = 0, prev_ay = 0, prev_az = 1.0f;
static int32_t   peak_mg = 0;
static int32_t   cur_mg = 0;
static char      msg[36] = "[A]Save Log  [B]Reset Peak";

static void fmt_g(char* out, int32_t mg) {
    int p = 0;
    if (mg < 0) mg = -mg;
    int32_t w = mg / 1000;
    int32_t f = (mg % 1000) / 10;
    out[p++] = (char)('0' + (w % 10));
    out[p++] = '.';
    out[p++] = (char)('0' + (f / 10) % 10);
    out[p++] = (char)('0' + (f % 10));
    out[p++] = 'g';
    out[p]   = 0;
}

static void set_msg(const char* s) {
    int i = 0; while (s[i] && i < 35) { msg[i] = s[i]; i++; } msg[i] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    for (int i = 0; i < WAVE_N; ++i) wave[i] = 0;
    w_idx = 0; peak_mg = 0; cur_mg = 0;
    sys_log("vib_logger.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);

    float dx = ax - prev_ax, dy = ay - prev_ay, dz = az - prev_az;
    prev_ax = ax; prev_ay = ay; prev_az = az;
    float ad = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) + (dz < 0 ? -dz : dz);
    cur_mg = (int32_t)(ad * 1000.0f);
    if (cur_mg > 4000) cur_mg = 4000;
    if (cur_mg > peak_mg) peak_mg = cur_mg;

    wave[w_idx] = (int16_t)cur_mg;
    w_idx = (w_idx + 1) % WAVE_N;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        peak_mg = 0;
        set_msg("Peak Vibration Reset");
    }
    if (inp & INPUT_KEY1_CLICK) {
        int32_t fd = vfs_open("vib.csv", VFS_MODE_APPEND);
        if (fd >= 0) {
            char l[24]; fmt_g(l, cur_mg);
            int p = 0; while (l[p]) p++;
            l[p++] = ',';
            fmt_g(l + p, peak_mg);
            while (l[p]) p++;
            l[p++] = '\n';
            vfs_write(fd, l, (uint32_t)p);
            vfs_close(fd);
            set_msg("Logged G-force to vib.csv!");
        }
    }

    int sev = (peak_mg > 800) ? 2 : (peak_mg > 220 ? 1 : 0);
    uint16_t scol = sev == 2 ? COL_RED : (sev == 1 ? COL_YELLOW : COL_GREEN);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "VIBRATION LOGGER", COL_CYAN, COL_SLATE);
    gfx_round_rect(170, 2, 66, 12, 3, scol);
    gfx_text(176, 4, sev == 2 ? "SEVERE " : (sev == 1 ? "MODERT" : "SMOOTH "), COL_BLACK, scol);

    char cs[12], ps[12];
    fmt_g(cs, cur_mg);
    fmt_g(ps, peak_mg);

    gfx_round_rect(6, 20, 110, 26, 4, COL_SLATE);
    gfx_text(10, 23, "LIVE:", rgb565(150, 175, 200), COL_SLATE);
    gfx_text_scaled(44, 26, cs, COL_CYAN, COL_TRANSPARENT, 2);

    gfx_round_rect(122, 20, 112, 26, 4, COL_SLATE);
    gfx_text(126, 23, "PEAK:", rgb565(150, 175, 200), COL_SLATE);
    gfx_text_scaled(160, 26, ps, scol, COL_TRANSPARENT, 2);

    // Seismic oscilloscope trace
    gfx_round_rect(6, 50, 228, 52, 4, COL_BLACK);
    for (int i = 0; i < WAVE_N; ++i) {
        int idx = (w_idx + i) % WAVE_N;
        int h = (wave[idx] * 46) / 1200;
        if (h > 46) h = 46;
        if (h < 1) h = 1;
        uint16_t c = wave[idx] > 700 ? COL_RED : (wave[idx] > 200 ? COL_YELLOW : COL_GREEN);
        gfx_rect(10 + i * 2, 99 - h, 2, h, c);
    }

    gfx_text(6, 106, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Log CSV   [B]Reset   Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
