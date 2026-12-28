#include "../apps_demo/include/stickos_v1.h"

// Live 802.11 PCAP Sniffer: PPS Activity Sparkline + Deauth Siren + 1/6/11 Fast Hop Mode
#define PPS_N 56

static uint16_t* fb = 0;
static int       started = 0;
static int       hop_mode = 0; // 0=All 1-13, 1=Fast 1/6/11, 2=Locked
static int       siren_on = 1;
static uint32_t  ch = 1, last_hop_ms = 0, last_pps_ms = 0;
static uint32_t  stats[5] = {0, 0, 0, 0, 0};
static uint32_t  prev_total = 0, prev_deauth = 0, cur_pps = 0;
static uint8_t   pps_hist[PPS_N];
static int       ppos = 0;

static const uint8_t FAST_CH[3] = {1, 6, 11};
static int           fast_idx = 0;

static void fmt_u(char* o, uint32_t v) {
    char t[12]; int k = 0;
    if (!v) { o[0] = '0'; o[1] = 0; return; }
    while (v && k < 11) { t[k++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < k; ++i) o[i] = t[k - 1 - i];
    o[k] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    ch = 1; hop_mode = 0; siren_on = 1; fast_idx = 0;
    last_hop_ms = 0; last_pps_ms = sys_millis();
    prev_total = 0; prev_deauth = 0; cur_pps = 0; ppos = 0;
    for (int i = 0; i < PPS_N; ++i) pps_hist[i] = 0;
    started = net_pcap_start(ch, 1);
    sys_log("wifi_pcap.wasm initialized (PPS graph + Deauth siren + 1/6/11 hop)");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    if (!started) started = net_pcap_start(ch, 1);

    uint32_t now = sys_millis();
    uint32_t inp = input_poll();

    if (inp & INPUT_KEY1_LONG) {
        siren_on = !siren_on;
        audio_tone(siren_on ? 1400 : 700, 30);
    } else if (inp & INPUT_KEY1_CLICK) {
        hop_mode = (hop_mode + 1) % 3;
        audio_tone(1000 + (uint32_t)hop_mode * 150u, 30);
    }
    if (inp & INPUT_KEY2_CLICK) {
        hop_mode = 2;
        ch = (ch % 13u) + 1u;
        net_pcap_set_ch(ch);
    }

    if (hop_mode == 0 && (now - last_hop_ms >= 420u)) {
        last_hop_ms = now;
        ch = (ch % 13u) + 1u;
        net_pcap_set_ch(ch);
    } else if (hop_mode == 1 && (now - last_hop_ms >= 350u)) {
        last_hop_ms = now;
        fast_idx = (fast_idx + 1) % 3;
        ch = FAST_CH[fast_idx];
        net_pcap_set_ch(ch);
    }

    net_pcap_poll(stats);
    uint32_t tot = stats[0] + stats[1] + stats[2] + stats[3];
    if (stats[3] > prev_deauth) {
        prev_deauth = stats[3];
        if (siren_on) audio_tone(2100, 75);
    }
    if (now - last_pps_ms >= 500u) {
        last_pps_ms = now;
        cur_pps = (tot >= prev_total) ? ((tot - prev_total) * 2u) : 0u;
        prev_total = tot;
        uint32_t bar = cur_pps > 120u ? 120u : cur_pps;
        pps_hist[ppos] = (uint8_t)bar;
        ppos = (ppos + 1) % PPS_N;
    }

    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 4, "WIFI PCAP", COL_CYAN, COL_SLATE);
    gfx_text(68, 4, siren_on ? "ALM" : "MUT", siren_on ? COL_GREEN : COL_ORANGE, COL_SLATE);
    const char* ml = (hop_mode == 0) ? "HOP13" : ((hop_mode == 1) ? "1/6/11" : "LOCK ");
    gfx_text(104, 4, ml, COL_YELLOW, COL_SLATE);
    char chs[8] = "CH"; fmt_u(chs + 2, ch);
    gfx_text(192, 4, chs, COL_GREEN, COL_SLATE);

    char s0[12], s1[12], s2[12], s3[12], sk[12], ps[12];
    fmt_u(s0, stats[0]); fmt_u(s1, stats[1]);
    fmt_u(s2, stats[2]); fmt_u(s3, stats[3]);
    fmt_u(sk, stats[4] / 1024u); fmt_u(ps, cur_pps);

    gfx_round_rect(6, 19, 110, 26, 4, COL_SLATE);
    gfx_text(10, 22, "BCN:", COL_CYAN, COL_SLATE);   gfx_text(38, 22, s0, COL_WHITE, COL_SLATE);
    gfx_text(10, 33, "PRB:", COL_YELLOW, COL_SLATE); gfx_text(38, 33, s1, COL_WHITE, COL_SLATE);

    uint16_t dbg = (stats[3] > 0) ? rgb565(175, 25, 25) : COL_SLATE;
    gfx_round_rect(124, 19, 110, 26, 4, dbg);
    gfx_text(128, 22, "DAT:", COL_GREEN, dbg); gfx_text(156, 22, s2, COL_WHITE, dbg);
    gfx_text(128, 33, "DAU:", stats[3] ? COL_YELLOW : COL_RED, dbg); gfx_text(156, 33, s3, COL_WHITE, dbg);

    // Live PPS traffic graph
    gfx_round_rect(6, 49, 228, 46, 4, rgb565(8, 16, 26));
    gfx_text(10, 52, "PPS:", COL_CYAN, rgb565(8, 16, 26));
    gfx_text(38, 52, ps, COL_YELLOW, rgb565(8, 16, 26));
    for (int i = 0; i < PPS_N; ++i) {
        int h = (int)((pps_hist[(ppos + i) % PPS_N] * 32u) / 120u);
        if (h < 1) h = 1;
        gfx_rect(10 + i * 4, 92 - h, 3, h, h > 22 ? COL_ORANGE : COL_GREEN);
    }

    gfx_text(8, 101, "capture.pcap:", COL_CYAN, COL_DARKBG);
    gfx_text(92, 101, sk, COL_GREEN, COL_DARKBG);
    gfx_text(128, 101, "KB", COL_CYAN, COL_DARKBG);

    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]HopMode Hold[A]Siren [B]Ch+", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
