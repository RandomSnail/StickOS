#include "ar_ir.h"

#include "ar_profile.h"
#include "stickos_bsp.h"

#include <cmath>
#include <cstring>
#include <driver/gpio.h>
#include <driver/rmt_rx.h>
#include <driver/rmt_tx.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace stickos {

static const char* TAG = "ar_ir";

constexpr uint32_t IR_RMT_RESOLUTION_HZ = 1000000; // 1 tick = 1 us
constexpr size_t   IR_MAX_SYMBOLS       = 256;
constexpr uint32_t IR_MIN_SETTLE_MS     = 350;     // StickS3 GPIO 42 ghost-pulse suppression
constexpr uint32_t IR_MAX_SETTLE_MS     = 750;

static rmt_channel_handle_t s_rx_chan = nullptr;
static rmt_symbol_word_t*   s_rx_buf  = nullptr;
static QueueHandle_t        s_rx_queue = nullptr;
static ir_status_t          s_status{};
static bool                 s_speaker_was_on = false;
static uint16_t             s_last_raw_us[256]{};
static size_t               s_last_raw_cnt = 0;

static bool IRAM_ATTR ir_rx_done_cb(rmt_channel_handle_t channel,
                                    const rmt_rx_done_event_data_t* edata,
                                    void* user_data) {
    BaseType_t high_task_wakeup = pdFALSE;
    auto q = static_cast<QueueHandle_t>(user_data);
    xQueueSendFromISR(q, edata, &high_task_wakeup);
    return high_task_wakeup == pdTRUE;
}

static inline bool in_range(uint32_t val, uint32_t target, uint32_t tol) {
    return (val >= (target > tol ? target - tol : 0)) && (val <= target + tol);
}

static void decode_nec(const rmt_symbol_word_t* syms, size_t count, ir_capture_t* cap) {
    cap->protocol = ir_proto_t::RAW;
    cap->address  = 0;
    cap->command  = 0;

    if (count < 2) return;

    // Active-low IR receiver: mark is level0==0 (duration0), space is level1==1 (duration1)
    uint32_t hdr_mark  = syms[0].duration0;
    uint32_t hdr_space = syms[0].duration1;

    // NEC repeat frame: ~9000 us mark + ~2250 us space
    if (count <= 3 && in_range(hdr_mark, 9000, 900) && in_range(hdr_space, 2250, 450)) {
        cap->protocol = ir_proto_t::NEC_REPEAT;
        return;
    }

    // Standard NEC frame: header + 32 bits (+ trailing stop pulse)
    if (count < 33 || !in_range(hdr_mark, 9000, 900) || !in_range(hdr_space, 4500, 600)) {
        return;
    }

    uint32_t raw = 0;
    for (int i = 0; i < 32; ++i) {
        const auto& s = syms[i + 1];
        if (!in_range(s.duration0, 560, 260)) {
            return;
        }
        if (in_range(s.duration1, 1690, 380)) {
            raw |= (1UL << i);
        } else if (!in_range(s.duration1, 560, 260)) {
            return;
        }
    }

    uint8_t addr     = raw & 0xFF;
    uint8_t addr_inv = (raw >> 8) & 0xFF;
    uint8_t cmd      = (raw >> 16) & 0xFF;
    uint8_t cmd_inv  = (raw >> 24) & 0xFF;

    if (static_cast<uint8_t>(~cmd) == cmd_inv) {
        cap->protocol = ir_proto_t::NEC;
        cap->address  = (static_cast<uint8_t>(~addr) == addr_inv)
                        ? addr
                        : static_cast<uint16_t>((addr_inv << 8) | addr);
        cap->command  = cmd;
    }
}

