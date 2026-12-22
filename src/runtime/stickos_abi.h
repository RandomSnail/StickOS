#pragma once

#include <cstdint>
#include "bsp/stickos_bsp.h"

namespace stickos {

// Display framebuffer geometry (ST7789P3 landscape: 240x135 RGB565 = 64,800 bytes)
constexpr int32_t STICKOS_FB_W     = 240;
constexpr int32_t STICKOS_FB_H     = 135;
constexpr size_t  STICKOS_FB_BYTES = STICKOS_FB_W * STICKOS_FB_H * 2;

// Bitmask returned by stickos_v1::input_poll()
constexpr uint32_t INPUT_KEY1_DOWN  = (1u << 0);
constexpr uint32_t INPUT_KEY2_DOWN  = (1u << 1);
constexpr uint32_t INPUT_KEY1_CLICK = (1u << 2);
constexpr uint32_t INPUT_KEY2_CLICK = (1u << 3);
constexpr uint32_t INPUT_KEY1_LONG  = (1u << 4);
constexpr uint32_t INPUT_KEY2_LONG  = (1u << 5);

bool stickos_abi_register();

// Updated by Core 0 input/IMU loop so Core 1 Wasm apps read fresh state lock-free
void stickos_abi_update_input(uint32_t down_mask, uint32_t event_mask);
void stickos_abi_update_imu(const bsp_imu_t& imu);
void stickos_abi_clear_latched_input();

} // namespace stickos
