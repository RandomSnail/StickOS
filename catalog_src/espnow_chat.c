#include "../apps_demo/include/stickos_v1.h"

// Two-Way ESP-NOW Ch1 Mesh Pager with Multi-Peer Roster, Live Inbox & Auto-Alert
#define MAX_LOG   5
#define MAX_PEERS 6

static uint16_t* fb = 0;
static int       started = 0;
static int       view = 0; // 0=Chat Inbox, 1=Live Peer Roster
static int       msg_idx = 0;
static uint32_t  tx_cnt = 0, rx_cnt = 0;

static char      inbox[MAX_LOG][38];
static uint8_t   inbox_me[MAX_LOG];
static char      peer_last[MAX_PEERS][32];

static const char* PRESETS[10] = {
    "PING: Anyone on Ch1?",
    "ROGER / COPY THAT!",
    "OMW - Heading over!",
    "CHECK BENCH / LAB!",
    "ALL CLEAR - OK!",
    "NEED BACKUP / CALL",
    "LOW BATTERY - SWAP",
    "MEET AT BASE CAMP",
    "TEST RANGE SIGNAL",
    "ALERT! CHECK NODE!"
};

static int str_eq(const char* a, const char* b) {
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == *b;
}

static void cp(char* d, const char* s, int m) {
    int i = 0; while (s[i] && i < m - 1) { d[i] = s[i]; i++; } d[i] = 0;
}