static bool arm_rx_receive() {
    if (!s_rx_chan || !s_rx_buf) return false;
    rmt_receive_config_t rx_cfg{};
    rx_cfg.signal_range_min_ns = 1250;     // Filter glitches < 1.25 us
    rx_cfg.signal_range_max_ns = 12000000; // Idle timeout = 12 ms
    esp_err_t err = rmt_receive(s_rx_chan, s_rx_buf, IR_MAX_SYMBOLS * sizeof(rmt_symbol_word_t), &rx_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "rmt_receive failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

void ar_ir_init() {
    s_rx_queue = xQueueCreate(2, sizeof(rmt_rx_done_event_data_t));
    // Keep RMT DMA target in internal SRAM for deterministic ISR access
    s_rx_buf = static_cast<rmt_symbol_word_t*>(
        heap_caps_calloc(IR_MAX_SYMBOLS, sizeof(rmt_symbol_word_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
    );
    s_status = {};
    ESP_LOGI(TAG, "ar_ir initialized (RX=GPIO%d, TX=GPIO%d)", PIN_IR_RX, PIN_IR_TX);
}

bool ar_ir_rx_acquire() {
    if (s_status.rx_active) return true;

    if (!ar_profile_acquire(profile_t::IR_IO)) {
        return false;
    }

    // Step 1: Mute & disable AW8737 speaker amp so it cannot corrupt GPIO 42 IR RX
    s_speaker_was_on = bsp_speaker_is_enabled();
    bsp_speaker_set_enabled(false);
    s_status.amp_muted = true;

    // Step 2: Configure GPIO 42 with pull-up and wait through the StickS3 200-500ms inrush transient
    gpio_config_t io{};
    io.pin_bit_mask = (1ULL << PIN_IR_RX);
    io.mode         = GPIO_MODE_INPUT;
    io.pull_up_en   = GPIO_PULLUP_ENABLE;
    io.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io.intr_type    = GPIO_INTR_DISABLE;
    gpio_config(&io);

    int64_t t0_ms = esp_timer_get_time() / 1000;
    uint32_t stable_high_ms = 0;
    bool settled = false;

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(10));
        uint32_t elapsed = static_cast<uint32_t>((esp_timer_get_time() / 1000) - t0_ms);
        if (gpio_get_level(PIN_IR_RX) == 1) {
            stable_high_ms += 10;
        } else {
            stable_high_ms = 0;
        }

        if (elapsed >= IR_MIN_SETTLE_MS && stable_high_ms >= 50) {
            settled = true;
            s_status.settle_time_ms = elapsed;
            break;
        }
        if (elapsed >= IR_MAX_SETTLE_MS) {
            s_status.settle_time_ms = elapsed;
            ESP_LOGW(TAG, "GPIO%d did not reach 50ms continuous HIGH within %ums (level=%d)",
                     PIN_IR_RX, static_cast<unsigned>(elapsed), gpio_get_level(PIN_IR_RX));
            break;
        }
    }
    s_status.line_stable_high = settled;
    ESP_LOGI(TAG, "IR RX settle complete in %u ms (stable_high=%d)",
             static_cast<unsigned>(s_status.settle_time_ms), settled ? 1 : 0);

    // Step 3: Create & enable RMT RX channel
    rmt_rx_channel_config_t chan_cfg{};
    chan_cfg.gpio_num          = PIN_IR_RX;
    chan_cfg.clk_src           = RMT_CLK_SRC_DEFAULT;
    chan_cfg.resolution_hz     = IR_RMT_RESOLUTION_HZ;
    chan_cfg.mem_block_symbols = 128;
    chan_cfg.flags.with_dma    = false;

    esp_err_t err = rmt_new_rx_channel(&chan_cfg, &s_rx_chan);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "rmt_new_rx_channel failed: %s", esp_err_to_name(err));
        ar_profile_release(profile_t::IR_IO);
        if (s_speaker_was_on) bsp_speaker_set_enabled(true);
        s_status.amp_muted = false;
        return false;
    }

    rmt_rx_event_callbacks_t cbs{};
    cbs.on_recv_done = ir_rx_done_cb;
    rmt_rx_register_event_callbacks(s_rx_chan, &cbs, s_rx_queue);
    xQueueReset(s_rx_queue);
    rmt_enable(s_rx_chan);

    if (!arm_rx_receive()) {
        ar_ir_rx_release();
        return false;
    }

    s_status.rx_active = true;
    ESP_LOGI(TAG, "IR RX ARMED (AW8737 muted)");
    return true;
}

void ar_ir_rx_release() {
    if (s_rx_chan) {
        rmt_disable(s_rx_chan);
        rmt_del_channel(s_rx_chan);
        s_rx_chan = nullptr;
    }
    xQueueReset(s_rx_queue);
    s_status.rx_active = false;

    if (s_speaker_was_on) {
        bsp_speaker_set_enabled(true);
    }
    s_status.amp_muted = false;
    ar_profile_release(profile_t::IR_IO);
    ESP_LOGI(TAG, "IR RX RELEASED (AW8737 restored=%d)", s_speaker_was_on ? 1 : 0);
}

