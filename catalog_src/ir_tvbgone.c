#include "../apps_demo/include/stickos_v1.h"

typedef struct {
    const char* brand;
    uint16_t    addr;
    uint16_t    cmd;
} tv_code_t;

// Expanded 24-brand NEC / Extended-NEC universal power-toggle database
static const tv_code_t CODES[] = {
    {"LG TV",        0x0004, 0x08},
    {"Samsung TV",   0x0707, 0x02},
    {"Sony NEC",     0x0001, 0x15},
    {"Vizio TV",     0x0004, 0x08},
    {"TCL / Roku",   0xC7EA, 0x17},
    {"Hisense TV",   0xBF00, 0x0D},
    {"Toshiba TV",   0x0040, 0x12},
    {"Toshiba Alt",  0x4040, 0x12},
    {"Panasonic",    0x0002, 0x3D},
    {"Philips TV",   0x0000, 0x0C},
    {"Sharp TV",     0x0001, 0x16},
    {"Sharp Alt",    0x0055, 0x16},
    {"Insignia TV",  0x61A0, 0xF0},
    {"Insignia Alt", 0x0586, 0x0F},
    {"JVC TV",       0x0003, 0x17},
    {"Hitachi TV",   0x0050, 0x17},
    {"Sanyo TV",     0x0038, 0x12},
    {"NEC Display",  0x1818, 0x08},
    {"Epson Proj",   0x5583, 0x90},
    {"BenQ Proj",    0x000C, 0x02},
    {"Optoma Proj",  0x32CD, 0x02},
    {"Pioneer AVR",  0x00A5, 0x1C},
    {"Yamaha AVR",   0x007A, 0x1F},
    {"Generic NEC",  0x0000, 0x45}
};

#define NUM_CODES 24

static uint16_t* fb = 0;
static int       sweeping = 0;
static int       speed_mode = 1; // 0=FAST 180ms, 1=STD 320ms, 2=STEALTH (silent 240ms)
static int       cur_idx = 0;
static uint32_t  last_tx_ms = 0;
static uint32_t  sent_total = 0;

static const uint32_t STEP_MS[3]  = { 180u, 320u, 240u };
static const char*    SPD_LBL[3]  = { "FAST  ", "STD   ", "SILENT" };

static char* put_str(char* p, const char* s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static char* put_u32(char* p, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) *p++ = t[n - 1 - i];
    *p = 0;
    return p;
}

static char* put_hex(char* p, uint32_t v, int digits) {
    const char* H = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; --i) *p++ = H[(v >> (i * 4)) & 0xFu];
    *p = 0;
    return p;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    sweeping = 0; speed_mode = 1; cur_idx = 0; sent_total = 0; last_tx_ms = 0;
    sys_log("ir_tvbgone.wasm v2 initialized (24 brands)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) {
        sweeping = !sweeping;
        if (sweeping) { cur_idx = 0; last_tx_ms = 0; }
        if (speed_mode != 2) audio_tone(sweeping ? 1200 : 520, 28);
    }
    if (inp & INPUT_KEY1_LONG) {
        speed_mode = (speed_mode + 1) % 3;
        if (speed_mode != 2) audio_tone(950 + (uint32_t)speed_mode * 200u, 22);
    }
    if (inp & INPUT_KEY2_CLICK) {
        sweeping = 0;
        cur_idx = (cur_idx + 1) % NUM_CODES;
        ir_tx_nec(CODES[cur_idx].addr, CODES[cur_idx].cmd);
        sent_total++;
        if (speed_mode != 2) audio_tone(1220, 24);
    }

    if (sweeping && (now - last_tx_ms) >= STEP_MS[speed_mode]) {
        last_tx_ms = now;
        ir_tx_nec(CODES[cur_idx].addr, CODES[cur_idx].cmd);
        sent_total++;
        if (speed_mode != 2) audio_tone(820 + (uint32_t)cur_idx * 35u, 18);
        cur_idx++;
        if (cur_idx >= NUM_CODES) {
            cur_idx = 0;
            sweeping = 0;
            if (speed_mode != 2) audio_tone(1760, 70);
        }
    }

    uint16_t hbg = sweeping ? rgb565(148, 32, 24) : COL_SLATE;
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, hbg);
    gfx_text(4, 4, "IR TV-B-GONE (24)", COL_CYAN, hbg);
    gfx_text(130, 4, SPD_LBL[speed_mode], COL_YELLOW, hbg);
    gfx_text(178, 4, sweeping ? "BLASTING" : "STANDBY ", sweeping ? COL_ORANGE : COL_GREEN, hbg);

    gfx_round_rect(10, 22, 220, 50, 6, COL_SLATE);
    char lbl[24];
    put_str(put_u32(put_str(lbl, "TARGET "), (uint32_t)(cur_idx + 1)), "/24:");
    gfx_text(18, 27, lbl, rgb565(150, 175, 200), COL_SLATE);

    char hxs[16];
    char* hp = put_str(hxs, "0x");
    hp = put_hex(hp, CODES[cur_idx].addr, 4);
    *hp++ = ':';
    put_hex(hp, CODES[cur_idx].cmd, 2);
    gfx_text(158, 27, hxs, COL_CYAN, COL_SLATE);

    gfx_text_scaled(18, 42, CODES[cur_idx].brand, COL_YELLOW, COL_TRANSPARENT, 2);

    // Progress bar across 24-brand library
    int pw = ((cur_idx + 1) * 220) / NUM_CODES;
    gfx_round_rect(10, 78, 220, 12, 4, COL_SLATE);
    gfx_round_rect(10, 78, pw, 12, 4, sweeping ? COL_ORANGE : COL_CYAN);

    // Remaining time estimate + total blasts
    uint32_t rem_ms = sweeping ? ((uint32_t)(NUM_CODES - cur_idx) * STEP_MS[speed_mode]) : 0u;
    char st[38];
    char* sp = put_str(st, "Blasts: ");
    sp = put_u32(sp, sent_total);
    if (sweeping) {
        sp = put_str(sp, "   ETA: ");
        sp = put_u32(sp, (rem_ms + 999u) / 1000u);
        put_str(sp, "s");
    } else {
        put_str(sp, "   [A]Sweep All");
    }
    gfx_text(12, 98, st, COL_GREEN, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Sweep Hld[A]Spd [B]Step Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
