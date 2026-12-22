#include "../apps_demo/include/stickos_v1.h"

// Real Chip-8 Virtual Machine (64x32 display, 4KB RAM, loads /data/chip8_emu/rom.ch8 or built-in demo ROM!)
static uint16_t* fb = 0;
static uint8_t   ram[4096];
static uint8_t   V[16];
static uint16_t  I = 0, pc = 0x200;
static uint16_t  stack[16];
static uint8_t   sp = 0, dt = 0, st = 0;
static uint8_t   gfx[64 * 32];
static uint8_t   keys[16];
static int       custom_rom = 0;
static uint32_t  rng = 0xC8180001u;

// Built-in valid Chip-8 ROM: bouncing StickOS Invader sprite across 64x32 display!
static const uint8_t BUILTIN_ROM[] = {
    // 0x200: I = 0x228 (sprite), V0 = 10 (x), V1 = 8 (y), V2 = 1 (dx), V3 = 1 (dy)
    0xA2, 0x28, 0x60, 0x0A, 0x61, 0x08, 0x62, 0x01, 0x63, 0x01,
    // 0x20A: loop: CLS, DRW V0, V1, 5
    0x00, 0xE0, 0xD0, 0x15,
    // 0x20E: V0 += V2, V1 += V3, V4 = 55, bounce X if V0==55 or V0==1
    0x80, 0x24, 0x81, 0x34,
    0x30, 0x37, 0x12, 0x18, 0x62, 0xFF, // if V0==55 -> V2=-1
    0x30, 0x01, 0x12, 0x1E, 0x62, 0x01, // if V0==1  -> V2=+1
    0x31, 0x1A, 0x12, 0x24, 0x63, 0xFF, // if V1==26 -> V3=-1
    0x31, 0x01, 0x12, 0x0A, 0x63, 0x01, // if V1==1  -> V3=+1
    0x12, 0x0A,                         // JMP loop (0x20A)
    // 0x228: 5-byte alien sprite
    0x3C, 0x7E, 0xDB, 0xFF, 0x42
};

static uint8_t rnd8(void) {
    rng ^= sys_millis() * 1664525u + 1013904223u;
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return (uint8_t)(rng & 0xFFu);
}

static void c8_reset(void) {
    for (int i = 0; i < 4096; ++i) ram[i] = 0;
    for (int i = 0; i < 16; ++i) { V[i] = 0; stack[i] = 0; keys[i] = 0; }
    for (int i = 0; i < 64 * 32; ++i) gfx[i] = 0;
    I = 0; pc = 0x200; sp = 0; dt = 0; st = 0;

    custom_rom = 0;
    int32_t fd = vfs_open("rom.ch8", VFS_MODE_READ);
    if (fd >= 0) {
        int32_t n = vfs_read(fd, &ram[0x200], 3584);
        vfs_close(fd);
        if (n >= 4) custom_rom = 1;
    }
    if (!custom_rom) {
        for (int i = 0; i < (int)sizeof(BUILTIN_ROM); ++i) ram[0x200 + i] = BUILTIN_ROM[i];
    }
}

static void c8_step(void) {
    if (pc >= 4094) { pc = 0x200; return; }
    uint16_t op = (uint16_t)((ram[pc] << 8) | ram[pc + 1]);
    pc += 2;
    uint8_t x = (uint8_t)((op >> 8) & 0xF);
    uint8_t y = (uint8_t)((op >> 4) & 0xF);
    uint8_t nn = (uint8_t)(op & 0xFF);
    uint16_t nnn = (uint16_t)(op & 0x0FFF);

    switch (op & 0xF000) {
        case 0x0000:
            if (op == 0x00E0) { for (int i = 0; i < 64 * 32; ++i) gfx[i] = 0; }
            else if (op == 0x00EE && sp > 0) pc = stack[--sp];
            break;
        case 0x1000: pc = nnn; break;
        case 0x2000: if (sp < 16) { stack[sp++] = pc; pc = nnn; } break;
        case 0x3000: if (V[x] == nn) pc += 2; break;
        case 0x4000: if (V[x] != nn) pc += 2; break;
        case 0x5000: if (V[x] == V[y]) pc += 2; break;
        case 0x6000: V[x] = nn; break;
        case 0x7000: V[x] = (uint8_t)(V[x] + nn); break;
        case 0x8000:
            if ((op & 0xF) == 0) V[x] = V[y];
            else if ((op & 0xF) == 1) V[x] |= V[y];
            else if ((op & 0xF) == 2) V[x] &= V[y];
            else if ((op & 0xF) == 3) V[x] ^= V[y];
            else if ((op & 0xF) == 4) { uint16_t s = V[x] + V[y]; V[0xF] = s > 255; V[x] = (uint8_t)s; }
            else if ((op & 0xF) == 5) { V[0xF] = V[x] >= V[y]; V[x] = (uint8_t)(V[x] - V[y]); }
            else if ((op & 0xF) == 6) { V[0xF] = V[x] & 1; V[x] >>= 1; }
            else if ((op & 0xF) == 0xE) { V[0xF] = (V[x] >> 7) & 1; V[x] <<= 1; }
            break;
        case 0xA000: I = nnn; break;
        case 0xC000: V[x] = (uint8_t)(rnd8() & nn); break;
        case 0xD000: {
            uint8_t h = (uint8_t)(op & 0xF);
            V[0xF] = 0;
            for (int r = 0; r < h; ++r) {
                uint8_t row = ram[(I + r) & 0xFFF];
                for (int c = 0; c < 8; ++c) {
                    if ((row & (0x80 >> c)) != 0) {
                        int px = (V[x] + c) & 63;
                        int py = (V[y] + r) & 31;
                        if (gfx[py * 64 + px]) V[0xF] = 1;
                        gfx[py * 64 + px] ^= 1;
                    }
                }
            }
            break;
        }
        case 0xE000:
            if (nn == 0x9E && keys[V[x] & 0xF]) pc += 2;
            else if (nn == 0xA1 && !keys[V[x] & 0xF]) pc += 2;
            break;
        case 0xF000:
            if (nn == 0x07) V[x] = dt;
            else if (nn == 0x15) dt = V[x];
            else if (nn == 0x18) st = V[x];
            else if (nn == 0x1E) I = (uint16_t)(I + V[x]);
            break;
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    c8_reset();
    sys_log("chip8_emu.wasm initialized (64x32 Chip-8 VM)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();
    keys[5] = (inp & INPUT_KEY1_DOWN) ? 1 : 0;
    keys[6] = (inp & INPUT_KEY2_DOWN) ? 1 : 0;
    if (inp & INPUT_KEY1_LONG) c8_reset();

    for (int i = 0; i < 6; ++i) c8_step();
    if (dt > 0) dt--;
    if (st > 0) { audio_tone(880, 20); st--; }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 3, "CHIP-8 EMULATOR", COL_CYAN, COL_SLATE);
    gfx_text(158, 3, custom_rom ? "rom.ch8" : "DEMO ROM", COL_YELLOW, COL_SLATE);

    // 64x32 scaled 3x3 = 192x96 centered at (24, 18)
    gfx_rect(22, 16, 196, 100, rgb565(35, 55, 80));
    gfx_rect(24, 18, 192, 96, COL_BLACK);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 64; ++x) {
            if (gfx[y * 64 + x]) gfx_rect(24 + x * 3, 18 + y * 3, 3, 3, COL_GREEN);
        }
    }

    gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 124, "Push rom.ch8 | Hold[A]Rst Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
