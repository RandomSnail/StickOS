#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       started = 0;
static int       mode = 0; // 0=Presentation Slides, 1=Camera Shutter, 2=Media Play/Pause
static uint32_t  last_flick_ms = 0;
static char      last_evt[36] = "Pair 'StickOS-Remote' on Phone/PC";

static const char* MODE_NAMES[3] = {"SLIDES WAND", "CAM SHUTTER", "MEDIA CTRL "};

static void set_evt(const char* s) {
    int i = 0; while (s[i] && i < 35) { last_evt[i] = s[i]; i++; } last_evt[i] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = net_ble_hid_start();
    mode = 0; last_flick_ms = 0;
    sys_log("ble_remote.wasm initialized ('StickOS-Remote' BLE HID)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = net_ble_hid_start();

    int conn = net_ble_hid_conn();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        mode = (mode + 1) % 3;
        audio_tone(1000 + (uint32_t)mode * 200u, 25);
    }

    // Air-Gesture Wrist Flicks (gz > +200 -> Right/Next, gz < -200 -> Left/Prev)
    float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);
    int flick_r = (gz > 210.0f && (now - last_flick_ms) > 800u);
    int flick_l = (gz < -210.0f && (now - last_flick_ms) > 800u);

    if (conn) {
        if (inp & INPUT_KEY1_CLICK) {
            if (mode == 0) {
                net_ble_hid_send(BLE_HID_PAGE_KBD, BLE_KEY_RIGHT);
                set_evt("Sent: NEXT SLIDE (->)");
            } else if (mode == 1) {
                net_ble_hid_send(BLE_HID_PAGE_CON, BLE_CON_VOL_UP);
                set_evt("Sent: CAMERA SHUTTER!");
            } else {
                net_ble_hid_send(BLE_HID_PAGE_CON, BLE_CON_PLAY);
                set_evt("Sent: PLAY / PAUSE");
            }
            audio_tone(1480, 35);
        } else if (inp & INPUT_KEY1_LONG) {
            net_ble_hid_send(BLE_HID_PAGE_KBD, BLE_KEY_LEFT);
            set_evt("Sent: PREV SLIDE (<-)");
            audio_tone(920, 35);
        } else if (flick_r) {
            last_flick_ms = now;
            net_ble_hid_send(mode == 1 ? BLE_HID_PAGE_CON : BLE_HID_PAGE_KBD,
                             mode == 1 ? BLE_CON_VOL_UP : BLE_KEY_RIGHT);
            set_evt(mode == 1 ? "Flick -> SHUTTER!" : "Flick Right -> NEXT!");
            audio_tone(1560, 30);
        } else if (flick_l && mode == 0) {
            last_flick_ms = now;
            net_ble_hid_send(BLE_HID_PAGE_KBD, BLE_KEY_LEFT);
            set_evt("Flick Left -> PREV!");
            audio_tone(880, 30);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "BLE AIR REMOTE", COL_CYAN, COL_SLATE);
    uint16_t pc = conn ? COL_GREEN : COL_ORANGE;
    gfx_round_rect(164, 2, 72, 12, 3, pc);
    gfx_text(168, 4, conn ? "PAIRED " : "ADV BLE", COL_BLACK, pc);

    gfx_round_rect(14, 24, 212, 52, 8, COL_SLATE);
    gfx_text(26, 30, "ACTIVE PROFILE:", rgb565(150, 175, 200), COL_SLATE);
    gfx_text_scaled(26, 44, MODE_NAMES[mode], COL_YELLOW, COL_TRANSPARENT, 2);

    gfx_text(14, 84, mode == 0 ? "Flick Wrist L/R or [A] Next" :
                     (mode == 1 ? "Tap [A] or Flick to Snap Photo" : "Tap [A] Play/Pause Media"),
             COL_CYAN, COL_DARKBG);
    gfx_text(14, 100, last_evt, conn ? COL_GREEN : COL_YELLOW, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Trigger [B]Mode   Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
