#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       page = 0; // 0=Resistor, 1=LED Calc, 2=StickS3 Pinout, 3=Plus2 Pinout
static uint8_t   bands[3] = {1, 0, 2}; // 1-0-x100 = 1.0 kOhm (SMD 102)
static int       sel_band = 0;

static int       vcc_idx = 1; // 0=3.3V, 1=5.0V, 2=9.0V, 3=12.0V
static int       led_idx = 0; // 0=Red, 1=Yel, 2=Grn, 3=Blu, 4=Wht

static const uint16_t BAND_COL[10] = {
    0x0000, 0x8200, 0xF800, 0xFD20, 0xFFE0,
    0x07E0, 0x001F, 0x801F, 0x8410, 0xFFFF
};
static const char* COL_NAME[10] = {
    "BLK", "BRN", "RED", "ORG", "YEL", "GRN", "BLU", "VIO", "GRY", "WHT"
};

static const uint32_t VCC_MV[4]  = { 3300, 5000, 9000, 12000 };
static const char*    VCC_LBL[4] = { "3.3V", "5.0V", "9.0V", "12V " };
static const uint32_t LED_MV[5]  = { 2000, 2100, 2200, 3100, 3200 };
static const char*    LED_LBL[5] = { "RED 2.0V", "YEL 2.1V", "GRN 2.2V", "BLU 3.1V", "WHT 3.2V" };
static const uint16_t LED_COL[5] = { COL_RED, COL_YELLOW, COL_GREEN, COL_CYAN, COL_WHITE };

static const uint32_t E24_STD[16] = {
    10, 22, 33, 47, 68, 100, 150, 220, 330, 470, 560, 680, 820, 1000, 1500, 2200
};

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

static void fmt_ohms(char* out, uint8_t d1, uint8_t d2, uint8_t mul) {
    uint32_t base = (uint32_t)d1 * 10u + (uint32_t)d2;
    const char* unit = " Ohm";
    uint32_t val = base;
    int frac = -1;
    if (mul == 0)      { val = base; }
    else if (mul == 1) { val = base * 10u; }
    else if (mul == 2) { val = base / 10u; frac = (int)(base % 10u); unit = " kOhm"; }
    else if (mul == 3) { val = base; unit = " kOhm"; }
    else if (mul == 4) { val = base * 10u; unit = " kOhm"; }
    else if (mul == 5) { val = base / 10u; frac = (int)(base % 10u); unit = " MOhm"; }
    else               { val = base; unit = " MOhm"; }
    char* p = put_u(out, val);
    if (frac >= 0) { *p++ = '.'; *p++ = (char)('0' + frac); }
    put_str(p, unit);
}

