#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int started = 0, hid_on = 0;
static uint32_t chars_relayed = 0;
static char last_rx[32] = "Waiting for BLE phone text...";

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0]='0'; o[1]=0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = net_ble_bridge_start();
    hid_on = 0;
    chars_relayed = 0;
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = net_ble_bridge_start();

    int ble_conn = net_ble_bridge_conn();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) {
        hid_on = !hid_on;
        usb_set_mode(hid_on ? 2 : 0); // 2=USB_MODE_HID, 0=USB_MODE_STUDIO
        audio_tone(hid_on ? 1200 : 700, 45);
    }
    if (inp & INPUT_KEY2_CLICK) {
        if (hid_on) {
            usb_hid_type("Hello via StickOS BT-USB Bridge!\n");
            chars_relayed += 33;
        }
    }

    char rx[64];
    int32_t n = net_ble_bridge_poll(rx, 63);
    if (n > 0) {
        rx[n] = 0;
        int k = 0;
        while (rx[k] && k < 31) { last_rx[k] = (rx[k] >= 32 && rx[k] < 127) ? rx[k] : ' '; k++; }
        last_rx[k] = 0;
        if (hid_on) {
            usb_hid_type(rx);
            chars_relayed += (uint32_t)n;
            audio_tone(1500, 20);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "BT -> USB HID BRIDGE", COL_CYAN, COL_SLATE);
    gfx_text(176, 4, ble_conn ? "BLE OK" : "WAIT..", ble_conn ? COL_GREEN : COL_YELLOW, COL_SLATE);

    gfx_round_rect(6, 20, 228, 36, 4, COL_SLATE);
    gfx_text(12, 24, "BLE NUS: StickOS-Bridge", COL_WHITE, COL_SLATE);
    gfx_text(12, 38, "USB HID:", COL_CYAN, COL_SLATE);
    gfx_text(74, 38, hid_on ? "ACTIVE (Typing to PC)" : "ARMED OFF (Press [A])",
             hid_on ? COL_GREEN : COL_YELLOW, COL_SLATE);

    gfx_round_rect(6, 60, 228, 34, 4, rgb565(14, 22, 32));
    gfx_text(12, 65, "Last Relayed:", COL_CYAN, rgb565(14, 22, 32));
    gfx_text(12, 78, last_rx, COL_WHITE, rgb565(14, 22, 32));

    char cnt[12]; fmt_u(cnt, chars_relayed);
    gfx_text(8, 102, "Relayed chars:", COL_CYAN, COL_DARKBG);
    gfx_text(104, 102, cnt, COL_GREEN, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]USB-HID [B]TestType Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
