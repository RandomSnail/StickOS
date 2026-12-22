#pragma once

#include <cstddef>
#include <cstdint>

namespace stickos {

// 8 Hat2 digital channels (G1..G8) captured into PSRAM Capture Arena
constexpr size_t LOGIC_MAX_SAMPLES = 4096;

struct logic_capture_info_t {
    uint32_t sample_rate_hz;
    uint32_t sample_count;
    uint32_t transitions;
    uint8_t  live_mask;      // Current real-time bitmask of G1..G8
    bool     triggered;
};

bool ar_logic_init();
void ar_logic_configure_inputs();
uint8_t ar_logic_read_live_mask();

// Captures up to `count` samples (max 4096) at `rate_hz` (1000..200000 Hz), optional edge trigger
bool ar_logic_capture(uint32_t rate_hz, uint32_t count, bool wait_edge, uint32_t timeout_ms,
                      logic_capture_info_t* out_info);

// Copies downsampled/windowed trace bytes (bit 0 = G1 .. bit 7 = G8) into dst
size_t ar_logic_get_trace(uint8_t* dst, size_t max_len, size_t offset);

} // namespace stickos
