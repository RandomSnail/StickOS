#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int has_mag = 0;
static float heading_deg = 0.0f;
static float cal_off = 0.0f;
static uint32_t last_ms = 0;

static float my_atan2(float y, float x) {
    // Fast quadrant-aware polynomial atan2 (no libm needed in wasm32-freestanding)
    if (x == 0.0f && y == 0.0f) return 0.0f;
    float ax = x < 0 ? -x : x;
    float ay = y < 0 ? -y : y;
    float a = (ax < ay) ? (ax / ay) : (ay / ax);
    float s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    if (y < 0) r = -r;
    return r;
}

static float my_sin(float r) {
    while (r > 3.14159265f) r -= 6.2831853f;
    while (r < -3.14159265f) r += 6.2831853f;
    float x = r;
    float s = x - (x*x*x)/6.0f + (x*x*x*x*x)/120.0f;
    return s;
}

static float my_cos(float r) { return my_sin(r + 1.5707963f); }

static void fmt_u(char* o, int v) {
    if (v < 0) v = 0;
    o[0] = (char)('0' + (v / 100) % 10);
    o[1] = (char)('0' + (v / 10) % 10);
    o[2] = (char)('0' + (v % 10));
    o[3] = 0;
}

static void probe_mag(void) {
    uint8_t cfg[2] = {0x09, 0x1D}; // QMC5883L continuous 200Hz 8G
    has_mag = bus_i2c_xfer(0x0D, cfg, 2, 0, 0) ? 1 : 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    probe_mag();
    heading_deg = 0.0f; cal_off = 0.0f;
    last_ms = sys_millis();
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    float dt = (now > last_ms) ? ((float)(now - last_ms) * 0.001f) : 0.02f;
    if (dt > 0.1f) dt = 0.02f;
    last_ms = now;

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_CLICK) { cal_off = -heading_deg; audio_tone(1200, 35); }
    if (inp & INPUT_KEY2_CLICK) { probe_mag(); audio_tone(900, 35); }

    float ax=0, ay=0, az=1, gx=0, gy=0, gz=0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);

    if (has_mag) {
        uint8_t reg = 0x00, raw[6];
        if (bus_i2c_xfer(0x0D, &reg, 1, raw, 6)) {
            int16_t mx = (int16_t)((raw[1] << 8) | raw[0]);
            int16_t my = (int16_t)((raw[3] << 8) | raw[2]);
            int16_t mz = (int16_t)((raw[5] << 8) | raw[4]);
            float pitch = my_atan2(ax, az);
            float roll  = my_atan2(ay, az);
            float xh = (float)mx * my_cos(pitch) + (float)mz * my_sin(pitch);
            float yh = (float)mx * my_sin(roll) * my_sin(pitch) + (float)my * my_cos(roll) - (float)mz * my_sin(roll) * my_cos(pitch);
            heading_deg = my_atan2(yh, xh) * 57.29578f;
        }
    } else {
        // Gyro yaw-integration fallback when no external magnetometer is attached
        heading_deg += gz * dt;
    }

    float h = heading_deg + cal_off;
    while (h < 0.0f) h += 360.0f;
    while (h >= 360.0f) h -= 360.0f;
    int hi = (int)h;

    const char* card = "N ";
    if (hi >= 338 || hi < 23) card = "N ";
    else if (hi < 68)  card = "NE";
    else if (hi < 113) card = "E ";
    else if (hi < 158) card = "SE";
    else if (hi < 203) card = "S ";
    else if (hi < 248) card = "SW";
    else if (hi < 293) card = "W ";
    else               card = "NW";

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "TILT COMPASS", COL_CYAN, COL_SLATE);
    gfx_text(136, 4, has_mag ? "QMC5883 OK" : "GYRO MODE", has_mag ? COL_GREEN : COL_YELLOW, COL_SLATE);

    // Compass dial on left
    int cx = 64, cy = 68, r = 38;
    gfx_round_rect(cx - r, cy - r, r * 2, r * 2, r, COL_SLATE);
    gfx_text(cx - 3, cy - r + 3, "N", COL_RED, COL_SLATE);
    gfx_text(cx - 3, cy + r - 11, "S", COL_CYAN, COL_SLATE);
    gfx_text(cx + r - 10, cy - 4, "E", COL_WHITE, COL_SLATE);
    gfx_text(cx - r + 4, cy - 4, "W", COL_WHITE, COL_SLATE);

    float rad = -h * 0.0174533f;
    int nx = cx + (int)(my_sin(rad) * 26.0f);
    int ny = cy - (int)(my_cos(rad) * 26.0f);
    gfx_line(cx, cy, nx, ny, COL_RED);
    gfx_rect(cx - 2, cy - 2, 5, 5, COL_WHITE);

    // Big digital heading on right
    char db[8]; fmt_u(db, hi);
    gfx_text_scaled(124, 34, db, COL_WHITE, COL_DARKBG, 3);
    gfx_text_scaled(196, 34, "o", COL_CYAN, COL_DARKBG, 2);
    gfx_text_scaled(140, 74, card, COL_GREEN, COL_DARKBG, 3);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]ZeroN [B]ProbeMag Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
