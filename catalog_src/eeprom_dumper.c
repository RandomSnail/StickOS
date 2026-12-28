#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       mode = 0;     // 0 = 25xx SPI Flash (CS2=G2), 1 = 24xx I2C EEPROM (0x50..0x57)
static uint32_t  page_off = 0; // 32-byte view window offset
static uint8_t   i2c_addr = 0x50;
static uint8_t   jedec[3] = {0, 0, 0};
static uint8_t   dump[32];
static uint8_t   save_buf[256];
static int       ok = 0;
static char      msg[38] = "[A]Dump 256B Hld[A]Page [B]Bus";

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static void set_msg(const char* s) {
    int i = 0; while (s[i] && i < 37) { msg[i] = s[i]; i++; } msg[i] = 0;
}

static void put_hex2(char* out, uint8_t v) {
    const char* H = "0123456789ABCDEF";
    out[0] = H[(v >> 4) & 0xF];
    out[1] = H[v & 0xF];
}

static const char* decode_mfr(uint8_t m) {
    if (m == 0xEF) return "Winbond";
    if (m == 0xC2) return "Macronix";
    if (m == 0xC8) return "GigaDev";
    if (m == 0x9D) return "ISSI";
    if (m == 0xBF) return "Microchip";
    if (m == 0x01) return "Cypress";
    if (m == 0x20) return "Micron";
    return "Generic";
}

static const char* decode_cap(uint8_t c) {
    if (c == 0x13) return "512K";
    if (c == 0x14) return "1MB";
    if (c == 0x15) return "2MB";
    if (c == 0x16) return "4MB";
    if (c == 0x17) return "8MB";
    if (c == 0x18) return "16MB";
    if (c == 0x19) return "32MB";
    return "?MB";
}

static void do_read(int save_256) {
    for (int i = 0; i < 32; ++i) dump[i] = 0;
    if (mode == 0) {
        ok = hw_spiflash_read(jedec, page_off, dump, 32);
        if (ok && save_256) {
            int sv = hw_spiflash_read(jedec, page_off, save_buf, 256);
            int32_t fd = vfs_open("spi_dump.bin", VFS_MODE_WRITE);
            if (fd >= 0 && sv) { vfs_write(fd, save_buf, 256); vfs_close(fd); }
            set_msg("Saved 256B -> spi_dump.bin!");
            audio_tone(1520, 40);
        } else {
            set_msg(ok ? "SPI 25xx OK! Hld[A]Next Page" : "No 25xx Flash on CS2=G2");
        }
    } else {
        ok = bus_i2c_read(i2c_addr, page_off & 0xFFu, dump, 32);
        if (ok && save_256) {
            int32_t fd = vfs_open("i2c_dump.bin", VFS_MODE_WRITE);
            if (fd >= 0) {
                for (int blk = 0; blk < 8; ++blk) {
                    bus_i2c_read(i2c_addr, (uint32_t)(blk * 32), save_buf + blk * 32, 32);
                }
                vfs_write(fd, save_buf, 256);
                vfs_close(fd);
            }
            set_msg("Saved 256B -> i2c_dump.bin!");
            audio_tone(1520, 40);
        } else {
            set_msg(ok ? "24xx EEPROM OK! Hld[A]Next Page" : "No 24xx EEPROM on Grove I2C");
        }
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    mode = 0; page_off = 0; i2c_addr = 0x50; ok = 0;
    do_read(0);
    sys_log("eeprom_dumper.wasm v2 initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        if (mode == 0) { mode = 1; i2c_addr = 0x50; page_off = 0; }
        else if (i2c_addr < 0x53) { i2c_addr++; page_off = 0; }
        else { mode = 0; page_off = 0; }
        audio_tone(920, 18);
        do_read(0);
    }
    if (inp & INPUT_KEY1_LONG) {
        page_off = (page_off + 32u) & (mode == 0 ? 0x0FFFu : 0x00FFu);
        audio_tone(1120, 18);
        do_read(0);
    } else if (inp & INPUT_KEY1_CLICK) {
        do_read(1);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, mode == 0 ? "SPI 25xx DUMPER" : "I2C 24xx DUMPER", COL_CYAN, COL_SLATE);

    char abuf[12];
    if (mode == 0) {
        put_str(abuf, "CS2:G2");
    } else {
        abuf[0] = '0'; abuf[1] = 'x';
        put_hex2(abuf + 2, i2c_addr);
        abuf[4] = 0;
    }
    gfx_text(182, 4, abuf, COL_YELLOW, COL_SLATE);

    if (ok) {
        char info[40];
        if (mode == 0) {
            char* ip = put_str(info, decode_mfr(jedec[0]));
            *ip++ = ' ';
            ip = put_str(ip, decode_cap(jedec[2]));
            ip = put_str(ip, " ID:");
            put_hex2(ip, jedec[0]); ip += 2;
            put_hex2(ip, jedec[1]); ip += 2;
            put_hex2(ip, jedec[2]); ip += 2;
            *ip = 0;
        } else {
            char* ip = put_str(info, "24xx @");
            ip = put_str(ip, abuf);
            ip = put_str(ip, " OFF:0x");
            put_hex2(ip, (uint8_t)page_off); ip[2] = 0;
        }
        gfx_text(6, 19, info, COL_GREEN, COL_DARKBG);

        // Hex + ASCII table (4 rows x 8 bytes)
        gfx_round_rect(4, 31, 232, 68, 4, COL_BLACK);
        for (int row = 0; row < 4; ++row) {
            uint32_t addr = page_off + (uint32_t)(row * 8);
            char line[40];
            put_hex2(line, (uint8_t)((addr >> 8) & 0xFF));
            put_hex2(line + 2, (uint8_t)(addr & 0xFF));
            line[4] = ':';
            int k = 5;
            for (int c = 0; c < 8; ++c) {
                put_hex2(line + k, dump[row * 8 + c]);
                k += 2;
                if (c == 3) line[k++] = ' ';
            }
            line[k++] = ' ';
            for (int c = 0; c < 8; ++c) {
                uint8_t b = dump[row * 8 + c];
                line[k++] = (b >= 32 && b <= 126) ? (char)b : '.';
            }
            line[k] = 0;
            gfx_text(7, 36 + row * 15, line, (row & 1) ? COL_WHITE : COL_CYAN, COL_BLACK);
        }
    } else {
        gfx_round_rect(8, 24, 224, 72, 5, COL_SLATE);
        gfx_text(16, 33, mode == 0 ? "NO 25xx SPI FLASH ON CS2" : "NO 24xx EEPROM DETECTED", COL_ORANGE, COL_SLATE);
        gfx_text(16, 51, mode == 0 ? "MOSI=G4 SCK=G5 MISO=G6 CS2=G2" : "Grove Port.A SDA=G9 SCL=G10", COL_WHITE, COL_SLATE);
        gfx_text(16, 69, "[B] Cycles SPI / I2C 0x50-53", COL_YELLOW, COL_SLATE);
    }

    gfx_text(6, 105, msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Save256 Hld[A]Pg [B]Bus Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
