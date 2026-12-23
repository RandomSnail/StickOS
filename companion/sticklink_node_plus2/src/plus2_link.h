#pragma once

#include "link_proto.h"

#include <cstdint>

namespace plus2 {

struct link_peer_t {
    bool     valid;
    char     name[16];
    char     last_msg[32];
    uint8_t  battery_pct;
    int8_t   rssi;
    bool     via_wire;
    uint32_t last_seen_ms;
};

struct link_stats_t {
    uint32_t rx_count;
    uint32_t tx_count;
    uint32_t ping_sent;
    uint32_t pong_rx;
    int8_t   last_rssi;
    char     last_hub[20];
    char     last_cmd[36];
    char     last_via[8];
    char     chat_inbox[3][32];
    int8_t   rssi_hist[36];
    int      rssi_pos;
    bool     espnow_paused;
};

bool link_init();
void link_pause_for_wifi();
void link_resume_espnow();
bool link_is_paused();

void link_send(uint8_t cmd, uint32_t arg1, uint32_t arg2, const char* msg);
void link_poll(bool range_geiger_on);
void link_push_chat(const char* from, const char* msg);
void link_reset_range_stats();

const link_stats_t&      link_get_stats();
const plus2_hud_card_t&  link_get_hud();
int                      link_get_peer_count();
bool                     link_get_peer(int idx, link_peer_t* out);

} // namespace plus2
