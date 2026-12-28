#include "../apps_demo/include/stickos_v1.h"

// Programmer's 8-Bit Bitwise ALU & Hex/Dec/Int8/Oct/ASCII Calculator
// Mode 0: Interactive Bit Flipper (b7..b0)
// Mode 1: Dual-Register Bitwise ALU (Reg A op Reg B -> Reg A)
static uint16_t* fb = 0;
static uint8_t   reg_a = 0x5A;
static uint8_t   reg_b = 0x0F;
static int       bit_cur = 7;
static int       mode = 0;   // 0=BIT EDIT, 1=ALU OPS
static int       op_idx = 0; // 0..9

static const char* OP_NAMES[10] = {
    "A + B ", "A - B ", "A & B ", "A | B ", "A ^ B ",
    "A << 1", "A >> 1", "~A NOT", "SWAP  ", "A -> B"
};

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void fmt_i8(char* out, int8_t v) {
    int p = 0;
    if (v < 0) { out[p++] = '-'; fmt_u32(out + p, (uint32_t)(-(int)v)); }
    else       { out[p++] = '+'; fmt_u32(out + p, (uint32_t)v); }
}

static void fmt_hex(char* out, uint8_t v) {
    const char* H = "0123456789ABCDEF";
    out[0] = '0'; out[1] = 'x';
    out[2] = H[(v >> 4) & 0xF]; out[3] = H[v & 0xF]; out[4] = 0;
}

static void fmt_oct(char* out, uint8_t v) {
    out[0] = '0';
    out[1] = (char)('0' + ((v >> 6) & 7));
    out[2] = (char)('0' + ((v >> 3) & 7));
    out[3] = (char)('0' + (v & 7));
    out[4] = 0;
}

