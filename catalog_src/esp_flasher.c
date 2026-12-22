#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int opened = 0, sync_ok = 0;
static uint32_t rx_bytes = 0, bin_size = 0;
static char lines[4][34];
static char status_msg[34] = "Hat2 G43/G44 115200 Ready";

static void set_s(char* d, const char* s, int m) {
    int i = 0; while (s[i] && i < m - 1) { d[i] = s[i]; i++; } d[i] = 0;
}

static void push_line(const char* s) {
    for (int i = 0; i < 3; ++i) set_s(lines[i], lines[i + 1], 34);
    set_s(lines[3], s, 34);
}

static void send_esp_rom_sync(void) {
    // Official Espressif SLIP-framed ROM Bootloader SYNC (cmd=0x08, 36-byte payload 0x07 0x07 0x12 0x20 + 32x 0x55)
    uint8_t pkt[46];
    pkt[0] = 0xC0; // SLIP END
    pkt[1] = 0x00; // Dir: request
    pkt[2] = 0x08; // Cmd: SYNC
    pkt[3] = 36; pkt[4] = 0; // Len = 36
    pkt[5] = 0; pkt[6] = 0; pkt[7] = 0; pkt[8] = 0; // Checksum
    pkt[9] = 0x07; pkt[10] = 0x07; pkt[11] = 0x12; pkt[12] = 0x20;
    for (int i = 0; i < 32; ++i) pkt[13 + i] = 0x55;
    pkt[45] = 0xC0; // SLIP END
    hw_uart_write(pkt, 46);
    set_s(status_msg, "Sent ESP32 ROM SYNC (0x08)...", 34);
    push_line(">> SLIP SYNC (0x08) 46B");
}

static void check_sd_firmware(void) {
    int fd = vfs_open("firmware.bin", 0);
    if (fd >= 0) {
        uint8_t hdr[4];
        int n = vfs_read(fd, hdr, 4);
        vfs_close(fd);
        if (n >= 1 && hdr[0] == 0xE9) {
            bin_size = 1;
            set_s(status_msg, "Valid 0xE9 firmware.bin found!", 34);
            push_line("Found valid ESP32 .bin (0xE9)");
        } else {
            set_s(status_msg, "firmware.bin invalid header", 34);
        }
    } else {
        set_s(status_msg, "Put firmware.bin in /data/", 34);
        push_line("No firmware.bin staged yet");
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    opened = hw_uart_open(115200);
    sync_ok = 0; rx_bytes = 0; bin_size = 0;
    for (int i = 0; i < 4; ++i) lines[i][0] = 0;
    push_line("ESP32 Field Monitor & Flasher");
    push_line("Wire TX=G43 RX=G44 GND=GND");
    check_sd_firmware();
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) {
        send_esp_rom_sync();
        audio_tone(1200, 40);
    }
    if (inp & INPUT_KEY2_CLICK) {
        check_sd_firmware();
        audio_tone(900, 40);
    }

    uint8_t buf[64];
    int32_t n = hw_uart_read(buf, 63);
    if (n > 0) {
        rx_bytes += (uint32_t)n;
        // Detect SLIP response 0xC0 0x01 0x08 (SYNC ACK!)
        for (int i = 0; i < n - 2; ++i) {
            if (buf[i] == 0xC0 && buf[i + 1] == 0x01 && buf[i + 2] == 0x08) {
                sync_ok = 1;
                set_s(status_msg, "TARGET ESP32 ROM SYNC OK!", 34);
                audio_tone(1600, 70);
            }
        }
        char row[34]; int k = 0;
        for (int i = 0; i < n && k < 32; ++i) {
            if (buf[i] >= 32 && buf[i] < 127) row[k++] = (char)buf[i];
        }
        if (k > 0) { row[k] = 0; push_line(row); }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "ESP32 FIELD FLASHER", COL_CYAN, COL_SLATE);
    gfx_text(176, 4, sync_ok ? "SYNCED" : "115200", sync_ok ? COL_GREEN : COL_YELLOW, COL_SLATE);

    gfx_round_rect(6, 20, 228, 76, 4, rgb565(10, 16, 24));
    for (int i = 0; i < 4; ++i) {
        gfx_text(10, 26 + i * 17, lines[i], i == 3 ? COL_GREEN : COL_WHITE, rgb565(10, 16, 24));
    }

    gfx_text(6, 102, status_msg, sync_ok ? COL_GREEN : COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]ROM Sync [B]CheckBin Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