static uint32_t next_std_r(uint32_t r) {
    for (int i = 0; i < 16; ++i) if (E24_STD[i] >= r) return E24_STD[i];
    return 2200;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    page = 0; sel_band = 0; vcc_idx = 1; led_idx = 0;
    bands[0] = 1; bands[1] = 0; bands[2] = 2;
    sys_log("resistor_ref.wasm v2 initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        page = (page + 1) & 3;
        audio_tone(960 + (uint32_t)page * 120u, 20);
    } else if (page == 0) {
        if (inp & INPUT_KEY2_CLICK) { sel_band = (sel_band + 1) % 3; audio_tone(820, 14); }
        if (inp & INPUT_KEY1_CLICK) {
            uint8_t maxv = (sel_band == 2) ? 7 : 10;
            bands[sel_band] = (uint8_t)((bands[sel_band] + 1) % maxv);
            audio_tone(1100, 14);
        }
    } else if (page == 1) {
        if (inp & INPUT_KEY1_CLICK) { vcc_idx = (vcc_idx + 1) & 3; audio_tone(1040, 14); }
        if (inp & INPUT_KEY2_CLICK) { led_idx = (led_idx + 1) % 5; audio_tone(880, 14); }
    } else {
        if (inp & INPUT_KEY2_CLICK) { page = (page == 2) ? 3 : 2; audio_tone(900, 14); }
    }

    static const char* TITLES[4] = {
        "RESISTOR + SMD CALC", "LED OHM'S LAW CALC",
        "STICKS3 HAT2 PINOUT", "PLUS2 HAT/GROVE PIN"
    };

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, TITLES[page], COL_CYAN, COL_SLATE);
    char pg[8] = "P1/4"; pg[1] = (char)('1' + page);
    gfx_text(204, 4, pg, COL_YELLOW, COL_SLATE);

    if (page == 0) {
        gfx_rect(14, 41, 212, 4, rgb565(180, 190, 200));
        gfx_round_rect(42, 24, 156, 38, 12, rgb565(225, 190, 130));
        int bx[3] = {64, 96, 128};
        for (int i = 0; i < 3; ++i) {
            gfx_rect(bx[i], 24, 16, 38, BAND_COL[bands[i]]);
            if (i == sel_band) {
                gfx_rect(bx[i] - 2, 20, 20, 3, COL_CYAN);
                gfx_rect(bx[i] - 2, 64, 20, 3, COL_CYAN);
            }
        }
        gfx_rect(166, 24, 12, 38, rgb565(218, 175, 45));
        for (int i = 0; i < 3; ++i) {
            gfx_text(bx[i], 70, COL_NAME[bands[i]], i == sel_band ? COL_YELLOW : COL_WHITE, COL_DARKBG);
        }
        gfx_text(162, 70, "5%", rgb565(218, 175, 45), COL_DARKBG);

        char rbuf[24];
        fmt_ohms(rbuf, bands[0], bands[1], bands[2]);
        gfx_round_rect(8, 84, 224, 29, 5, COL_SLATE);
        gfx_text_scaled(16, 91, rbuf, COL_GREEN, COL_TRANSPARENT, 2);

        char smd[12] = "SMD:102";
        smd[4] = (char)('0' + bands[0]);
        smd[5] = (char)('0' + bands[1]);
        smd[6] = (char)('0' + bands[2]);
        gfx_text(176, 95, smd, COL_YELLOW, COL_SLATE);
    } else if (page == 1) {
        uint32_t vs = VCC_MV[vcc_idx];
        uint32_t vf = LED_MV[led_idx];
        uint32_t drop = (vs > vf) ? (vs - vf) : 0u;
        uint32_t r_exact = drop / 15u; // 15 mA target
        uint32_t r_std = (drop > 0u) ? next_std_r(r_exact) : 0u;
        uint32_t p_mw = (r_std > 0u) ? ((drop * drop) / (r_std * 1000u)) : 0u;

        gfx_round_rect(8, 22, 108, 34, 5, COL_SLATE);
        gfx_text(14, 26, "SUPPLY [A]:", COL_CYAN, COL_SLATE);
        gfx_text_scaled(14, 38, VCC_LBL[vcc_idx], COL_YELLOW, COL_TRANSPARENT, 2);

        gfx_round_rect(122, 22, 110, 34, 5, COL_SLATE);
        gfx_text(128, 26, "LED Vf [B]:", COL_CYAN, COL_SLATE);
        gfx_text(128, 40, LED_LBL[led_idx], LED_COL[led_idx], COL_SLATE);

        gfx_round_rect(8, 62, 224, 50, 5, rgb565(12, 22, 34));
        if (drop == 0u) {
            gfx_text_scaled(18, 76, "Vs <= Vf!", COL_RED, COL_TRANSPARENT, 2);
        } else {
            char l1[36], l2[36];
            char* p1 = put_str(l1, "USE: ");
            p1 = put_u(p1, r_std);
            put_str(p1, " Ohm (15mA)");
            gfx_text_scaled(16, 68, l1, COL_GREEN, COL_TRANSPARENT, 2);

            char* p2 = put_str(l2, "Exact:");
            p2 = put_u(p2, r_exact);
            p2 = put_str(p2, "R  Pwr:");
            p2 = put_u(p2, p_mw);
            put_str(p2, "mW");
            gfx_text(16, 94, l2, COL_YELLOW, rgb565(12, 22, 34));
        }
    } else if (page == 2) {
        gfx_round_rect(6, 20, 228, 94, 5, COL_SLATE);
        gfx_text(12, 25, "SPI3: MOSI=G4 SCK=G5 MISO=G6", COL_GREEN, COL_SLATE);
        gfx_text(12, 39, "CS0(SD)=G7 CS1(RF)=G1 CS2=G2", COL_YELLOW, COL_SLATE);
        gfx_text(12, 53, "IRQ0=G3  IRQ1=G8  BOOT=G0!", COL_ORANGE, COL_SLATE);
        gfx_text(12, 67, "UART2: TX=G43  RX=G44 (GPS)", COL_CYAN, COL_SLATE);
        gfx_text(12, 81, "GROVE: SDA=G9  SCL=G10 (5V)", COL_WHITE, COL_SLATE);
        gfx_text(12, 95, "IR: TX=G46 RX=G42 | BTN 11/12", rgb565(170, 190, 210), COL_SLATE);
    } else {
        gfx_round_rect(6, 20, 228, 94, 5, COL_SLATE);
        gfx_text(12, 25, "HAT TOP: G0 G25(DAC) G26(DAC)", COL_GREEN, COL_SLATE);
        gfx_text(12, 39, "HAT ADC: G36(IN)  5V  3V3 GND", COL_YELLOW, COL_SLATE);
        gfx_text(12, 53, "GROVE A: SDA=G32  SCL=G33", COL_CYAN, COL_SLATE);
        gfx_text(12, 67, "IR TX=G19  BUZZ=G2  HOLD=G4", COL_ORANGE, COL_SLATE);
        gfx_text(12, 81, "BTNS: A=G37  B=G39  PWR=G35", COL_WHITE, COL_SLATE);
        gfx_text(12, 95, "INT I2C: G21/22 (MPU6886+RTC)", rgb565(170, 190, 210), COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Val Hld[A]Page [B]Next Hld[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