static void push_inbox(const char* prefix, const char* body, uint8_t is_me) {
    for (int r = MAX_LOG - 1; r > 0; --r) {
        cp(inbox[r], inbox[r - 1], 38);
        inbox_me[r] = inbox_me[r - 1];
    }
    int k = 0;
    for (int i = 0; prefix[i] && k < 10; ++i) inbox[0][k++] = prefix[i];
    inbox[0][k++] = '>';
    inbox[0][k++] = ' ';
    for (int i = 0; body[i] && k < 37; ++i) inbox[0][k++] = body[i];
    inbox[0][k] = 0;
    inbox_me[0] = is_me;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = sl_start(0);
    view = 0; msg_idx = 0; tx_cnt = 0; rx_cnt = 0;
    for (int r = 0; r < MAX_LOG; ++r) { inbox[r][0] = 0; inbox_me[r] = 0; }
    for (int p = 0; p < MAX_PEERS; ++p) peer_last[p][0] = 0;
    push_inbox("SYS", "ESP-NOW Ch1 Pager Online", 0);
    sys_log("espnow_chat.wasm initialized (two-way inbox + peer roster)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = sl_start(0);

    // Poll all active peers and detect newly arrived messages!
    char pnm[MAX_PEERS][16];
    char pmsg[MAX_PEERS][32];
    uint32_t pmeta[MAX_PEERS];
    int32_t peers = 0;
    for (int i = 0; i < MAX_PEERS; ++i) {
        pnm[i][0] = 0; pmsg[i][0] = 0; pmeta[i] = 0;
        int32_t cnt = sl_poll_peers((uint32_t)i, pnm[i], pmsg[i], &pmeta[i]);
        if (i == 0) peers = cnt;
        if (i < cnt && pmsg[i][0] && !str_eq(pmsg[i], peer_last[i])) {
            cp(peer_last[i], pmsg[i], 32);
            push_inbox(pnm[i][0] ? pnm[i] : "PEER", pmsg[i], 0);
            rx_cnt++;
            audio_tone(1680, 40);
        }
    }

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY1_LONG) {
        view = 1 - view;
        audio_tone(1100, 25);
    } else if (view == 0) {
        if (inp & INPUT_KEY2_CLICK) msg_idx = (msg_idx + 1) % 10;
        if (inp & INPUT_KEY1_CLICK) {
            sl_send(-1, SL_CMD_TEXT, 0, 0, PRESETS[msg_idx]);
            sl_send(-1, SL_CMD_BEEP, 0, 0, PRESETS[msg_idx]);
            tx_cnt++;
            audio_tone(1380, 35);
            push_inbox("ME", PRESETS[msg_idx], 1);
        }
    } else {
        if (inp & INPUT_KEY1_CLICK) {
            sl_send(-1, SL_CMD_PING, 0, 0, "Mesh Roll-Call");
            audio_tone(1250, 35);
        }
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, view ? "MESH PEER ROSTER" : "ESP-NOW MESH PAGER", COL_CYAN, COL_SLATE);
    char pc[12] = "NODES:0";
    pc[6] = (char)('0' + (peers % 10));
    gfx_text(182, 4, pc, peers > 0 ? COL_GREEN : COL_YELLOW, COL_SLATE);

    if (view == 0) {
        gfx_round_rect(6, 19, 228, 22, 4, rgb565(25, 80, 140));
        gfx_text(10, 22, "TX:", COL_YELLOW, rgb565(25, 80, 140));
        gfx_text(30, 22, PRESETS[msg_idx], COL_WHITE, rgb565(25, 80, 140));
        char idx_s[16] = "MSG 01/10 Ch1";
        idx_s[4] = (char)('0' + ((msg_idx + 1) / 10));
        idx_s[5] = (char)('0' + ((msg_idx + 1) % 10));
        gfx_text(10, 32, idx_s, COL_CYAN, rgb565(25, 80, 140));

        gfx_round_rect(6, 44, 228, 72, 5, COL_SLATE);
        for (int r = 0; r < MAX_LOG; ++r) {
            if (!inbox[r][0]) continue;
            uint16_t c = inbox_me[r] ? COL_YELLOW : (r == 0 ? COL_GREEN : rgb565(170, 195, 215));
            gfx_text(10, 48 + r * 13, inbox[r], c, COL_SLATE);
        }
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]Send [B]Msg Hold[A]Peers", COL_WHITE, COL_SLATE);
    } else {
        if (peers <= 0) {
            gfx_round_rect(10, 28, 220, 68, 6, COL_SLATE);
            gfx_text(22, 42, "No StickLink peers heard yet.", COL_YELLOW, COL_SLATE);
            gfx_text(22, 60, "Press [A] to broadcast Roll-Call", COL_CYAN, COL_SLATE);
            gfx_text(22, 74, "Works with StickS3, Plus2 & ESP32", rgb565(160, 185, 205), COL_SLATE);
        } else {
            int show = peers > 4 ? 4 : peers;
            for (int i = 0; i < show; ++i) {
                int y = 21 + i * 23;
                uint32_t bat = pmeta[i] & 0xFFu;
                int8_t rssi = (int8_t)((pmeta[i] >> 8) & 0xFFu);
                int wired = (pmeta[i] >> 16) & 1;
                gfx_round_rect(6, y, 228, 20, 4, COL_SLATE);
                gfx_text(10, y + 6, pnm[i][0] ? pnm[i] : "StickNode", COL_WHITE, COL_SLATE);
                char bstr[8] = "00%";
                bstr[0] = (char)('0' + ((bat >= 100 ? 99 : bat) / 10));
                bstr[1] = (char)('0' + ((bat >= 100 ? 99 : bat) % 10));
                gfx_text(136, y + 6, bstr, bat > 25 ? COL_GREEN : COL_RED, COL_SLATE);
                if (wired) {
                    gfx_text(176, y + 6, "WIRE", COL_CYAN, COL_SLATE);
                } else {
                    int ar = rssi < 0 ? -rssi : rssi;
                    char rs[8] = "-00dB";
                    rs[1] = (char)('0' + ((ar / 10) % 10));
                    rs[2] = (char)('0' + (ar % 10));
                    gfx_text(176, y + 6, rs, ar < 70 ? COL_GREEN : COL_ORANGE, COL_SLATE);
                }
            }
        }
        gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
        gfx_text(4, 123, "[A]Roll-Call Ping  Hold[A]Chat", COL_WHITE, COL_SLATE);
    }

    gfx_present();
    sys_yield();
}