bool ar_ir_rx_poll(ir_capture_t* out) {
    if (!s_status.rx_active || !s_rx_queue || !out) return false;

    rmt_rx_done_event_data_t ev{};
    if (xQueueReceive(s_rx_queue, &ev, 0) != pdTRUE) {
        return false;
    }

    bool valid = false;
    if (ev.num_symbols >= 2) {
        uint32_t total_us = 0;
        for (size_t i = 0; i < ev.num_symbols; ++i) {
            total_us += ev.received_symbols[i].duration0 + ev.received_symbols[i].duration1;
        }

        // Ignore tiny sub-2ms ambient spikes
        if (total_us >= 2000) {
            *out = {};
            out->symbol_count   = ev.num_symbols;
            out->duration_us    = total_us;
            out->first_mark_us  = ev.received_symbols[0].duration0;
            out->first_space_us = ev.received_symbols[0].duration1;
            out->timestamp_ms   = static_cast<uint32_t>(esp_timer_get_time() / 1000);

            decode_nec(ev.received_symbols, ev.num_symbols, out);
            // Save alternating mark/space durations (us) for RAW replay
            s_last_raw_cnt = 0;
            for (size_t i = 0; i < ev.num_symbols && (s_last_raw_cnt + 2) <= 256; ++i) {
                uint16_t d0 = ev.received_symbols[i].duration0;
                uint16_t d1 = ev.received_symbols[i].duration1;
                if (d0 > 0) s_last_raw_us[s_last_raw_cnt++] = d0;
                if (d1 > 0) s_last_raw_us[s_last_raw_cnt++] = d1;
            }
            s_status.total_captures++;
            valid = true;

            ESP_LOGI(TAG, "IR Capture #%u: proto=%d addr=0x%04X cmd=0x%02X syms=%u dur=%uus",
                     static_cast<unsigned>(s_status.total_captures),
                     static_cast<int>(out->protocol),
                     out->address, out->command,
                     static_cast<unsigned>(out->symbol_count),
                     static_cast<unsigned>(out->duration_us));
        } else {
            s_status.rejected_noise++;
        }
    } else {
        s_status.rejected_noise++;
    }

    // Re-arm immediately for the next frame
    arm_rx_receive();
    return valid;
}

bool ar_ir_tx_nec(uint16_t address, uint16_t command) {
    // Pause RX briefly if active so we don't self-trigger
    bool was_rx = s_status.rx_active;
    if (was_rx) {
        ar_ir_rx_release();
    }

    rmt_channel_handle_t tx_chan = nullptr;
    rmt_tx_channel_config_t tx_cfg{};
    tx_cfg.gpio_num          = PIN_IR_TX;
    tx_cfg.clk_src           = RMT_CLK_SRC_DEFAULT;
    tx_cfg.resolution_hz     = IR_RMT_RESOLUTION_HZ;
    tx_cfg.mem_block_symbols = 64;
    tx_cfg.trans_queue_depth = 4;

    if (rmt_new_tx_channel(&tx_cfg, &tx_chan) != ESP_OK) {
        if (was_rx) ar_ir_rx_acquire();
        return false;
    }

    rmt_carrier_config_t carrier{};
    carrier.frequency_hz = 38000;
    carrier.duty_cycle   = 0.33f;
    rmt_apply_carrier(tx_chan, &carrier);

    rmt_encoder_handle_t copy_enc = nullptr;
    rmt_copy_encoder_config_t copy_cfg{};
    rmt_new_copy_encoder(&copy_cfg, &copy_enc);

    // Build NEC 32-bit symbol sequence (header + 32 bits + stop)
    rmt_symbol_word_t syms[34]{};
    syms[0].level0 = 1; syms[0].duration0 = 9000;
    syms[0].level1 = 0; syms[0].duration1 = 4500;

    uint8_t a_lo = address & 0xFF;
    uint8_t a_hi = (address > 0xFF) ? ((address >> 8) & 0xFF) : static_cast<uint8_t>(~a_lo);
    uint8_t c_lo = command & 0xFF;
    uint8_t c_hi = static_cast<uint8_t>(~c_lo);
    uint32_t frame = static_cast<uint32_t>(a_lo) |
                     (static_cast<uint32_t>(a_hi) << 8) |
                     (static_cast<uint32_t>(c_lo) << 16) |
                     (static_cast<uint32_t>(c_hi) << 24);

    for (int i = 0; i < 32; ++i) {
        bool bit = (frame >> i) & 1U;
        syms[i + 1].level0    = 1;
        syms[i + 1].duration0 = 560;
        syms[i + 1].level1    = 0;
        syms[i + 1].duration1 = bit ? 1690 : 560;
    }
    syms[33].level0 = 1; syms[33].duration0 = 560;
    syms[33].level1 = 0; syms[33].duration1 = 560;

    rmt_enable(tx_chan);
    rmt_transmit_config_t t_cfg{};
    t_cfg.loop_count = 0;
    esp_err_t err = rmt_transmit(tx_chan, copy_enc, syms, sizeof(syms), &t_cfg);
    if (err == ESP_OK) {
        rmt_tx_wait_all_done(tx_chan, 500);
        ESP_LOGI(TAG, "IR TX NEC sent (addr=0x%04X cmd=0x%02X)", address, command);
    }

    rmt_disable(tx_chan);
    rmt_del_encoder(copy_enc);
    rmt_del_channel(tx_chan);

    if (was_rx) {
        ar_ir_rx_acquire();
    }
    return err == ESP_OK;
}

