#include "stickos_v1.h"

static uint16_t* fb = 0;
static int       started = 0;
static int       sel_peer = -1; // -1 = ALL, 0..N-1 = specific peer
static int       cmd_mode = 0;  // 0=PING, 1=IR, 2=TEXT, 3=DAC SINE, 4=STICKCAST, 5=GRV SWAP
static int       grove_swapped = 0;
static uint32_t  last_beacon_ms = 0;
static char      status_msg[38] = "StickLink v2 (ESP-NOW + Grove)";

static const char* ACT_NAMES[6] = {"PING+BEEP", "REMOTE IR", "HELLO MSG", "DAC SINE ", "STICKCAST", "GRV SWAP "};

static void set_msg(const char* s) {
    int i = 0;
    while (s[i] && i < 37) { status_msg[i] = s[i]; i++; }
    status_msg[i] = 0;
}

static void fmt_peer_line(char* out, const char* name, uint32_t meta) {
    int wired = (meta >> 24) & 1;
    uint32_t bat = (meta >> 16) & 0xFF;
    int p = 0;
    const char* tag = wired ? "[WR] " : "[RF] ";
    for (int i = 0; i < 5; ++i) out[p++] = tag[i];
    for (int i = 0; i < 12 && name[i]; ++i) out[p++] = name[i];
    while (p < 18) out[p++] = ' ';
    if (bat >= 100) { out[p++] = '1'; out[p++] = '0'; out[p++] = '0'; }
    else {
        out[p++] = (bat >= 10) ? (char)('0' + (bat / 10) % 10) : ' ';
        out[p++] = (char)('0' + (bat % 10));
    }
    out[p++] = '%';
    out[p]   = 0;
}

