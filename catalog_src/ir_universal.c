#include "../apps_demo/include/stickos_v1.h"

typedef struct {
    const char* brand;
    uint16_t addr;
    uint16_t pwr;
    uint16_t vol_up;
    uint16_t vol_dn;
    uint16_t mute;
} tv_brand_t;

// 22 curated TV / Projector / Audio brand NEC command maps
static const tv_brand_t BRANDS[22] = {
    {"LG TV",        0x0004, 0x08, 0x02, 0x03, 0x09},
    {"Samsung TV",   0x0707, 0x02, 0x07, 0x0B, 0x0F},
    {"Sony TV",      0x0001, 0x15, 0x12, 0x13, 0x14},
    {"Vizio TV",     0x0004, 0x08, 0x02, 0x03, 0x09},
    {"TCL / Roku",   0xC7EA, 0x17, 0x0F, 0x10, 0x20},
    {"Hisense TV",   0xBF00, 0x0D, 0x44, 0x43, 0x0E},
    {"Toshiba TV",   0x0040, 0x12, 0x1A, 0x1E, 0x10},
    {"Panasonic",    0x0002, 0x3D, 0x20, 0x21, 0x32},
    {"Philips TV",   0x0000, 0x0C, 0x10, 0x11, 0x0D},
    {"Sharp TV",     0x0001, 0x16, 0x14, 0x15, 0x17},
    {"Insignia TV",  0x61A0, 0xF0, 0x30, 0xB0, 0x70},
    {"JVC TV",       0x0003, 0x17, 0x1E, 0x1F, 0x1C},
    {"Hitachi TV",   0x0050, 0x17, 0x12, 0x15, 0x10},
    {"Sanyo TV",     0x0038, 0x12, 0x0E, 0x0F, 0x17},
    {"Pioneer AVR",  0x00A5, 0x1C, 0x0A, 0x0B, 0x12},
    {"Denon AVR",    0x0002, 0x01, 0xF1, 0xF2, 0xF0},
    {"Yamaha AVR",   0x007A, 0x1F, 0x1A, 0x1B, 0x1C},
    {"Apple TV",     0x87EE, 0x04, 0x0B, 0x0D, 0x05},
    {"Epson Proj",   0x5583, 0x90, 0x95, 0x96, 0x92},
    {"BenQ Proj",    0x000C, 0x02, 0x82, 0x83, 0x06},
    {"Optoma Proj",  0x32CD, 0x02, 0x0E, 0x0F, 0x0A},
    {"Generic NEC",  0x0000, 0x45, 0x46, 0x15, 0x47}
};

static const char* BTN_NAMES[4] = {"POWER", "VOL +", "VOL -", "MUTE "};
static uint16_t* fb = 0;
static int brand_idx = 0, btn_idx = 0;
static uint32_t tx_cnt = 0;
static char last_tx[32] = "Ready (Hold[A] Brand, [B] Key)";

static void set_s(char* d, const char* s, int m) {
    int i = 0; while (s[i] && i < m - 1) { d[i] = s[i]; i++; } d[i] = 0;
}

static void fmt_u(char* o, int v) {
    if (v >= 10) { o[0]=(char)('0'+(v/10)%10); o[1]=(char)('0'+v%10); o[2]=0; }
    else { o[0]=(char)('0'+v); o[1]=0; }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    brand_idx = 0; btn_idx = 0; tx_cnt = 0;
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        brand_idx = (brand_idx + 1) % 22;
        audio_tone(950, 30);
    } else if (inp & INPUT_KEY2_CLICK) {
        btn_idx = (btn_idx + 1) & 3;
    } else if (inp & INPUT_KEY1_CLICK) {
        const tv_brand_t* b = &BRANDS[brand_idx];
        uint16_t cmd = (btn_idx == 0) ? b->pwr : ((btn_idx == 1) ? b->vol_up : ((btn_idx == 2) ? b->vol_dn : b->mute));
        ir_tx_nec(b->addr, cmd);
        tx_cnt++;
        audio_tone(1250, 45);
        set_s(last_tx, b->brand, 32);
    }

    const tv_brand_t* cur = &BRANDS[brand_idx];
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "IR UNIVERSAL (22)", COL_CYAN, COL_SLATE);
    char idx_s[8]; fmt_u(idx_s, brand_idx + 1);
    gfx_text(184, 4, idx_s, COL_YELLOW, COL_SLATE);
    gfx_text(200, 4, "/22", COL_WHITE, COL_SLATE);

    // Brand card
    gfx_round_rect(6, 20, 228, 30, 5, rgb565(20, 62, 108));
    gfx_text_scaled(14, 27, cur->brand, COL_WHITE, rgb565(20, 62, 108), 2);

    // 4 Action buttons
    for (int i = 0; i < 4; ++i) {
        int x = 6 + i * 58;
        uint16_t bg = (i == btn_idx) ? rgb565(190, 42, 42) : COL_SLATE;
        gfx_round_rect(x, 56, 54, 34, 4, bg);
        gfx_text(x + 8, 69, BTN_NAMES[i], i == btn_idx ? COL_WHITE : COL_CYAN, bg);
    }

    gfx_text(8, 98, "Last TX:", COL_CYAN, COL_DARKBG);
    gfx_text(64, 98, last_tx, COL_GREEN, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Send Hld[A]Brand [B]Key Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
