#include "stickos_v1.h"

#define FULL_TRACE 600
#define VIEW_W     200

static uint16_t* fb = 0;
static uint8_t   trace[FULL_TRACE];
static int       has_trace = 0;
static int       rate_idx = 0; // 0=10kHz Edge, 1=50kHz Edge, 2=100kHz Edge, 3=25kHz Free-Run
static int       pan_off = 0;  // 0, 200, 400
static uint32_t  last_trans = 0;
static uint32_t  est_g1_hz = 0;

static const uint32_t RATES[4]     = {10000, 50000, 100000, 25000};
static const uint32_t WAIT_EDGE[4] = {1, 1, 1, 0};
static const char*    RATE_LBL[4]  = {"10kE", "50kE", "100E", "25kF"};

static void fmt_u32(char* out, const char* pre, uint32_t v, const char* suf) {
    int p = 0;
    while (pre[p]) { out[p] = pre[p]; p++; }
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) out[p++] = t[--n];
    int s = 0;
    while (suf[s]) { out[p++] = suf[s++]; }
    out[p] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    has_trace = 0;
    rate_idx  = 0;
    pan_off   = 0;
    last_trans = 0;
    est_g1_hz = 0;
    for (int i = 0; i < FULL_TRACE; ++i) trace[i] = 0xFF;
    sys_log("logic_probe.wasm v2 initialized (600-sample pan + G1 Hz)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        pan_off = (pan_off + 200) % FULL_TRACE;
    }
    if (inp & INPUT_KEY1_LONG) {
        rate_idx = (rate_idx + 1) % 4;
    } else if (inp & INPUT_KEY1_CLICK) {
        int32_t n = logic_capture(RATES[rate_idx], FULL_TRACE, WAIT_EDGE[rate_idx],
                                  trace, FULL_TRACE, &last_trans);
        if (n > 0) {
            has_trace = 1;
            pan_off = 0;
            // Estimate G1 frequency from rising edges across captured window
            uint32_t rises = 0;
            for (int i = 1; i < n; ++i) {
                if (((trace[i - 1] & 1u) == 0) && ((trace[i] & 1u) == 1)) rises++;
            }
            est_g1_hz = (rises * RATES[rate_idx]) / (uint32_t)n;
        }
    }

    uint32_t live = logic_live_mask();

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "LOGIC G1-G8", COL_CYAN, COL_SLATE);
    gfx_text(82, 4, RATE_LBL[rate_idx], COL_YELLOW, COL_SLATE);

    char tbuf[18];
    if (est_g1_hz > 0) fmt_u32(tbuf, "G1:", est_g1_hz, "Hz");
    else               fmt_u32(tbuf, "E:", last_trans, "");
    gfx_text(124, 4, tbuf, COL_GREEN, COL_SLATE);

    // Viewport pan indicator pill (P1/P2/P3)
    char pstr[4] = {'P', (char)('1' + (pan_off / 200)), '/', '3'};
    char pbuf[5] = {pstr[0], pstr[1], pstr[2], pstr[3], 0};
    gfx_round_rect(206, 2, 30, 12, 3, rgb565(35, 65, 95));
    gfx_text(210, 4, pbuf, COL_WHITE, rgb565(35, 65, 95));

    static const uint16_t CH_COLS[8] = {
        COL_CYAN, COL_GREEN, COL_YELLOW, COL_ORANGE,
        COL_MAGENTA, COL_RED, 0x7E5Fu, 0xB7F1u
    };

    for (int ch = 0; ch < 8; ++ch) {
        int y_base = 19 + ch * 12;
        int is_hi = (live >> ch) & 1u;

        char lbl[3] = {'G', (char)('1' + ch), 0};
        uint16_t bcol = is_hi ? rgb565(20, 95, 50) : rgb565(95, 25, 25);
        gfx_round_rect(2, y_base + 1, 22, 10, 2, bcol);
        gfx_text(5, y_base + 2, lbl, COL_WHITE, bcol);

        gfx_rect(30, y_base + 9, VIEW_W, 1, rgb565(25, 35, 48));
        if (has_trace) {
            int prev_hi = (trace[pan_off] >> ch) & 1u;
            for (int x = 0; x < VIEW_W; ++x) {
                int h = (trace[pan_off + x] >> ch) & 1u;
                int py = h ? (y_base + 2) : (y_base + 8);
                fb[py * STICKOS_FB_W + (30 + x)] = CH_COLS[ch];
                if (h != prev_hi) {
                    for (int vy = y_base + 2; vy <= y_base + 8; ++vy) {
                        fb[vy * STICKOS_FB_W + (30 + x)] = CH_COLS[ch];
                    }
                    prev_hi = h;
                }
            }
        } else {
            int py = is_hi ? (y_base + 2) : (y_base + 8);
            gfx_rect(30, py, VIEW_W, 1, CH_COLS[ch]);
        }
    }

    // Pan minimap bar
    gfx_rect(30, 116, VIEW_W, 2, rgb565(30, 45, 65));
    gfx_rect(30 + (pan_off * VIEW_W) / FULL_TRACE, 115, VIEW_W / 3, 3, COL_CYAN);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Cap Hold[A]Rate [B]Pan Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