size_t ar_ir_get_last_raw(uint16_t* out_us, size_t max_count) {
    size_t n = s_last_raw_cnt < max_count ? s_last_raw_cnt : max_count;
    if (out_us && n > 0) {
        std::memcpy(out_us, s_last_raw_us, n * sizeof(uint16_t));
    }
    return n;
}

bool ar_ir_tx_raw(const uint16_t* durations_us, size_t count) {
    if (!durations_us || count < 2) return false;
    if (count > 256) count = 256;

    bool was_rx = s_status.rx_active;
    if (was_rx) {
        ar_ir_rx_release();
    }

    rmt_channel_handle_t tx_chan = nullptr;
    rmt_tx_channel_config_t tx_cfg{};
    tx_cfg.gpio_num          = PIN_IR_TX;
    tx_cfg.clk_src           = RMT_CLK_SRC_DEFAULT;
    tx_cfg.resolution_hz     = IR_RMT_RESOLUTION_HZ;
    tx_cfg.mem_block_symbols = 128;
    tx_cfg.trans_queue_depth = 4;

    if (rmt_new_tx_channel(&tx_cfg, &tx_chan) != ESP_OK) {
        if (was_rx) ar_ir_rx_acquire();
        return false;
    }

    rmt_carrier_config_t carrier{};
    carrier.frequency_hz = 38000;
    carrier.duty_cycle   = 0.33f;
    rmt_apply_carrier(tx_chan, &carrier);

    rmt_encoder_handle_t copy_enc = nullptr;
    rmt_copy_encoder_config_t copy_cfg{};
    rmt_new_copy_encoder(&copy_cfg, &copy_enc);

    size_t sym_cnt = (count + 1) / 2;
    auto* syms = static_cast<rmt_symbol_word_t*>(
        heap_caps_calloc(sym_cnt, sizeof(rmt_symbol_word_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
    );
    esp_err_t err = ESP_ERR_NO_MEM;
    if (syms) {
        for (size_t i = 0; i < sym_cnt; ++i) {
            uint16_t m = durations_us[i * 2];
            uint16_t s = (i * 2 + 1 < count) ? durations_us[i * 2 + 1] : 500;
            if (m > 30000) m = 30000;
            if (s > 30000) s = 30000;
            if (m < 50)    m = 50;
            if (s < 50)    s = 50;
            syms[i].level0    = 1;
            syms[i].duration0 = m;
            syms[i].level1    = 0;
            syms[i].duration1 = s;
        }
        rmt_enable(tx_chan);
        rmt_transmit_config_t t_cfg{};
        t_cfg.loop_count = 0;
        err = rmt_transmit(tx_chan, copy_enc, syms, sym_cnt * sizeof(rmt_symbol_word_t), &t_cfg);
        if (err == ESP_OK) {
            rmt_tx_wait_all_done(tx_chan, 800);
            ESP_LOGI(TAG, "IR TX RAW sent (%u durations)", static_cast<unsigned>(count));
        }
        rmt_disable(tx_chan);
        heap_caps_free(syms);
    }

    rmt_del_encoder(copy_enc);
    rmt_del_channel(tx_chan);

    if (was_rx) {
        ar_ir_rx_acquire();
    }
    return err == ESP_OK;
}

ir_status_t ar_ir_get_status() {
    return s_status;
}

} // namespace stickos
