#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int       started = 0;
static int       msg_idx = 0;
static uint32_t  tx_cnt = 0;
static char      inbox[3][34];

static const char* PRESETS[5] = {
    "PING: Anyone there?",
    "OMW - Heading over!",
    "CHECK BENCH / LAB!",
    "ALL CLEAR - OK!",
    "NEED BACKUP / CALL"
};

static void push_inbox(const char* line) {
    for (int r = 2; r > 0; --r)
        for (int i = 0; i < 34; ++i) inbox[r][i] = inbox[r - 1][i];
    int i = 0; while (line[i] && i < 33) { inbox[0][i] = line[i]; i++; } inbox[0][i] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    started = sl_start(0); // Pure ESP-NOW Ch1 Mesh (no Grove UART needed)
    msg_idx = 0; tx_cnt = 0;
    for (int r = 0; r < 3; ++r) inbox[r][0] = 0;
    push_inbox("Mesh Pager Ready (ESP-NOW Ch1)");
    sys_log("espnow_chat.wasm initialized");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = sl_start(0);

    char pnm[16], pmsg[32]; uint32_t pmeta = 0;
    for (int i = 0; i < 16; ++i) pnm[i] = 0;
    for (int i = 0; i < 32; ++i) pmsg[i] = 0;
    int32_t peers = sl_poll_peers(0, pnm, pmsg, &pmeta);

    uint32_t inp = input_poll();
    if (inp & INPUT_KEY2_CLICK) {
        msg_idx = (msg_idx + 1) % 5;
    }
    if (inp & INPUT_KEY1_CLICK) {
        sl_send(-1, SL_CMD_TEXT, 0, 0, PRESETS[msg_idx]);
        sl_send(-1, SL_CMD_BEEP, 0, 0, PRESETS[msg_idx]);
        tx_cnt++;
        audio_tone(1400, 35);
        char line[34] = "ME> ";
        int k = 4;
        for (int i = 0; PRESETS[msg_idx][i] && k < 33; ++i) line[k++] = PRESETS[msg_idx][i];
        line[k] = 0;
        push_inbox(line);
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "ESP-NOW MESH PAGER", COL_CYAN, COL_SLATE);
    char pc[12] = "NODES:0";
    pc[6] = (char)('0' + (peers % 10));
    gfx_text(182, 4, pc, peers > 0 ? COL_GREEN : COL_YELLOW, COL_SLATE);

    // Outbox composer pill
    gfx_round_rect(6, 20, 228, 22, 4, rgb565(25, 80, 140));
    gfx_text(10, 23, "SEND:", COL_YELLOW, rgb565(25, 80, 140));
    gfx_text(44, 23, PRESETS[msg_idx], COL_WHITE, rgb565(25, 80, 140));
    gfx_text(10, 33, peers > 0 ? pnm : "Broadcast Ch1 (StickS3/Plus2)", COL_CYAN, rgb565(25, 80, 140));

    // Message log
    gfx_round_rect(6, 46, 228, 66, 5, COL_SLATE);
    if (peers > 0 && pmsg[0]) {
        gfx_text(10, 52, pmsg, COL_GREEN, COL_SLATE);
    }
    for (int r = 0; r < 3; ++r) {
        if (inbox[r][0]) gfx_text(10, 68 + r * 14, inbox[r], r == 0 ? COL_YELLOW : rgb565(165, 185, 205), COL_SLATE);
    }

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Broadcast [B]Msg  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
