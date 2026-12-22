#pragma once

#include "stickos_bsp.h"
#include <cstdint>

namespace stickos {

enum class power_tier_t : uint8_t {
    TIER_0_ACTIVE      = 0, // 240 MHz, full brightness
    TIER_1_IDLE        = 1, // 40 MHz, dimmed backlight
    TIER_2_LIGHT_SLEEP = 2, // ESP32-S3 Light Sleep (PSRAM retained)
    TIER_3_DESK_SLEEP  = 3  // Deep sleep / M5PM1 power-down (state checkpointed in NVS)
};

struct power_state_t {
    power_tier_t tier;
    int          cpu_mhz;
    bool         auto_sleep_enabled;
    uint32_t     idle_sec;
    uint32_t     flat_still_sec;
    uint32_t     light_sleep_wakes;
    uint32_t     boot_count;
    int          saved_page;
};

void          ar_power_init();
void          ar_power_note_activity();
void          ar_power_update(const bsp_imu_t& imu, bool block_sleep);
void          ar_power_set_auto_sleep(bool enabled);
void          ar_power_save_checkpoint(int active_page);

bool          ar_power_enter_light_sleep();
void          ar_power_enter_desk_sleep(int active_page);

power_state_t ar_power_get_state();

} // namespace stickos
