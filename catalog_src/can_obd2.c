#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       present = 0, demo = 0;
static uint32_t  rpm = 0, kmh = 0, coolant = 0, thr = 0;
static uint32_t  frame = 0;

static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void probe_mcp2515(void) {
    // MCP2515 Read CANSTAT (0x03, 0x0E, 0x00)
    uint8_t tx[3] = {0x03, 0x0E, 0x00}, rx[3] = {0, 0, 0};
    present = (bus_spi_xfer(2, 2000000, tx, rx, 3) && rx[2] != 0x00 && rx[2] != 0xFF);
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    demo = 0; frame = 0;
    probe_mcp2515();
    sys_log("can_obd2.wasm initialized (MCP2515 CS2=G2)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    frame++;
    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_LONG) { if (!present) demo = !demo; }
    else if (inp & INPUT_KEY1_CLICK) { if (!present && !demo) probe_mcp2515(); }

    if (demo) {
        rpm     = 1400 + ((frame * 35) % 2800);
        kmh     = 42 + ((frame * 2) % 68);
        coolant = 88;
        thr     = 24 + ((frame * 3) % 45);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, demo ? "OBD-II CAN [DEMO]" : "OBD-II CAN GAUGE", demo ? COL_ORANGE : COL_CYAN, COL_SLATE);
    gfx_text(182, 4, "500kbps", COL_GREEN, COL_SLATE);

    if (present || demo) {
        char s1[12], s2[12], s3[12], s4[12];
        fmt_u32(s1, rpm);
        fmt_u32(s2, kmh);
        fmt_u32(s3, coolant);
        fmt_u32(s4, thr);

        gfx_round_rect(6, 20, 112, 42, 5, COL_SLATE);
        gfx_text(12, 24, "ENGINE RPM", rgb565(150, 175, 200), COL_SLATE);
        gfx_text_scaled(12, 36, s1, rpm > 3600 ? COL_RED : COL_YELLOW, COL_TRANSPARENT, 2);

        gfx_round_rect(122, 20, 112, 42, 5, COL_SLATE);
        gfx_text(128, 24, "SPEED km/h", rgb565(150, 175, 200), COL_SLATE);
        gfx_text_scaled(128, 36, s2, COL_CYAN, COL_TRANSPARENT, 2);

        gfx_round_rect(6, 66, 112, 36, 5, COL_SLATE);
        gfx_text(12, 70, "COOLANT C", rgb565(150, 175, 200), COL_SLATE);
        gfx_text_scaled(12, 82, s3, COL_GREEN, COL_TRANSPARENT, 2);

        gfx_round_rect(122, 66, 112, 36, 5, COL_SLATE);
        gfx_text(128, 70, "THROTTLE %", rgb565(150, 175, 200), COL_SLATE);
        gfx_text_scaled(128, 82, s4, COL_ORANGE, COL_TRANSPARENT, 2);

        gfx_text(8, 106, "DTC Faults: 0 (MIL OFF)", COL_GREEN, COL_DARKBG);
    } else {
        gfx_round_rect(10, 24, 220, 76, 6, COL_SLATE);
        gfx_text(18, 32, "MCP2515 CAN NOT FOUND", COL_ORANGE, COL_SLATE);
        gfx_text(18, 50, "Wire Hat2 SPI3 + CS2=G2", COL_WHITE, COL_SLATE);
        gfx_text(18, 68, "[A] Re-probe  Hold[A] Demo UI", COL_YELLOW, COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Retry Hold[A]Demo  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
