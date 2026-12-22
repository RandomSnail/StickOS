#pragma once

#include <cstddef>
#include <cstdint>

namespace stickos {

enum class profile_t : uint8_t {
    MINIMAL = 0,
    IR_IO,
    AUDIO_DSP,
    WIRELESS,
    USB_GADGET,
    LOGIC_CAP
};

struct mem_stats_t {
    size_t sram_free;
    size_t sram_largest;
    size_t sram_total;
    size_t psram_free;
    size_t psram_largest;
    size_t psram_total;
    bool   psram_canary_ok;
};

void        ar_profile_init();
bool        ar_profile_acquire(profile_t target);
void        ar_profile_release(profile_t current);
profile_t   ar_profile_current();
const char* ar_profile_name(profile_t p);
const char* ar_profile_short(profile_t p);

mem_stats_t ar_profile_get_mem();
bool        ar_profile_check_psram_canary();

} // namespace stickos
