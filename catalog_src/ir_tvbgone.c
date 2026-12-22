#include "../apps_demo/include/stickos_v1.h"

typedef struct {
    const char* brand;
    uint16_t    addr;
    uint16_t    cmd;
} tv_code_t;

// Curated NEC / Extended-NEC universal power-toggle database
static const tv_code_t CODES[] = {
    {"LG TV",        0x0004, 0x08},
    {"Samsung NEC",  0x0707, 0x02},
    {"Vizio TV",     0x0004, 0x08},
    {"Roku / TCL",   0xC7EA, 0x17},
    {"Hisense TV",   0xBF00, 0x0D},
    {"NEC Display",  0x1818, 0x08},
    {"Toshiba TV",   0x4040, 0x12},
    {"Insignia TV",  0x0586, 0x0F},
    {"BenQ Proj",    0x0000, 0x02},
    {"Epson Proj",   0x5583, 0x90},
    {"Sharp NEC",    0x0055, 0x16},
    {"Generic Set",  0x0000, 0x45},
};

#define NUM_CODES 12

static uint16_t* fb = 0;
static int       sweeping = 0;
static int       cur_idx = 0;
static uint32_t  last_tx_ms = 0;
static uint32_t  sent_total = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    sweeping = 0; cur_idx = 0; sent_total = 0; last_tx_ms = 0;
    sys_log("ir_tvbgone.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) {
        sweeping = !sweeping;
        if (sweeping) {
            cur_idx = 0;
            last_tx_ms = 0;
        }
    }
    if (inp & INPUT_KEY2_CLICK) {
        sweeping = 0;
        cur_idx = (cur_idx + 1) % NUM_CODES;
        ir_tx_nec(CODES[cur_idx].addr, CODES[cur_idx].cmd);
        sent_total++;
        audio_tone(1200, 30);
    }

    if (sweeping && (now - last_tx_ms) >= 340u) {
        last_tx_ms = now;
        ir_tx_nec(CODES[cur_idx].addr, CODES[cur_idx].cmd);
        sent_total++;
        audio_tone(900 + (uint32_t)cur_idx * 45u, 22);
        cur_idx++;
        if (cur_idx >= NUM_CODES) {
            cur_idx = 0;
            sweeping = 0;
            audio_tone(1760, 75);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, sweeping ? rgb565(140, 35, 25) : COL_SLATE);
    gfx_text(4, 4, "IR POWER SWEEPER", COL_CYAN, sweeping ? rgb565(140, 35, 25) : COL_SLATE);
    gfx_text(174, 4, sweeping ? "BLASTING" : "STANDBY ", sweeping ? COL_YELLOW : COL_GREEN,
             sweeping ? rgb565(140, 35, 25) : COL_SLATE);

    gfx_round_rect(12, 24, 216, 48, 6, COL_SLATE);
    gfx_text(22, 30, "TARGET BRAND:", rgb565(150, 175, 200), COL_SLATE);
    gfx_text_scaled(22, 44, CODES[cur_idx].brand, COL_YELLOW, COL_TRANSPARENT, 2);

    // Progress bar across library
    int pw = ((cur_idx + 1) * 216) / NUM_CODES;
    gfx_round_rect(12, 80, 216, 10, 4, COL_SLATE);
    gfx_round_rect(12, 80, pw, 10, 4, sweeping ? COL_ORANGE : COL_CYAN);

    char st[32] = "Blasts sent: ";
    fmt_u32(st + 13, sent_total);
    gfx_text(14, 98, st, COL_GREEN, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Sweep All  [B]Single  Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
