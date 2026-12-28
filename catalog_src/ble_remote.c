#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       started = 0;
static int       mode = 0; // 0=Slides, 1=Camera, 2=Media, 3=Scroll/Space
static uint32_t  last_flick_ms = 0;
static uint32_t  tx_count = 0;
static uint32_t  timer_end_ms = 0;
static uint32_t  last_tick_s = 99;
static int       flick_on = 1;
static char      last_evt[38] = "Pair 'StickOS-Remote' in BT Settings";

static const char* MODE_NAMES[4] = { "SLIDES WAND", "CAM SHUTTER", "MEDIA CTRL ", "SPACE / SCR" };
static const char* MODE_HINT[4]  = {
    "[A]Next Hld[A]Prev  Flick L/R",
    "[A]Snap Hld[A]3s Timer  Flick",
    "[A]Play/Pse Hld[A]Vol+  Flick",
    "[A]Space Hld[A]Next  Flick L/R"
};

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

static void set_evt(const char* s) {
    int i = 0; while (s[i] && i < 37) { last_evt[i] = s[i]; i++; } last_evt[i] = 0;
}

static void fire_hid(uint32_t page, uint32_t code, const char* label, uint32_t tone_hz) {
    net_ble_hid_send(page, code);
    tx_count++;
    set_evt(label);
    audio_tone(tone_hz, 30);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = net_ble_hid_start();
    mode = 0; last_flick_ms = 0; tx_count = 0;
    timer_end_ms = 0; last_tick_s = 99; flick_on = 1;
    sys_log("ble_remote.wasm v2 initialized ('StickOS-Remote' BLE HID)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = net_ble_hid_start();

    int conn = net_ble_hid_conn();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        mode = (mode + 1) & 3;
        timer_end_ms = 0;
        audio_tone(980 + (uint32_t)mode * 160u, 22);
    }

    // Air-Gesture Wrist Flicks (gz > +200 -> Right/Next, gz < -200 -> Left/Prev)
    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    int flick_r = (flick_on && gz > 200.0f && (now - last_flick_ms) > 750u);
    int flick_l = (flick_on && gz < -200.0f && (now - last_flick_ms) > 750u);

    // Camera 3-second self-timer handler
    if (timer_end_ms > 0u) {
        if (now >= timer_end_ms) {
            timer_end_ms = 0;
            last_tick_s = 99;
            if (conn) fire_hid(BLE_HID_PAGE_CON, BLE_CON_VOL_UP, "3s Timer -> SHUTTER SNAP!", 1750);
            else { set_evt("Timer done (not paired!)"); audio_tone(400, 60); }
        } else {
            uint32_t rem_s = (timer_end_ms - now + 999u) / 1000u;
            if (rem_s != last_tick_s) {
                last_tick_s = rem_s;
                audio_tone(1000, 28);
            }
        }
    }

    if (inp & INPUT_KEY1_CLICK) {
        if (!conn) {
            set_evt("Waiting for BLE pair...");
            audio_tone(420, 25);
        } else if (mode == 0) {
            fire_hid(BLE_HID_PAGE_KBD, BLE_KEY_RIGHT, "Sent: NEXT SLIDE (->)", 1480);
        } else if (mode == 1) {
            fire_hid(BLE_HID_PAGE_CON, BLE_CON_VOL_UP, "Sent: CAMERA SHUTTER!", 1620);
        } else if (mode == 2) {
            fire_hid(BLE_HID_PAGE_CON, BLE_CON_PLAY, "Sent: PLAY / PAUSE", 1360);
        } else {
            fire_hid(BLE_HID_PAGE_KBD, BLE_KEY_SPACE, "Sent: SPACE / SCROLL", 1420);
        }
    } else if (inp & INPUT_KEY1_LONG) {
        if (mode == 1) {
            timer_end_ms = now + 3000u;
            last_tick_s = 4;
            set_evt("3s Self-Timer Armed...");
        } else if (!conn) {
            flick_on = !flick_on;
            set_evt(flick_on ? "Wrist Flick Gestures: ON" : "Wrist Flick Gestures: OFF");
            audio_tone(flick_on ? 1200 : 500, 25);
        } else if (mode == 0) {
            fire_hid(BLE_HID_PAGE_KBD, BLE_KEY_LEFT, "Sent: PREV SLIDE (<-)", 920);
        } else if (mode == 2) {
            fire_hid(BLE_HID_PAGE_CON, BLE_CON_VOL_UP, "Sent: VOLUME UP (+)", 1520);
        } else {
            fire_hid(BLE_HID_PAGE_KBD, BLE_KEY_RIGHT, "Sent: NEXT PAGE (->)", 1280);
        }
    } else if (conn && flick_r) {
        last_flick_ms = now;
        if (mode == 1) fire_hid(BLE_HID_PAGE_CON, BLE_CON_VOL_UP, "Flick R -> SHUTTER!", 1640);
        else if (mode == 2) fire_hid(BLE_HID_PAGE_CON, BLE_CON_PLAY, "Flick R -> PLAY/PAUSE!", 1420);
        else fire_hid(BLE_HID_PAGE_KBD, BLE_KEY_RIGHT, "Flick R -> NEXT (->)", 1560);
    } else if (conn && flick_l) {
        last_flick_ms = now;
        if (mode == 0 || mode == 3) fire_hid(BLE_HID_PAGE_KBD, BLE_KEY_LEFT, "Flick L -> PREV (<-)", 880);
        else if (mode == 2) fire_hid(BLE_HID_PAGE_CON, BLE_CON_VOL_UP, "Flick L -> VOL UP (+)", 1500);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "BLE AIR REMOTE", COL_CYAN, COL_SLATE);

    char tx_s[14];
    put_u32(put_str(tx_s, "TX:"), tx_count);
    gfx_text(104, 4, tx_s, COL_YELLOW, COL_SLATE);

    uint16_t pc = conn ? COL_GREEN : COL_ORANGE;
    gfx_round_rect(166, 2, 70, 12, 3, pc);
    gfx_text(172, 4, conn ? "PAIRED " : "ADV BLE", COL_BLACK, pc);

    // Profile card (or 3s countdown splash)
    uint16_t card_bg = (timer_end_ms > 0u) ? rgb565(150, 40, 18) : COL_SLATE;
    gfx_round_rect(10, 20, 220, 48, 6, card_bg);
    if (timer_end_ms > 0u) {
        uint32_t rem_s = (timer_end_ms > now) ? ((timer_end_ms - now + 999u) / 1000u) : 0u;
        char cbuf[16];
        put_str(put_u32(put_str(cbuf, "SNAP IN "), rem_s), "...");
        gfx_text(22, 25, "SELF-TIMER ARMED", COL_YELLOW, card_bg);
        gfx_text_scaled(22, 39, cbuf, COL_WHITE, COL_TRANSPARENT, 2);
    } else {
        char plbl[24];
        char* pp = put_str(plbl, "PROFILE ");
        *pp++ = (char)('1' + mode);
        put_str(pp, "/4:");
        gfx_text(20, 24, plbl, rgb565(155, 185, 210), card_bg);
        gfx_text(162, 24, flick_on ? "FLICK:ON" : "FLICK:OF", flick_on ? COL_GREEN : COL_ORANGE, card_bg);
        gfx_text_scaled(20, 38, MODE_NAMES[mode], COL_YELLOW, COL_TRANSPARENT, 2);
    }

    // Live Gyro Flick Meter bar (centered at x=120)
    gfx_round_rect(10, 72, 220, 12, 3, rgb565(14, 22, 34));
    gfx_line(120, 72, 120, 84, rgb565(65, 85, 105));
    int gpix = (int)(gz * 0.45f);
    if (gpix > 104) gpix = 104;
    if (gpix < -104) gpix = -104;
    uint16_t gc = (gpix > 85 || gpix < -85) ? COL_YELLOW : COL_CYAN;
    if (gpix >= 0) gfx_rect(120, 74, gpix > 0 ? gpix : 1, 8, gc);
    else           gfx_rect(120 + gpix, 74, -gpix, 8, gc);
    gfx_text(14, 74, "L", rgb565(120, 140, 160), rgb565(14, 22, 34));
    gfx_text(220, 74, "R", rgb565(120, 140, 160), rgb565(14, 22, 34));

    gfx_text(10, 89, MODE_HINT[mode], COL_CYAN, COL_DARKBG);
    gfx_text(10, 103, last_evt, conn ? COL_GREEN : COL_YELLOW, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Send Hld[A]Alt [B]Prof Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
