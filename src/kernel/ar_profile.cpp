#include "ar_profile.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace stickos {

static const char* TAG = "ar_profile";
static SemaphoreHandle_t s_mutex = nullptr;
static profile_t s_active = profile_t::MINIMAL;

// PSRAM retention canary (survives Tier 2 Light Sleep, resets on cold boot)
constexpr uint32_t CANARY_MAGIC = 0x571C05A5;
constexpr size_t   CANARY_WORDS = 256;
static uint32_t*   s_psram_canary = nullptr;

void ar_profile_init() {
    s_mutex = xSemaphoreCreateMutex();
    s_active = profile_t::MINIMAL;

    s_psram_canary = static_cast<uint32_t*>(
        heap_caps_malloc(CANARY_WORDS * sizeof(uint32_t), MALLOC_CAP_SPIRAM)
    );
    if (s_psram_canary) {
        for (size_t i = 0; i < CANARY_WORDS; ++i) {
            s_psram_canary[i] = CANARY_MAGIC ^ static_cast<uint32_t>(i * 0x9E3779B9u);
        }
        ESP_LOGI(TAG, "PSRAM canary allocated at %p (%u bytes)",
                 s_psram_canary, static_cast<unsigned>(CANARY_WORDS * sizeof(uint32_t)));
    } else {
        ESP_LOGE(TAG, "FAILED to allocate PSRAM canary! Check CONFIG_SPIRAM_MODE_OCT.");
    }

    auto m = ar_profile_get_mem();
    ESP_LOGI(TAG, "Internal SRAM: %u KB free / %u KB total (largest=%u KB)",
             static_cast<unsigned>(m.sram_free / 1024),
             static_cast<unsigned>(m.sram_total / 1024),
             static_cast<unsigned>(m.sram_largest / 1024));
    ESP_LOGI(TAG, "Octal PSRAM:   %u KB free / %u KB total (largest=%u KB)",
             static_cast<unsigned>(m.psram_free / 1024),
             static_cast<unsigned>(m.psram_total / 1024),
             static_cast<unsigned>(m.psram_largest / 1024));
}

bool ar_profile_acquire(profile_t target) {
    if (!s_mutex) return false;
    xSemaphoreTake(s_mutex, portMAX_DELAY);

    bool granted = false;
    if (s_active == target || s_active == profile_t::MINIMAL || target == profile_t::MINIMAL) {
        s_active = target;
        granted = true;
        ESP_LOGI(TAG, "Profile -> %s", ar_profile_name(target));
    } else {
        ESP_LOGW(TAG, "Profile conflict: requested %s while %s is active",
                 ar_profile_name(target), ar_profile_name(s_active));
    }

    xSemaphoreGive(s_mutex);
    return granted;
}

void ar_profile_release(profile_t current) {
    if (!s_mutex) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_active == current) {
        s_active = profile_t::MINIMAL;
        ESP_LOGI(TAG, "Profile released (%s -> MINIMAL)", ar_profile_name(current));
    }
    xSemaphoreGive(s_mutex);
}

profile_t ar_profile_current() {
    return s_active;
}

const char* ar_profile_name(profile_t p) {
    switch (p) {
        case profile_t::MINIMAL:    return "MINIMAL";
        case profile_t::IR_IO:      return "IR_IO";
        case profile_t::AUDIO_DSP:  return "AUDIO_DSP";
        case profile_t::WIRELESS:   return "WIRELESS";
        case profile_t::USB_GADGET: return "USB_GADGET";
        case profile_t::LOGIC_CAP:  return "LOGIC_CAP";
    }
    return "UNKNOWN";
}

const char* ar_profile_short(profile_t p) {
    switch (p) {
        case profile_t::MINIMAL:    return "MIN";
        case profile_t::IR_IO:      return "IR ";
        case profile_t::AUDIO_DSP:  return "AUD";
        case profile_t::WIRELESS:   return "NET";
        case profile_t::USB_GADGET: return "USB";
        case profile_t::LOGIC_CAP:  return "LOG";
    }
    return "???";
}

bool ar_profile_check_psram_canary() {
    if (!s_psram_canary) return false;
    for (size_t i = 0; i < CANARY_WORDS; ++i) {
        if (s_psram_canary[i] != (CANARY_MAGIC ^ static_cast<uint32_t>(i * 0x9E3779B9u))) {
            return false;
        }
    }
    return true;
}

mem_stats_t ar_profile_get_mem() {
    mem_stats_t m{};
    constexpr uint32_t INT_CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    m.sram_free     = heap_caps_get_free_size(INT_CAPS);
    m.sram_largest  = heap_caps_get_largest_free_block(INT_CAPS);
    m.sram_total    = heap_caps_get_total_size(INT_CAPS);

    m.psram_free    = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    m.psram_largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    m.psram_total   = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    m.psram_canary_ok = ar_profile_check_psram_canary();
    return m;
}

} // namespace stickos