static void save_regs(void) {
    uint8_t d[2] = {reg_a, reg_b};
    int32_t fd = vfs_open("regs.bin", VFS_MODE_WRITE);
    if (fd >= 0) { vfs_write(fd, d, 2); vfs_close(fd); }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    reg_a = 0x5A; reg_b = 0x0F; bit_cur = 7; mode = 0; op_idx = 0;
    int32_t fd = vfs_open("regs.bin", VFS_MODE_READ);
    if (fd >= 0) {
        uint8_t d[2];
        if (vfs_read(fd, d, 2) == 2) { reg_a = d[0]; reg_b = d[1]; }
        vfs_close(fd);
    }
    sys_log("hex_calc.wasm initialized (8-bit Bitwise ALU)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        mode = 1 - mode;
        audio_tone(mode ? 1320 : 920, 35);
    } else if (mode == 0) {
        if (inp & INPUT_KEY2_CLICK) bit_cur = (bit_cur + 7) & 7;
        if (inp & INPUT_KEY1_CLICK) {
            reg_a ^= (uint8_t)(1u << bit_cur);
            save_regs();
            audio_tone((reg_a & (1u << bit_cur)) ? 1400 : 880, 20);
        }
    } else {
        if (inp & INPUT_KEY2_CLICK) op_idx = (op_idx + 1) % 10;
        if (inp & INPUT_KEY1_CLICK) {
            if (op_idx == 0)      reg_a = (uint8_t)(reg_a + reg_b);
            else if (op_idx == 1) reg_a = (uint8_t)(reg_a - reg_b);
            else if (op_idx == 2) reg_a = (uint8_t)(reg_a & reg_b);
            else if (op_idx == 3) reg_a = (uint8_t)(reg_a | reg_b);
            else if (op_idx == 4) reg_a = (uint8_t)(reg_a ^ reg_b);
            else if (op_idx == 5) reg_a = (uint8_t)(reg_a << 1);
            else if (op_idx == 6) reg_a = (uint8_t)(reg_a >> 1);
            else if (op_idx == 7) reg_a = (uint8_t)(~reg_a);
            else if (op_idx == 8) { uint8_t t = reg_a; reg_a = reg_b; reg_b = t; }
            else                  reg_b = reg_a;
            save_regs();
            audio_tone(1500, 30);
        }
    }

    char hex_a[6], hex_b[6], dec_s[10], i8_s[10], oct_s[6];
    fmt_hex(hex_a, reg_a); fmt_hex(hex_b, reg_b);
    fmt_u32(dec_s, reg_a); fmt_i8(i8_s, (int8_t)reg_a); fmt_oct(oct_s, reg_a);
    int pop = 0; for (int i = 0; i < 8; ++i) pop += (reg_a >> i) & 1;

    char asc_s[8] = "ASC:'.'";
    asc_s[5] = (reg_a >= 0x20 && reg_a <= 0x7E) ? (char)reg_a : '.';

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, mode ? "HEX ALU [OPS]" : "HEX ALU [BITS]", mode ? COL_ORANGE : COL_CYAN, COL_SLATE);
    gfx_text(114, 4, asc_s, COL_YELLOW, COL_SLATE);
    char btag[10] = "B:0x00";
    btag[2] = hex_b[0]; btag[3] = hex_b[1]; btag[4] = hex_b[2]; btag[5] = hex_b[3];
    gfx_text(192, 4, btag, COL_GREEN, COL_SLATE);

    // Top readouts: HEX + U8/I8/OCT/POP
    gfx_round_rect(6, 20, 102, 40, 6, COL_SLATE);
    gfx_text_scaled(12, 29, hex_a, COL_YELLOW, COL_TRANSPARENT, 3);

    gfx_round_rect(114, 20, 120, 40, 6, COL_SLATE);
    gfx_text(120, 24, "U8:", rgb565(150, 175, 200), COL_SLATE); gfx_text(140, 24, dec_s, COL_GREEN, COL_SLATE);
    gfx_text(174, 24, "I8:", rgb565(150, 175, 200), COL_SLATE); gfx_text(194, 24, i8_s, COL_CYAN, COL_SLATE);
    gfx_text(120, 42, "OCT:", rgb565(150, 175, 200), COL_SLATE); gfx_text(146, 42, oct_s, COL_WHITE, COL_SLATE);
    char ps[8] = "POP:0"; ps[4] = (char)('0' + pop);
    gfx_text(188, 42, ps, COL_MAGENTA, COL_SLATE);

    if (mode == 0) {
        // 8 interactive bit tiles (b7..b0)
        for (int i = 0; i < 8; ++i) {
            int b = 7 - i, on = (reg_a >> b) & 1, sel = (b == bit_cur);
            int x = 8 + i * 28;
            uint16_t bg = sel ? rgb565(30, 90, 160) : (on ? rgb565(20, 85, 50) : COL_SLATE);
            gfx_round_rect(x, 66, 25, 36, 4, bg);
            char bl[3] = {'b', (char)('0' + b), 0};
            gfx_text(x + 6, 70, bl, sel ? COL_YELLOW : rgb565(160, 180, 200), bg);
            char dv[2] = {on ? '1' : '0', 0};
            gfx_text_scaled(x + 7, 81, dv, on ? COL_WHITE : rgb565(110, 125, 145), COL_TRANSPARENT, 2);
        }
        gfx_text(8, 106, "128  64  32  16   8   4   2   1", rgb565(135, 160, 185), COL_DARKBG);
    } else {
        // 2x5 ALU operator grid
        for (int i = 0; i < 10; ++i) {
            int col = i % 5, row = i / 5;
            int x = 6 + col * 46, y = 66 + row * 24;
            int is_s = (i == op_idx);
            uint16_t bg = is_s ? rgb565(30, 95, 165) : COL_SLATE;
            gfx_round_rect(x, y, 43, 20, 4, bg);
            gfx_text(x + 3, y + 6, OP_NAMES[i], is_s ? COL_YELLOW : COL_WHITE, bg);
        }
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, mode ? "[A]Exec Hold[A]Bits [B]Op" : "[A]Flip Hold[A]ALU [B]Bit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
