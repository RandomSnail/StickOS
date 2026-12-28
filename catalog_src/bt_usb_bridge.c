#include "../apps_demo/include/stickos_v1.h"

// Smart Phone-to-PC BT->USB HID Bridge: 3-Line History + Auto-Enter + 4 Quick HID Macros
static uint16_t* fb = 0;
static int       started = 0, hid_on = 0, auto_cr = 1, macro_idx = 0;
static uint32_t  chars_relayed = 0;
static char      hist[3][35];

static const char* MACRO_LBL[4] = {"Test Type", "Win+L Lock", "Ctrl+C", "Ctrl+V"};

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0] = '0'; o[1] = 0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

static void push_hist(const char* s) {
    for (int r = 2; r > 0; --r)
        for (int i = 0; i < 35; ++i) hist[r][i] = hist[r - 1][i];
    int k = 0;
    while (s[k] && k < 34) { hist[0][k] = (s[k] >= 32 && s[k] < 127) ? s[k] : ' '; k++; }
    hist[0][k] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = net_ble_bridge_start();
    hid_on = 0; auto_cr = 1; macro_idx = 0; chars_relayed = 0;
    for (int r = 0; r < 3; ++r) hist[r][0] = 0;
    push_hist("Pair BLE 'StickOS-Bridge'");
    sys_log("bt_usb_bridge.wasm initialized (history + auto-CR + HID macros)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = net_ble_bridge_start();

    int ble_conn = net_ble_bridge_conn();
    int usb_ok   = usb_is_mounted();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        auto_cr = !auto_cr;
        audio_tone(auto_cr ? 1320 : 840, 30);
    } else if (inp & INPUT_KEY1_CLICK) {
        hid_on = !hid_on;
        usb_set_mode(hid_on ? USB_MODE_HID : USB_MODE_STUDIO);
        audio_tone(hid_on ? 1280 : 680, 45);
    }
    if (inp & INPUT_KEY2_CLICK) {
        if (hid_on && usb_ok) {
            if (macro_idx == 0) { usb_hid_type("Hello from StickOS Bridge!\n"); chars_relayed += 27; push_hist("MACRO> Test Type"); }
            else if (macro_idx == 1) { usb_hid_key(0x0F, HID_MOD_LGUI); push_hist("MACRO> Win+L Lock"); }
            else if (macro_idx == 2) { usb_hid_key(0x06, HID_MOD_LCTRL); push_hist("MACRO> Ctrl+C"); }
            else { usb_hid_key(0x19, HID_MOD_LCTRL); push_hist("MACRO> Ctrl+V"); }
            audio_tone(1520, 30);
        }
        macro_idx = (macro_idx + 1) % 4;
    }

    char rx[64];
    int32_t n = net_ble_bridge_poll(rx, 62);
    if (n > 0) {
        rx[n] = 0;
        push_hist(rx);
        if (hid_on && usb_ok) {
            usb_hid_type(rx);
            if (auto_cr) usb_hid_key(HID_KEY_ENTER, 0);
            chars_relayed += (uint32_t)n;
            audio_tone(1560, 20);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "BT->USB BRIDGE", COL_CYAN, COL_SLATE);
    gfx_text(104, 4, auto_cr ? "CR:ON" : "CR:OF", auto_cr ? COL_GREEN : COL_ORANGE, COL_SLATE);
    gfx_text(176, 4, ble_conn ? "BLE OK" : "WAIT..", ble_conn ? COL_GREEN : COL_YELLOW, COL_SLATE);

    gfx_round_rect(6, 19, 228, 30, 4, COL_SLATE);
    gfx_text(10, 22, "USB HID:", COL_CYAN, COL_SLATE);
    gfx_text(64, 22, hid_on ? (usb_ok ? "LIVE & MOUNTED" : "ON (Plug USB-C)") : "OFF (Press [A])",
             hid_on ? (usb_ok ? COL_GREEN : COL_ORANGE) : COL_YELLOW, COL_SLATE);
    gfx_text(10, 35, "Macro [B]:", rgb565(150, 175, 200), COL_SLATE);
    gfx_text(74, 35, MACRO_LBL[macro_idx], COL_YELLOW, COL_SLATE);
    char cnt[12]; fmt_u(cnt, chars_relayed);
    gfx_text(162, 35, "TX:", COL_CYAN, COL_SLATE);
    gfx_text(182, 35, cnt, COL_GREEN, COL_SLATE);

    gfx_round_rect(6, 53, 228, 60, 4, rgb565(12, 20, 30));
    gfx_text(10, 57, "RELAY LOG:", COL_CYAN, rgb565(12, 20, 30));
    for (int r = 0; r < 3; ++r) {
        if (hist[r][0]) gfx_text(10, 70 + r * 13, hist[r], r == 0 ? COL_WHITE : rgb565(145, 168, 190), rgb565(12, 20, 30));
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]HID Hold[A]CR [B]Macro Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
