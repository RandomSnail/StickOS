#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static int started = 0, hop = 1;
static uint32_t ch = 1, last_hop_ms = 0;
static uint32_t stats[5] = {0, 0, 0, 0, 0};

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0]='0'; o[1]=0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    ch = 1; hop = 1; last_hop_ms = 0;
    started = net_pcap_start(ch, 1);
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = net_pcap_start(ch, 1);

    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_CLICK) {
        hop = !hop;
        audio_tone(hop ? 1100 : 800, 35);
    }
    if (inp & INPUT_KEY2_CLICK) {
        hop = 0;
        ch = (ch % 13u) + 1u;
        net_pcap_set_ch(ch);
    }

    if (hop && (now - last_hop_ms >= 450)) {
        last_hop_ms = now;
        ch = (ch % 13u) + 1u;
        net_pcap_set_ch(ch);
    }

    net_pcap_poll(stats);

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "WIFI PCAP MONITOR", COL_CYAN, COL_SLATE);
    char chs[8]; fmt_u(chs, ch);
    gfx_text(160, 4, hop ? "HOP CH" : "LCK CH", COL_YELLOW, COL_SLATE);
    gfx_text(212, 4, chs, COL_GREEN, COL_SLATE);

    // 4 telemetry tiles
    char s0[12], s1[12], s2[12], s3[12], sk[12];
    fmt_u(s0, stats[0]); fmt_u(s1, stats[1]);
    fmt_u(s2, stats[2]); fmt_u(s3, stats[3]);
    fmt_u(sk, stats[4] / 1024u);

    gfx_round_rect(6, 20, 110, 32, 4, COL_SLATE);
    gfx_text(12, 24, "BEACONS", COL_CYAN, COL_SLATE);
    gfx_text_scaled(12, 34, s0, COL_WHITE, COL_SLATE, 2);

    gfx_round_rect(124, 20, 110, 32, 4, COL_SLATE);
    gfx_text(130, 24, "PROBES", COL_YELLOW, COL_SLATE);
    gfx_text_scaled(130, 34, s1, COL_WHITE, COL_SLATE, 2);

    gfx_round_rect(6, 56, 110, 32, 4, COL_SLATE);
    gfx_text(12, 60, "DATA PKTS", COL_GREEN, COL_SLATE);
    gfx_text_scaled(12, 70, s2, COL_WHITE, COL_SLATE, 2);

    uint16_t dbg = (stats[3] > 0) ? rgb565(175, 25, 25) : COL_SLATE;
    gfx_round_rect(124, 56, 110, 32, 4, dbg);
    gfx_text(130, 60, stats[3] ? "DEAUTH ALERT!" : "DEAUTHS", stats[3] ? COL_WHITE : COL_RED, dbg);
    gfx_text_scaled(130, 70, s3, COL_WHITE, dbg, 2);

    gfx_text(8, 96, "PCAP File: capture.pcap (", COL_CYAN, COL_DARKBG);
    gfx_text(162, 96, sk, COL_GREEN, COL_DARKBG);
    gfx_text(192, 96, "KB)", COL_CYAN, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Hop/Lock [B]Ch+  Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
