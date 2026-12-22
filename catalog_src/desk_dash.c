#include "../apps_demo/include/stickos_v1.h"

// Automatic Desk-Stand Clock, Tilt & Ambient Sound Dashboard
static uint16_t* fb = 0;
static int       mic_ok = 0;
static uint32_t  t_off_sec = 12u * 3600u; // Tap [A] +1h, [B] +1m to set clock
static uint32_t  boot_ms = 0;

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    boot_ms = sys_millis();
    mic_ok = audio_mic_start();
    sys_log("desk_dash.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!mic_ok) mic_ok = audio_mic_start();

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_CLICK) t_off_sec = (t_off_sec + 3600u) % 86400u;
    if (inp & INPUT_KEY2_CLICK) t_off_sec = (t_off_sec + 60u) % 86400u;

    uint32_t tot = (t_off_sec + ((sys_millis() - boot_ms) / 1000u)) % 86400u;
    uint32_t hh = tot / 3600u, mm = (tot / 60u) % 60u, ss = tot % 60u;

    char clk[10];
    clk[0] = (char)('0' + (hh / 10)); clk[1] = (char)('0' + (hh % 10));
    clk[2] = (ss & 1) ? ':' : ' ';
    clk[3] = (char)('0' + (mm / 10)); clk[4] = (char)('0' + (mm % 10));
    clk[5] = 0;

    uint8_t bins[32]; uint32_t phz = 0, db10 = 320;
    audio_fft_read(bins, &phz, &db10);
    int32_t bat = sys_battery_pct();
    if (bat < 0) bat = 0; if (bat > 100) bat = 100;

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_BLACK);
    gfx_round_rect(10, 10, 220, 58, 10, COL_SLATE);
    gfx_text_scaled(52, 22, clk, COL_CYAN, COL_TRANSPARENT, 4);

    // Bottom dual telemetry cards: Battery + Room Noise
    gfx_round_rect(10, 74, 106, 40, 6, COL_SLATE);
    gfx_text(18, 80, "BATTERY", rgb565(150, 175, 200), COL_SLATE);
    gfx_round_rect(18, 94, 90, 12, 3, COL_BLACK);
    int bw = (int)((bat * 86) / 100);
    if (bw > 2) gfx_round_rect(20, 96, bw, 8, 2, bat > 25 ? COL_GREEN : COL_RED);

    gfx_round_rect(124, 74, 106, 40, 6, COL_SLATE);
    gfx_text(132, 80, "ROOM NOISE", rgb565(150, 175, 200), COL_SLATE);
    int nw = (int)(((db10 > 250 ? db10 - 250 : 0) * 86u) / 700u);
    if (nw > 86) nw = 86;
    gfx_round_rect(132, 94, 90, 12, 3, COL_BLACK);
    if (nw > 2) gfx_round_rect(134, 96, nw, 8, 2, nw > 60 ? COL_ORANGE : COL_CYAN);

    gfx_rect(0, 121, STICKOS_FB_W, 14, COL_SLATE);
    gfx_text(4, 124, "[A]+1h  [B]+1m        Hold[B]Exit", rgb565(180, 200, 220), COL_SLATE);
    gfx_present();
    sys_yield();
}
