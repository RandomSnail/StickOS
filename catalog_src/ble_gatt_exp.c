#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int mode = 0; // 0=SCAN LIST, 1=CONNECTED GATT VIEW
static int sel = 0, dev_cnt = 0;
static char target_name[20] = "--", target_mac[18] = "00:00:00:00:00:00";
static char gatt_info[96] = "Select device -> [A] Connect";

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; sel = 0; dev_cnt = 0;
    net_ble_scan_start();
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (mode == 0) {
        char dn[20], dm[18]; uint32_t meta = 0;
        dev_cnt = net_ble_get_dev(0, dn, dm, &meta);
        if (dev_cnt > 8) dev_cnt = 8;
        if (sel >= dev_cnt && dev_cnt > 0) sel = 0;

        if ((inp & INPUT_KEY2_CLICK) && dev_cnt > 0) {
            sel = (sel + 1) % dev_cnt;
        }
        if ((inp & INPUT_KEY1_CLICK) && dev_cnt > 0) {
            net_ble_get_dev((uint32_t)sel, target_name, target_mac, &meta);
            net_ble_gatt_conn(target_mac);
            mode = 1;
            audio_tone(1200, 45);
        }
    } else {
        int conn = net_ble_gatt_info(gatt_info, sizeof(gatt_info));
        if (inp & INPUT_KEY1_CLICK) {
            if (conn) {
                const uint8_t ping[6] = {'H','E','L','L','O','\n'};
                net_ble_gatt_write(ping, 6);
                audio_tone(1450, 40);
            }
        }
        if (inp & INPUT_KEY2_CLICK) {
            mode = 0;
            net_ble_scan_start();
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "BLE GATT EXPLORER", COL_CYAN, COL_SLATE);
    gfx_text(172, 4, mode ? "GATT" : "SCAN", COL_GREEN, COL_SLATE);

    if (mode == 0) {
        if (dev_cnt == 0) {
            gfx_text(28, 56, "Scanning BLE peripherals...", COL_YELLOW, COL_DARKBG);
        } else {
            int show = dev_cnt > 4 ? 4 : dev_cnt;
            for (int i = 0; i < show; ++i) {
                char dn[20], dm[18]; uint32_t meta = 0;
                net_ble_get_dev((uint32_t)i, dn, dm, &meta);
                int y = 20 + i * 24;
                uint16_t bg = (i == sel) ? rgb565(25, 80, 140) : COL_SLATE;
                gfx_round_rect(6, y, 228, 21, 3, bg);
                gfx_text(10, y + 2, dn[0] ? dn : "Unnamed BLE", i == sel ? COL_WHITE : COL_CYAN, bg);
                gfx_text(10, y + 11, dm, rgb565(175, 195, 210), bg);
            }
        }
    } else {
        gfx_round_rect(6, 22, 228, 34, 4, COL_SLATE);
        gfx_text(12, 26, target_name[0] ? target_name : "Target Peripheral", COL_WHITE, COL_SLATE);
        gfx_text(12, 40, target_mac, COL_CYAN, COL_SLATE);

        gfx_round_rect(6, 62, 228, 46, 4, rgb565(14, 22, 32));
        gfx_text(12, 68, "GATT Discovery / RX:", COL_YELLOW, rgb565(14, 22, 32));
        gfx_text(12, 84, gatt_info, COL_GREEN, rgb565(14, 22, 32));
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, mode ? "[A]SendTX [B]Back Hold[B]X" : "[A]Connect [B]Next Hold[B]X",
             COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
