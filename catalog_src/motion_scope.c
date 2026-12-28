#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int mode = 0;      // 0=ACCEL, 1=GYRO, 2=FREEZE
static int prev_mode = 0; // remembers ACCEL/GYRO while frozen
static int thr_idx = 1;   // 0=1.5g, 1=2.5g, 2=4.0g, 3=OFF
static const float THR_G[4] = { 1.5f, 2.5f, 4.0f, 99.0f };
static const char* THR_LBL[4] = { "1.5g", "2.5g", "4.0g", "OFF " };

#define SCOPE_N 72
static int8_t hx[SCOPE_N], hy[SCOPE_N], hz[SCOPE_N];
static int hpos = 0;

static float cur_x = 0.0f, cur_y = 0.0f, cur_z = 1.0f;
static float peak_g = 1.0f;
static uint32_t motion_events = 0;
static uint32_t logged_events = 0;
static uint32_t last_beep_ms = 0;
static uint32_t flash_ms = 0;

static int clamp_i(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char* put_u32(char* p, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { *p++ = '0'; *p = 0; return p; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    while (k--) *p++ = t[k];
    *p = 0;
    return p;
}

static char* put_signed_1dp(char* p, float v) {
    int neg = 0;
    if (v < 0.0f) { neg = 1; v = -v; }
    int t10 = (int)(v * 10.0f + 0.5f);
    *p++ = neg ? '-' : '+';
    p = put_u32(p, (uint32_t)(t10 / 10));
    *p++ = '.';
    *p++ = (char)('0' + (t10 % 10));
    *p = 0;
    return p;
}

static char* put_signed_int(char* p, float v) {
    int iv = (int)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
    if (iv < 0) { *p++ = '-'; iv = -iv; }
    else *p++ = '+';
    return put_u32(p, (uint32_t)iv);
}

static float approx_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x > 1.0f ? x * 0.5f : 1.0f;
    for (int i = 0; i < 6; ++i) r = 0.5f * (r + x / r);
    return r;
}

static void log_shock_vfs(uint32_t now_ms, float g_mag, float ax, float ay, float az) {
    int32_t fd = vfs_open("shocks.txt", VFS_MODE_APPEND);
    if (fd < 0) return;
    char line[72];
    char* p = line;
    p = put_str(p, "t=");
    p = put_u32(p, now_ms / 1000u);
    p = put_str(p, "s G=");
    int g10 = (int)(g_mag * 10.0f + 0.5f);
    p = put_u32(p, (uint32_t)(g10 / 10));
    *p++ = '.'; *p++ = (char)('0' + (g10 % 10));
    p = put_str(p, " X="); p = put_signed_1dp(p, ax);
    p = put_str(p, " Y="); p = put_signed_1dp(p, ay);
    p = put_str(p, " Z="); p = put_signed_1dp(p, az);
    *p++ = '\n'; *p = 0;
    vfs_write(fd, line, (uint32_t)(p - line));
    vfs_close(fd);
    logged_events++;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; prev_mode = 0; thr_idx = 1;
    hpos = 0; peak_g = 1.0f;
    motion_events = 0; logged_events = 0;
    last_beep_ms = 0; flash_ms = 0;
    for (int i = 0; i < SCOPE_N; ++i) { hx[i] = 0; hy[i] = 0; hz[i] = 0; }
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) {
        if (mode == 0) { mode = 1; prev_mode = 1; }
        else if (mode == 1) { mode = 2; }
        else { mode = 0; prev_mode = 0; }
        audio_tone(mode == 2 ? 660 : 980, 18);
    }
    if (inp & INPUT_KEY1_LONG) {
        thr_idx = (thr_idx + 1) & 3;
        audio_tone(thr_idx == 3 ? 420 : 1200, 25);
    }
    if (inp & INPUT_KEY2_CLICK) {
        peak_g = 1.0f;
        motion_events = 0;
        audio_tone(780, 20);
    }

    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    float g_mag = approx_sqrt(ax * ax + ay * ay + az * az);
    if (g_mag > peak_g) peak_g = g_mag;

    if (thr_idx < 3 && g_mag >= THR_G[thr_idx] && (now - last_beep_ms >= 500u)) {
        last_beep_ms = now;
        flash_ms = now + 600u;
        motion_events++;
        audio_tone(1550, 35);
        log_shock_vfs(now, g_mag, ax, ay, az);
    }

    if (mode != 2) {
        int active = mode;
        if (active == 0) {
            cur_x = ax; cur_y = ay; cur_z = az;
            hx[hpos] = (int8_t)clamp_i((int)(ax * 13.0f), -26, 26);
            hy[hpos] = (int8_t)clamp_i((int)(ay * 13.0f), -26, 26);
            hz[hpos] = (int8_t)clamp_i((int)(az * 13.0f), -26, 26);
        } else {
            cur_x = gx; cur_y = gy; cur_z = gz;
            hx[hpos] = (int8_t)clamp_i((int)(gx * 0.11f), -26, 26);
            hy[hpos] = (int8_t)clamp_i((int)(gy * 0.11f), -26, 26);
            hz[hpos] = (int8_t)clamp_i((int)(gz * 0.11f), -26, 26);
        }
        hpos = (hpos + 1) % SCOPE_N;
    }

    int is_shock = (now < flash_ms);
    uint16_t hdr_bg = is_shock ? rgb565(145, 22, 22) : COL_SLATE;

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, hdr_bg);

    const char* title = (mode == 0) ? "SCOPE: ACCEL (g)" :
                        (mode == 1) ? "SCOPE: GYRO (d/s)" : "SCOPE: HOLD";
    gfx_text(4, 4, title, mode == 2 ? COL_YELLOW : COL_CYAN, hdr_bg);

    char tbuf[16];
    char* tp = put_str(tbuf, "THR:");
    put_str(tp, THR_LBL[thr_idx]);
    gfx_text(182, 4, tbuf, thr_idx == 3 ? COL_ORANGE : COL_GREEN, hdr_bg);

    // Scrolling 3-axis oscilloscope panel (228x64)
    uint16_t scope_bg = rgb565(9, 14, 22);
    gfx_round_rect(6, 19, 228, 64, 4, scope_bg);
    // Reference grid lines (0g center + +/-1g dashed guides)
    gfx_line(8, 51, 232, 51, rgb565(36, 52, 70));
    for (int gx_dot = 10; gx_dot < 230; gx_dot += 8) {
        gfx_line(gx_dot, 38, gx_dot + 3, 38, rgb565(22, 34, 48));
        gfx_line(gx_dot, 64, gx_dot + 3, 64, rgb565(22, 34, 48));
    }

    for (int i = 1; i < SCOPE_N; ++i) {
        int i0 = (hpos + i - 1) % SCOPE_N;
        int i1 = (hpos + i) % SCOPE_N;
        int x0 = 10 + (i - 1) * 3;
        int x1 = 10 + i * 3;
        gfx_line(x0, 51 - hx[i0], x1, 51 - hx[i1], COL_RED);
        gfx_line(x0, 51 - hy[i0], x1, 51 - hy[i1], COL_GREEN);
        gfx_line(x0, 51 - hz[i0], x1, 51 - hz[i1], COL_CYAN);
    }

    if (mode == 2) {
        gfx_text(188, 22, "FROZEN", COL_YELLOW, scope_bg);
    } else if (is_shock) {
        gfx_text(192, 22, "SHOCK!", COL_RED, scope_bg);
    }

    // Numeric X / Y / Z readout strip
    char bx[14], by[14], bz[14];
    int show_gyro = (mode == 1) || (mode == 2 && prev_mode == 1);
    if (!show_gyro) {
        put_signed_1dp(put_str(bx, "X:"), cur_x);
        put_signed_1dp(put_str(by, "Y:"), cur_y);
        put_signed_1dp(put_str(bz, "Z:"), cur_z);
    } else {
        put_signed_int(put_str(bx, "X:"), cur_x);
        put_signed_int(put_str(by, "Y:"), cur_y);
        put_signed_int(put_str(bz, "Z:"), cur_z);
    }
    gfx_text(8,   87, bx, COL_RED,   COL_DARKBG);
    gfx_text(86,  87, by, COL_GREEN, COL_DARKBG);
    gfx_text(164, 87, bz, COL_CYAN,  COL_DARKBG);

    // Peak G + Shock Event count + VFS Log count
    char sb[42];
    char* sp = put_str(sb, "PK:");
    int pk10 = (int)(peak_g * 10.0f + 0.5f);
    sp = put_u32(sp, (uint32_t)(pk10 / 10));
    *sp++ = '.'; *sp++ = (char)('0' + (pk10 % 10));
    sp = put_str(sp, "g  EV:");
    sp = put_u32(sp, motion_events);
    sp = put_str(sp, "  LOG:");
    put_u32(sp, logged_events);
    gfx_text(8, 102, sb, COL_YELLOW, COL_DARKBG);

    if (is_shock) {
        gfx_text(184, 102, "SAVED!", COL_GREEN, COL_DARKBG);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Mode Hld[A]Thr [B]Clr Hld[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
