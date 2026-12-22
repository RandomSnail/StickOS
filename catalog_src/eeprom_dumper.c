#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       mode = 0; // 0 = 25xx SPI Flash (CS2=G2), 1 = 24xx I2C EEPROM (0x50)
static uint8_t   jedec[3] = {0, 0, 0};
static uint8_t   dump[32];
static int       ok = 0;
static char      msg[38] = "[A]Read & Save .bin  [B]SPI/I2C";

static void set_msg(const char* s) {
    int i = 0; while (s[i] && i < 37) { msg[i] = s[i]; i++; } msg[i] = 0;
}

static void put_hex2(char* out, uint8_t v) {
    const char* H = "0123456789ABCDEF";
    out[0] = H[(v >> 4) & 0xF];
    out[1] = H[v & 0xF];
}

static void do_read(int save) {
    for (int i = 0; i < 32; ++i) dump[i] = 0;
    if (mode == 0) {
        ok = hw_spiflash_read(jedec, 0x000000, dump, 32);
        set_msg(ok ? (save ? "Saved spi_dump.bin!" : "SPI 25xx Detected!") : "No 25xx Flash on CS2=G2");
    } else {
        ok = bus_i2c_read(0x50, 0x00, dump, 32);
        set_msg(ok ? (save ? "Saved i2c_dump.bin!" : "24xx EEPROM @0x50 OK!") : "No 24xx EEPROM @0x50");
    }
    if (ok && save) {
        int32_t fd = vfs_open(mode == 0 ? "spi_dump.bin" : "i2c_dump.bin", VFS_MODE_WRITE);
        if (fd >= 0) { vfs_write(fd, dump, 32); vfs_close(fd); }
        audio_tone(1500, 40);
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; ok = 0;
    do_read(0);
    sys_log("eeprom_dumper.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) { mode = 1 - mode; do_read(0); }
    if (inp & INPUT_KEY1_CLICK) do_read(1);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, mode == 0 ? "SPI 25xx DUMPER" : "I2C 24xx DUMPER", COL_CYAN, COL_SLATE);
    gfx_text(172, 4, mode == 0 ? "CS2=G2" : "0x50  ", COL_YELLOW, COL_SLATE);

    if (ok) {
        if (mode == 0) {
            char js[24] = "JEDEC: 00 00 00";
            put_hex2(js + 7, jedec[0]);
            put_hex2(js + 10, jedec[1]);
            put_hex2(js + 13, jedec[2]);
            gfx_text(8, 20, js, COL_GREEN, COL_DARKBG);
        } else {
            gfx_text(8, 20, "I2C EEPROM 0x50 (0x00..0x1F)", COL_GREEN, COL_DARKBG);
        }
        gfx_round_rect(6, 33, 228, 66, 4, COL_BLACK);
        for (int row = 0; row < 4; ++row) {
            char line[34];
            put_hex2(line, (uint8_t)(row * 8));
            line[2] = ':'; line[3] = ' ';
            int k = 4;
            for (int c = 0; c < 8; ++c) {
                put_hex2(line + k, dump[row * 8 + c]);
                k += 2;
                line[k++] = ' ';
            }
            line[k] = 0;
            gfx_text(10, 38 + row * 14, line, COL_CYAN, COL_BLACK);
        }
    } else {
        gfx_round_rect(10, 26, 220, 68, 5, COL_SLATE);
        gfx_text(18, 36, mode == 0 ? "NO 25xx SPI FLASH ON CS2" : "NO 24xx EEPROM ON GROVE", COL_ORANGE, COL_SLATE);
        gfx_text(18, 54, mode == 0 ? "MOSI=G4 SCK=G5 MISO=G6 CS2=G2" : "Grove Port.A SDA=G9 SCL=G10", COL_WHITE, COL_SLATE);
        gfx_text(18, 72, "Press [B] to switch SPI/I2C", COL_YELLOW, COL_SLATE);
    }

    gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Read+Save [B]SPI/I2C Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
