#include "../apps_demo/include/stickos_v1.h"

// Full BLE GATT Scanner & Interactive Multi-Payload TX Probe + VFS Log
static uint16_t* fb = 0;
static int       mode = 0; // 0=SCAN LIST, 1=CONNECTED GATT VIEW
static int       sel = 0, dev_cnt = 0, tx_idx = 0;
static uint32_t  tx_cnt = 0;
static char      target_name[20] = "--", target_mac[18] = "00:00:00:00:00:00";
static char      gatt_info[96] = "Select device -> [A] Connect";

static const char* TX_LBL[5]  = {"HELLO", "AT\\r\\n", "PING", "0x01 00", "INFO"};
static const uint8_t TX_LEN[5] = {6, 4, 5, 2, 5};

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0] = '0'; o[1] = 0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

static void send_selected_tx(void) {
    const uint8_t p0[6] = {'H','E','L','L','O','\n'};
    const uint8_t p1[4] = {'A','T','\r','\n'};
    const uint8_t p2[5] = {'P','I','N','G','\n'};
    const uint8_t p3[2] = {0x01, 0x00};
    const uint8_t p4[5] = {'I','N','F','O','\n'};
    const uint8_t* ptr = (tx_idx == 0) ? p0 : (tx_idx == 1 ? p1 : (tx_idx == 2 ? p2 : (tx_idx == 3 ? p3 : p4)));
    net_ble_gatt_write(ptr, TX_LEN[tx_idx]);
    tx_cnt++;
    audio_tone(1480, 35);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; sel = 0; dev_cnt = 0; tx_idx = 0; tx_cnt = 0;
    net_ble_scan_start();
    sys_log("ble_gatt_exp.wasm initialized (16-dev scanner + 5 TX payloads)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (mode == 0) {
        char dn[20], dm[18]; uint32_t meta = 0;
        dev_cnt = net_ble_get_dev(0, dn, dm, &meta);
        if (dev_cnt > 16) dev_cnt = 16;
        if (sel >= dev_cnt && dev_cnt > 0) sel = 0;

        if ((inp & INPUT_KEY2_CLICK) && dev_cnt > 0) sel = (sel + 1) % dev_cnt;
        if (inp & INPUT_KEY1_LONG) {
            net_ble_scan_start();
            audio_tone(960, 30);
        } else if ((inp & INPUT_KEY1_CLICK) && dev_cnt > 0) {
            net_ble_get_dev((uint32_t)sel, target_name, target_mac, &meta);
            net_ble_gatt_conn(target_mac);
            tx_cnt = 0;
            mode = 1;
            audio_tone(1250, 45);
        }
    } else {
        int conn = net_ble_gatt_info(gatt_info, sizeof(gatt_info));
        if (inp & INPUT_KEY1_LONG) {
            // Save discovered GATT summary to VFS
            int32_t fd = vfs_open("gatt.txt", VFS_MODE_APPEND);
            if (fd >= 0) {
                uint32_t ml = 0; while (target_mac[ml]) ml++;
                uint32_t gl = 0; while (gatt_info[gl]) gl++;
                vfs_write(fd, target_mac, ml);
                vfs_write(fd, " | ", 3);
                vfs_write(fd, gatt_info, gl);
                vfs_write(fd, "\n", 1);
                vfs_close(fd);
            }
            mode = 0;
            net_ble_scan_start();
            audio_tone(820, 40);
        } else if (inp & INPUT_KEY1_CLICK) {
            if (conn) send_selected_tx();
        }
        if (inp & INPUT_KEY2_CLICK) {
            tx_idx = (tx_idx + 1) % 5;
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "BLE GATT EXPLORER", COL_CYAN, COL_SLATE);
    if (mode == 0) {
        char ds[10] = "DEV:00";
        ds[4] = (char)('0' + (dev_cnt / 10));
        ds[5] = (char)('0' + (dev_cnt % 10));
        gfx_text(176, 4, ds, COL_GREEN, COL_SLATE);
    } else {
        char ts[10] = "TX:"; fmt_u(ts + 3, tx_cnt);
        gfx_text(176, 4, ts, COL_YELLOW, COL_SLATE);
    }

    if (mode == 0) {
        if (dev_cnt == 0) {
            gfx_text(28, 56, "Scanning BLE peripherals...", COL_YELLOW, COL_DARKBG);
        } else {
            int vis = 4, sc = (sel >= vis) ? (sel - vis + 1) : 0;
            for (int r = 0; r < vis && (sc + r) < dev_cnt; ++r) {
                int i = sc + r;
                char dn[20], dm[18]; uint32_t meta = 0;
                net_ble_get_dev((uint32_t)i, dn, dm, &meta);
                int8_t rssi = (int8_t)(meta & 0xFFu);
                int ar = rssi < 0 ? -rssi : rssi;
                int y = 20 + r * 24;
                uint16_t bg = (i == sel) ? rgb565(25, 80, 140) : COL_SLATE;
                gfx_round_rect(6, y, 228, 21, 3, bg);
                gfx_text(10, y + 2, dn[0] ? dn : "Unnamed BLE", i == sel ? COL_WHITE : COL_CYAN, bg);
                gfx_text(10, y + 11, dm, rgb565(175, 195, 210), bg);
                char rs[8] = "-00dB";
                rs[1] = (char)('0' + ((ar / 10) % 10));
                rs[2] = (char)('0' + (ar % 10));
                gfx_text(184, y + 6, rs, ar < 68 ? COL_GREEN : (ar < 82 ? COL_YELLOW : COL_ORANGE), bg);
            }
        }
    } else {
        gfx_round_rect(6, 20, 228, 28, 4, COL_SLATE);
        gfx_text(12, 23, target_name[0] ? target_name : "Target Peripheral", COL_WHITE, COL_SLATE);
        gfx_text(12, 35, target_mac, COL_CYAN, COL_SLATE);
        gfx_text(150, 35, "TX:", COL_YELLOW, COL_SLATE);
        gfx_text(170, 35, TX_LBL[tx_idx], COL_GREEN, COL_SLATE);

        gfx_round_rect(6, 52, 228, 60, 4, rgb565(14, 22, 32));
        gfx_text(12, 57, "GATT Services / RX:", COL_YELLOW, rgb565(14, 22, 32));
        // Two-line wrap of gatt_info (34 chars per line)
        char l1[36], l2[36];
        int k = 0; while (gatt_info[k] && k < 34) { l1[k] = gatt_info[k]; k++; } l1[k] = 0;
        int m = 0; while (gatt_info[k + m] && m < 34) { l2[m] = gatt_info[k + m]; m++; } l2[m] = 0;
        gfx_text(12, 72, l1, COL_GREEN, rgb565(14, 22, 32));
        if (l2[0]) gfx_text(12, 86, l2, COL_CYAN, rgb565(14, 22, 32));
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, mode ? "[A]Send [B]Payload Hold[A]Log&Back" : "[A]Conn Hold[A]Rescan [B]Next",
             COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
