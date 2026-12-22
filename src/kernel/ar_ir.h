#pragma once

#include <cstddef>
#include <cstdint>

namespace stickos {

enum class ir_proto_t : uint8_t {
    RAW = 0,
    NEC,
    NEC_REPEAT
};

struct ir_capture_t {
    ir_proto_t protocol;
    uint16_t   address;
    uint16_t   command;
    size_t     symbol_count;
    uint32_t   duration_us;
    uint16_t   first_mark_us;
    uint16_t   first_space_us;
    uint32_t   timestamp_ms;
};

struct ir_status_t {
    bool     rx_active;
    bool     amp_muted;
    uint32_t settle_time_ms;
    bool     line_stable_high;
    uint32_t total_captures;
    uint32_t rejected_noise;
};

void        ar_ir_init();
bool        ar_ir_rx_acquire();
void        ar_ir_rx_release();
bool        ar_ir_rx_poll(ir_capture_t* out);
size_t      ar_ir_get_last_raw(uint16_t* out_us, size_t max_count);
bool        ar_ir_tx_nec(uint16_t address, uint16_t command);
bool        ar_ir_tx_raw(const uint16_t* durations_us, size_t count);
ir_status_t ar_ir_get_status();

} // namespace stickos
