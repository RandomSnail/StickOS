#include "ar_logic.h"

#include "kernel/ar_profile.h"

#include <cstring>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace stickos {

static const char* TAG = "ar_logic";

// Verified StickS3 Hat2-Bus GPIOs: G1..G8
static constexpr gpio_num_t LOGIC_PINS[8] = {
    GPIO_NUM_1, GPIO_NUM_2, GPIO_NUM_3, GPIO_NUM_4,
    GPIO_NUM_5, GPIO_NUM_6, GPIO_NUM_7, GPIO_NUM_8
};

static uint8_t* s_cap_buf     = nullptr; // Lives in 8 MB Octal PSRAM Capture Arena
static size_t   s_cap_len     = 0;
static bool     s_configured  = false;

bool ar_logic_init() {
    s_cap_buf = static_cast<uint8_t*>(
        heap_caps_calloc(LOGIC_MAX_SAMPLES, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    ESP_LOGI(TAG, "ar_logic ready (8-ch Hat2 G1..G8, PSRAM buf=%p, %u samples)",
             s_cap_buf, static_cast<unsigned>(LOGIC_MAX_SAMPLES));
    return s_cap_buf != nullptr;
}

void ar_logic_configure_inputs() {
    if (s_configured) return;
    uint64_t mask = 0;
    for (int i = 0; i < 8; ++i) {
        mask |= (1ULL << LOGIC_PINS[i]);
    }
    gpio_config_t io{};
    io.pin_bit_mask = mask;
    io.mode         = GPIO_MODE_INPUT;
    io.pull_up_en   = GPIO_PULLUP_ENABLE;
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io.intr_type    = GPIO_INTR_DISABLE;
    gpio_config(&io);
    s_configured = true;
}

uint8_t ar_logic_read_live_mask() {
    if (!s_configured) ar_logic_configure_inputs();
    uint8_t m = 0;
    for (int i = 0; i < 8; ++i) {
        if (gpio_get_level(LOGIC_PINS[i])) {
            m |= static_cast<uint8_t>(1u << i);
        }
    }
    return m;
}

bool ar_logic_capture(uint32_t rate_hz, uint32_t count, bool wait_edge, uint32_t timeout_ms,
                      logic_capture_info_t* out_info) {
    if (!s_cap_buf) return false;
    ar_logic_configure_inputs();

    if (count > LOGIC_MAX_SAMPLES) count = LOGIC_MAX_SAMPLES;
    if (count < 64) count = 64;
    if (rate_hz < 1000) rate_hz = 1000;
    if (rate_hz > 200000) rate_hz = 200000;

    uint32_t period_us = 1000000u / rate_hz;
    if (period_us < 5) period_us = 5;

    bool triggered = !wait_edge;
    uint8_t initial = ar_logic_read_live_mask();

    if (wait_edge) {
        int64_t t0 = esp_timer_get_time() / 1000;
        while ((esp_timer_get_time() / 1000 - t0) < static_cast<int64_t>(timeout_ms)) {
            if (ar_logic_read_live_mask() != initial) {
                triggered = true;
                break;
            }
            vTaskDelay(1);
        }
    }

    uint32_t transitions = 0;
    uint8_t prev = ar_logic_read_live_mask();
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t v = ar_logic_read_live_mask();
        s_cap_buf[i] = v;
        if (v != prev) {
            transitions++;
            prev = v;
        }
        esp_rom_delay_us(period_us);
    }

    s_cap_len = count;
    if (out_info) {
        out_info->sample_rate_hz = rate_hz;
        out_info->sample_count   = count;
        out_info->transitions    = transitions;
        out_info->live_mask      = ar_logic_read_live_mask();
        out_info->triggered      = triggered;
    }

    ESP_LOGI(TAG, "Captured %u samples @ %u Hz (triggered=%d, transitions=%u)",
             static_cast<unsigned>(count), static_cast<unsigned>(rate_hz),
             triggered ? 1 : 0, static_cast<unsigned>(transitions));
    return true;
}

size_t ar_logic_get_trace(uint8_t* dst, size_t max_len, size_t offset) {
    if (!s_cap_buf || !dst || offset >= s_cap_len) return 0;
    size_t avail = s_cap_len - offset;
    size_t n = (avail < max_len) ? avail : max_len;
    std::memcpy(dst, s_cap_buf + offset, n);
    return n;
}

} // namespace stickos
