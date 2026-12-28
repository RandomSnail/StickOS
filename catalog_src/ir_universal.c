#include "../apps_demo/include/stickos_v1.h"

typedef struct {
    const char* brand;
    uint16_t addr;
    uint16_t cmd[6]; // PWR, VOL+, VOL-, MUTE, CH+, INPUT
} tv_brand_t;

#define NUM_BRANDS 24
static const tv_brand_t BRANDS[NUM_BRANDS] = {
    {"LG TV",        0x0004, {0x08, 0x02, 0x03, 0x09, 0x00, 0x0B}},
    {"Samsung TV",   0x0707, {0x02, 0x07, 0x0B, 0x0F, 0x12, 0x01}},
    {"Sony TV",      0x0001, {0x15, 0x12, 0x13, 0x14, 0x10, 0x25}},
    {"Vizio TV",     0x0004, {0x08, 0x02, 0x03, 0x09, 0x00, 0x98}},
    {"TCL / Roku",   0xC7EA, {0x17, 0x0F, 0x10, 0x20, 0x03, 0x06}},
    {"Hisense TV",   0xBF00, {0x0D, 0x44, 0x43, 0x0E, 0x4A, 0x12}},
    {"Toshiba TV",   0x0040, {0x12, 0x1A, 0x1E, 0x10, 0x1B, 0x0F}},
    {"Panasonic",    0x0002, {0x3D, 0x20, 0x21, 0x32, 0x34, 0x05}},
    {"Philips TV",   0x0000, {0x0C, 0x10, 0x11, 0x0D, 0x20, 0x38}},
    {"Sharp TV",     0x0001, {0x16, 0x14, 0x15, 0x17, 0x11, 0x13}},
    {"Insignia TV",  0x61A0, {0xF0, 0x30, 0xB0, 0x70, 0x50, 0x28}},
    {"JVC TV",       0x0003, {0x17, 0x1E, 0x1F, 0x1C, 0x19, 0x13}},
    {"Hitachi TV",   0x0050, {0x17, 0x12, 0x15, 0x10, 0x18, 0x14}},
    {"Sanyo TV",     0x0038, {0x12, 0x0E, 0x0F, 0x17, 0x0A, 0x19}},
    {"Pioneer AVR",  0x00A5, {0x1C, 0x0A, 0x0B, 0x12, 0x10, 0x19}},
    {"Denon AVR",    0x0002, {0x01, 0xF1, 0xF2, 0xF0, 0xC1, 0xC3}},
    {"Yamaha AVR",   0x007A, {0x1F, 0x1A, 0x1B, 0x1C, 0x10, 0x14}},
    {"Apple TV",     0x87EE, {0x04, 0x0B, 0x0D, 0x05, 0x07, 0x02}},
    {"Epson Proj",   0x5583, {0x90, 0x95, 0x96, 0x92, 0x93, 0x94}},
    {"BenQ Proj",    0x000C, {0x02, 0x82, 0x83, 0x06, 0x04, 0x05}},
    {"Optoma Proj",  0x32CD, {0x02, 0x0E, 0x0F, 0x0A, 0x04, 0x06}},
    {"Vizio Bar",    0x0004, {0x08, 0x02, 0x03, 0x09, 0x11, 0x1A}},
    {"NEC Display",  0x1818, {0x08, 0x02, 0x03, 0x09, 0x00, 0x0B}},
    {"Generic NEC",  0x0000, {0x45, 0x46, 0x15, 0x47, 0x44, 0x40}}
};

static const char* BTN_NAMES[6] = {"POWER", "VOL +", "VOL -", "MUTE ", "CH + ", "INPUT"};

static uint16_t* fb = 0;
static int brand_idx = 0, btn_idx = 0;
static uint32_t tx_cnt = 0, flash_until = 0;

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char* put_u(char* p, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { *p++ = '0'; *p = 0; return p; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    while (k--) *p++ = t[k];
    *p = 0;
    return p;
}

static char* put_hex(char* p, uint32_t v, int digits) {
    const char* H = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; --i) *p++ = H[(v >> (i * 4)) & 0xFu];
    *p = 0;
    return p;
}

static void save_brand(void) {
    int32_t fd = vfs_open("brand.bin", VFS_MODE_WRITE);
    if (fd >= 0) {
        uint8_t b = (uint8_t)brand_idx;
        vfs_write(fd, &b, 1);
        vfs_close(fd);
    }
}

static void load_brand(void) {
    int32_t fd = vfs_open("brand.bin", VFS_MODE_READ);
    if (fd >= 0) {
        uint8_t b = 0;
        if (vfs_read(fd, &b, 1) == 1 && b < NUM_BRANDS) brand_idx = (int)b;
        vfs_close(fd);
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    brand_idx = 0; btn_idx = 0; tx_cnt = 0; flash_until = 0;
    load_brand();
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        brand_idx = (brand_idx + 1) % NUM_BRANDS;
        save_brand();
        audio_tone(950, 22);
    } else if (inp & INPUT_KEY2_CLICK) {
        btn_idx = (btn_idx + 1) % 6;
        audio_tone(780, 14);
    } else if (inp & INPUT_KEY1_CLICK) {
        const tv_brand_t* b = &BRANDS[brand_idx];
        ir_tx_nec(b->addr, b->cmd[btn_idx]);
        tx_cnt++;
        flash_until = now + 260u;
        audio_tone(1280, 38);
    }

    const tv_brand_t* cur = &BRANDS[brand_idx];
    int tx_now = (now < flash_until);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "IR UNIVERSAL (24)", COL_CYAN, COL_SLATE);
    char idx_s[12];
    put_str(put_u(idx_s, (uint32_t)(brand_idx + 1)), "/24");
    gfx_text(192, 4, idx_s, COL_YELLOW, COL_SLATE);

    // Brand card + live NEC hex code
    uint16_t bbg = tx_now ? rgb565(170, 38, 28) : rgb565(18, 56, 98);
    gfx_round_rect(6, 19, 228, 30, 5, bbg);
    gfx_text_scaled(12, 26, cur->brand, COL_WHITE, COL_TRANSPARENT, 2);
    if (tx_now) {
        gfx_text(178, 28, "TX IR!", COL_YELLOW, bbg);
    } else {
        char hx[14];
        char* hp = put_str(hx, "0x");
        hp = put_hex(hp, cur->addr, 4);
        *hp++ = ':';
        put_hex(hp, cur->cmd[btn_idx], 2);
        gfx_text(174, 30, hx, COL_CYAN, bbg);
    }

    // 3x2 Action key grid
    for (int i = 0; i < 6; ++i) {
        int col = i % 3, row = i / 3;
        int x = 6 + col * 77;
        int y = 53 + row * 24;
        int sel = (i == btn_idx);
        uint16_t bg = sel ? (tx_now ? COL_ORANGE : rgb565(185, 42, 42)) : COL_SLATE;
        gfx_round_rect(x, y, 73, 21, 4, bg);
        gfx_text(x + 18, y + 7, BTN_NAMES[i], sel ? COL_WHITE : COL_CYAN, bg);
    }

    // Status line
    char sb[38];
    char* sp = put_str(sb, "NEC A=");
    sp = put_hex(sp, cur->addr, 4);
    sp = put_str(sp, " C=");
    sp = put_hex(sp, cur->cmd[btn_idx], 2);
    sp = put_str(sp, "  TX:");
    put_u(sp, tx_cnt);
    gfx_text(8, 105, sb, COL_GREEN, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Send Hld[A]Brand [B]Key Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