static void draw_rssi_bars(int x, int y, int8_t rssi) {
    // 4 bars: >-55=4, >-68=3, >-80=2, else 1
    int bars = (rssi > -55) ? 4 : ((rssi > -68) ? 3 : ((rssi > -80) ? 2 : 1));
    for (int b = 0; b < 4; ++b) {
        int h = 3 + b * 2;
        uint16_t c = (b < bars) ? (bars >= 3 ? COL_GREEN : COL_YELLOW) : rgb565(50, 60, 75);
        gfx_rect(x + b * 4, y + (9 - h), 3, h, c);
    }
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = sl_start(1);
    sel_peer = -1;
    cmd_mode = 0;
    grove_swapped = 0;
    last_beacon_ms = 0;
    sys_log("sticklink_hub.wasm v2 started (RSSI bars + action selector)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = sl_start(1);

    uint32_t now = sys_millis();
    if (now - last_beacon_ms >= 2500) {
        last_beacon_ms = now;
        sl_send(-1, SL_CMD_BEACON, 0, 0, "StickS3 Hub");
    }

    char dummy_n[16], dummy_m[32]; uint32_t dummy_meta = 0;
    int32_t peer_count = sl_poll_peers(0, dummy_n, dummy_m, &dummy_meta);
    if (sel_peer >= peer_count) sel_peer = -1;

    uint32_t inp = input_poll();

    if (inp & INPUT_KEY2_CLICK) {
        sel_peer++;
        if (sel_peer >= peer_count) sel_peer = -1;
    }

    if (inp & INPUT_KEY1_LONG) {
        cmd_mode = (cmd_mode + 1) % 6;
        set_msg(ACT_NAMES[cmd_mode]);
    } else if (inp & INPUT_KEY1_CLICK) {
        if (cmd_mode == 0) {
            sl_send(sel_peer, SL_CMD_BEEP, 0, 0, "Beep from StickS3!");
            sl_send(sel_peer, SL_CMD_PING, 0, 0, "Ping");
            set_msg(sel_peer < 0 ? "Broadcast Ping+Beep Sent!" : "Peer Ping+Beep Sent!");
        } else if (cmd_mode == 1) {
            sl_send(sel_peer, SL_CMD_IR_NEC, 0x00, 0x45, "Remote IR Blast");
            set_msg("Remote IR NEC 00/45 Sent!");
        } else if (cmd_mode == 2) {
            sl_send(sel_peer, SL_CMD_TEXT, 0, 0, "Hello from StickOS v2.1!");
            set_msg("Text Message Sent!");
        } else if (cmd_mode == 3) {
            // 0x0B = SL_CMD_DAC_SET: G25 Sine 1000 Hz
            sl_send(sel_peer, 0x0B, (25u << 16) | 1u, 1000u, "G25 Sine 1kHz");
            set_msg("Plus2 DAC G25 -> 1kHz Sine!");
        } else if (cmd_mode == 4) {
            // 0x0A = SL_CMD_HUD_PUSH: StickCast second-screen card
            uint32_t bat = (uint32_t)sys_battery_pct();
            sl_send(sel_peer, 0x0A, bat, sys_millis() / 1000u, "StickOS v2.1 Live HUD");
            set_msg("Pushed StickCast HUD -> Plus2!");
        } else {
            grove_swapped = sl_toggle_swap();
            set_msg(grove_swapped ? "Grove UART TX=G10 RX=G9" : "Grove UART TX=G9 RX=G10");
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "STICKLINK HUB", COL_CYAN, COL_SLATE);
    uint16_t ap = rgb565(25, 85, 130);
    gfx_round_rect(100, 2, 74, 12, 3, ap);
    gfx_text(104, 4, ACT_NAMES[cmd_mode], COL_YELLOW, ap);
    gfx_text(182, 4, grove_swapped ? "G:SWP" : "G:NRM", COL_GREEN, COL_SLATE);

    // Broadcast target row
    uint16_t b_bg = (sel_peer == -1) ? rgb565(25, 80, 140) : COL_SLATE;
    gfx_round_rect(6, 20, 228, 14, 3, b_bg);
    gfx_text(10, 23, "ALL NODES (ESP-NOW + Grove 5V=OFF)", sel_peer == -1 ? COL_WHITE : COL_CYAN, b_bg);

    if (peer_count == 0) {
        gfx_round_rect(6, 39, 228, 56, 5, COL_SLATE);
        gfx_text(16, 48, "Scanning for Plus2 / ESP32...", COL_YELLOW, COL_SLATE);
        gfx_text(16, 64, "Flash companion/sticklink_node", rgb565(160, 185, 205), COL_SLATE);
        gfx_text(16, 78, "or link Grove Port.A (5V OFF)", rgb565(160, 185, 205), COL_SLATE);
    } else {
        int show = peer_count > 3 ? 3 : peer_count;
        for (int i = 0; i < show; ++i) {
            char nm[16], msg[32]; uint32_t meta = 0;
            for (int k = 0; k < 16; ++k) nm[k] = 0;
            for (int k = 0; k < 32; ++k) msg[k] = 0;
            sl_poll_peers((uint32_t)i, nm, msg, &meta);

            int y = 38 + i * 20;
            int sel = (sel_peer == i);
            uint16_t bg = sel ? rgb565(25, 80, 140) : COL_SLATE;
            gfx_round_rect(6, y, 228, 18, 3, bg);

            char line[30];
            fmt_peer_line(line, nm, meta);
            gfx_text(10, y + 2, line, sel ? COL_WHITE : COL_GREEN, bg);
            gfx_text(10, y + 10, msg[0] ? msg : "Online", rgb565(175, 195, 215), bg);

            int wired = (meta >> 24) & 1;
            if (!wired) {
                draw_rssi_bars(210, y + 4, (int8_t)(meta & 0xFFu));
            } else {
                gfx_text(204, y + 5, "WIRE", COL_CYAN, bg);
            }
        }
    }

    gfx_text(6, 104, status_msg, COL_YELLOW, COL_DARKBG);
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Send Hold[A]Act [B]Peer Hold[B]X", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
