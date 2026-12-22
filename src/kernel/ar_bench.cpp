#include "ar_bench.h"

#include "kernel/ar_bus.h"

#include <cstring>

#include <driver/gpio.h>
#include <driver/ledc.h>
#include <driver/rmt_tx.h>
#include <driver/uart.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace stickos {

static const char* TAG = "ar_bench";

static adc_oneshot_unit_handle_t s_adc1 = nullptr;
static bool     s_pwm_active = false;
static uint8_t  s_pwm_gpio   = 0;
static bool     s_uart_open  = false;

static bool is_hat_gpio(uint8_t g) {
    return (g >= 1 && g <= 8);
}

static bool ensure_adc1(uint8_t gpio_num, adc_channel_t* out_ch) {
    if (!is_hat_gpio(gpio_num)) return false;
    // ESP32-S3: GPIO1..GPIO8 map directly to ADC1_CHANNEL_0..ADC1_CHANNEL_7
    *out_ch = static_cast<adc_channel_t>(gpio_num - 1);

    if (!s_adc1) {
        adc_oneshot_unit_init_cfg_t init_cfg{};
        init_cfg.unit_id  = ADC_UNIT_1;
        init_cfg.ulp_mode = ADC_ULP_MODE_DISABLE;
        if (adc_oneshot_new_unit(&init_cfg, &s_adc1) != ESP_OK) {
            s_adc1 = nullptr;
            return false;
        }
    }

    adc_oneshot_chan_cfg_t ch_cfg{};
    ch_cfg.bitwidth = ADC_BITWIDTH_12;
    ch_cfg.atten    = ADC_ATTEN_DB_12; // ~0..3100 mV linear range
    adc_oneshot_config_channel(s_adc1, *out_ch, &ch_cfg);
    return true;
}

int32_t ar_bench_adc_mv(uint8_t gpio_num) {
    adc_channel_t ch = ADC_CHANNEL_0;
    if (!ensure_adc1(gpio_num, &ch)) return -1;
    int raw = 0;
    if (adc_oneshot_read(s_adc1, ch, &raw) != ESP_OK) return -1;
    // Approximate calibrated mV (12-bit 0..4095 -> 0..3100 mV)
    return (raw * 3100) / 4095;
}

int ar_bench_adc_burst(uint8_t gpio_num, uint16_t* out_mv, int count, uint32_t delay_us) {
    if (!out_mv || count <= 0) return 0;
    if (count > 256) count = 256;
    adc_channel_t ch = ADC_CHANNEL_0;
    if (!ensure_adc1(gpio_num, &ch)) return 0;

    for (int i = 0; i < count; ++i) {
        int raw = 0;
        adc_oneshot_read(s_adc1, ch, &raw);
        out_mv[i] = static_cast<uint16_t>((raw * 3100) / 4095);
        if (delay_us > 0) esp_rom_delay_us(delay_us);
    }
    return count;
}

bool ar_bench_pwm_set(uint8_t gpio_num, uint32_t freq_hz, uint32_t duty_permille) {
    if (freq_hz == 0) {
        ar_bench_pwm_stop();
        return true;
    }
    if (!is_hat_gpio(gpio_num)) return false;
    if (freq_hz < 20) freq_hz = 20;
    if (freq_hz > 100000) freq_hz = 100000;
    if (duty_permille > 1000) duty_permille = 1000;

    // Pick bit resolution that fits freq_hz cleanly on 80 MHz APB clock
    ledc_timer_bit_t res = (freq_hz <= 2000) ? LEDC_TIMER_13_BIT :
                           ((freq_hz <= 25000) ? LEDC_TIMER_10_BIT : LEDC_TIMER_8_BIT);
    uint32_t max_duty = (1u << static_cast<uint32_t>(res)) - 1u;
    uint32_t duty_val = (duty_permille * max_duty) / 1000u;

    ledc_timer_config_t tcfg{};
    tcfg.speed_mode      = LEDC_LOW_SPEED_MODE;
    tcfg.duty_resolution = res;
    tcfg.timer_num       = LEDC_TIMER_2;
    tcfg.freq_hz         = freq_hz;
    tcfg.clk_cfg         = LEDC_AUTO_CLK;
    if (ledc_timer_config(&tcfg) != ESP_OK) return false;

    ledc_channel_config_t ccfg{};
    ccfg.gpio_num   = static_cast<int>(gpio_num);
    ccfg.speed_mode = LEDC_LOW_SPEED_MODE;
    ccfg.channel    = LEDC_CHANNEL_4;
    ccfg.intr_type  = LEDC_INTR_DISABLE;
    ccfg.timer_sel  = LEDC_TIMER_2;
    ccfg.duty       = duty_val;
    ccfg.hpoint     = 0;
    if (ledc_channel_config(&ccfg) != ESP_OK) return false;

    s_pwm_active = true;
    s_pwm_gpio   = gpio_num;
    return true;
}

void ar_bench_pwm_stop() {
    if (!s_pwm_active) return;
    ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_4, 0);
    s_pwm_active = false;
}

uint32_t ar_bench_freq_measure(uint8_t gpio_num, uint32_t window_ms, uint32_t* out_duty_pct) {
    if (!is_hat_gpio(gpio_num)) {
        if (out_duty_pct) *out_duty_pct = 0;
        return 0;
    }
    if (window_ms < 20)  window_ms = 20;
    if (window_ms > 250) window_ms = 250;

    gpio_num_t pin = static_cast<gpio_num_t>(gpio_num);
    gpio_config_t io{};
    io.pin_bit_mask = (1ULL << pin);
    io.mode         = GPIO_MODE_INPUT;
    io.pull_down_en = GPIO_PULLDOWN_ENABLE;
    gpio_config(&io);

    int64_t t_start = esp_timer_get_time();
    int64_t t_end   = t_start + static_cast<int64_t>(window_ms) * 1000LL;
    int last = gpio_get_level(pin);
    uint32_t rises = 0;
    uint32_t hi_cnt = 0;
    uint32_t tot_cnt = 0;

    while (esp_timer_get_time() < t_end) {
        int cur = gpio_get_level(pin);
        if (cur) hi_cnt++;
        tot_cnt++;
        if (last == 0 && cur == 1) rises++;
        last = cur;
    }

    int64_t elapsed_us = esp_timer_get_time() - t_start;
    if (out_duty_pct) {
        *out_duty_pct = tot_cnt > 0 ? ((hi_cnt * 100u) / tot_cnt) : 0u;
    }
    if (elapsed_us <= 0) return 0;
    return static_cast<uint32_t>((static_cast<uint64_t>(rises) * 1000000ULL) /
                                 static_cast<uint64_t>(elapsed_us));
}

bool ar_bench_ws2812_send(uint8_t gpio_num, const uint8_t* rgb_bytes, uint32_t num_leds) {
    if (!is_hat_gpio(gpio_num) || !rgb_bytes || num_leds == 0) return false;
    if (num_leds > 64) num_leds = 64;

    rmt_channel_handle_t tx_chan = nullptr;
    rmt_tx_channel_config_t cfg{};
    cfg.gpio_num          = static_cast<gpio_num_t>(gpio_num);
    cfg.clk_src           = RMT_CLK_SRC_DEFAULT;
    cfg.resolution_hz     = 10000000; // 10 MHz -> 100 ns per tick
    cfg.mem_block_symbols = 64;
    cfg.trans_queue_depth = 2;

    if (rmt_new_tx_channel(&cfg, &tx_chan) != ESP_OK) return false;

    rmt_encoder_handle_t copy_enc = nullptr;
    rmt_copy_encoder_config_t ec{};
    rmt_new_copy_encoder(&ec, &copy_enc);

    size_t n_syms = static_cast<size_t>(num_leds) * 24;
    auto* syms = static_cast<rmt_symbol_word_t*>(
        heap_caps_malloc(n_syms * sizeof(rmt_symbol_word_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
    );
    bool ok = false;
    if (syms) {
        size_t s = 0;
        for (uint32_t i = 0; i < num_leds; ++i) {
            // WS2812 expects G, R, B byte order
            uint8_t grb[3] = {rgb_bytes[i * 3 + 1], rgb_bytes[i * 3 + 0], rgb_bytes[i * 3 + 2]};
            for (int b = 0; b < 3; ++b) {
                for (int bit = 7; bit >= 0; --bit) {
                    bool one = (grb[b] >> bit) & 1u;
                    syms[s].level0    = 1;
                    syms[s].duration0 = one ? 8 : 4; // 800ns vs 400ns
                    syms[s].level1    = 0;
                    syms[s].duration1 = one ? 5 : 9; // 500ns vs 900ns
                    s++;
                }
            }
        }
        rmt_enable(tx_chan);
        rmt_transmit_config_t tc{};
        tc.loop_count = 0;
        if (rmt_transmit(tx_chan, copy_enc, syms, n_syms * sizeof(rmt_symbol_word_t), &tc) == ESP_OK) {
            rmt_tx_wait_all_done(tx_chan, 200);
            ok = true;
        }
        rmt_disable(tx_chan);
        heap_caps_free(syms);
    }

    rmt_del_encoder(copy_enc);
    rmt_del_channel(tx_chan);
    return ok;
}

bool ar_bench_uart_open(uint32_t baud) {
    if (s_uart_open) ar_bench_uart_close();
    if (baud < 1200 || baud > 921600) baud = 115200;

    uart_config_t ucfg{};
    ucfg.baud_rate  = static_cast<int>(baud);
    ucfg.data_bits  = UART_DATA_8_BITS;
    ucfg.parity     = UART_PARITY_DISABLE;
    ucfg.stop_bits  = UART_STOP_BITS_1;
    ucfg.flow_ctrl  = UART_HW_FLOWCTRL_DISABLE;
    ucfg.source_clk = UART_SCLK_DEFAULT;

    if (uart_driver_install(UART_NUM_2, 1024, 0, 0, nullptr, 0) != ESP_OK) return false;
    uart_param_config(UART_NUM_2, &ucfg);
    uart_set_pin(UART_NUM_2, PIN_HAT_UART_TX, PIN_HAT_UART_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    s_uart_open = true;
    ESP_LOGI(TAG, "Hat2 UART2 Terminal opened at %u baud (G43/G44)", static_cast<unsigned>(baud));
    return true;
}

int ar_bench_uart_read(uint8_t* out_buf, size_t max_len) {
    if (!s_uart_open || !out_buf || max_len == 0) return 0;
    int n = uart_read_bytes(UART_NUM_2, out_buf, static_cast<uint32_t>(max_len), 0);
    return n > 0 ? n : 0;
}

int ar_bench_uart_write(const uint8_t* data, size_t len) {
    if (!s_uart_open || !data || len == 0) return 0;
    return uart_write_bytes(UART_NUM_2, reinterpret_cast<const char*>(data), len);
}

void ar_bench_uart_close() {
    if (!s_uart_open) return;
    uart_driver_delete(UART_NUM_2);
    s_uart_open = false;
}

bool ar_bench_spiflash_read(uint8_t jedec3[3], uint32_t addr, uint8_t* out_buf, size_t len) {
    if (len > 128) len = 128;
    // Read JEDEC ID (0x9F) on Hat2 CS2=G2
    uint8_t id_tx[4] = {0x9F, 0, 0, 0}, id_rx[4]{};
    if (!ar_bus_spi_xfer(2, 2000000, 0, id_tx, id_rx, 4)) return false;
    if (jedec3) { jedec3[0] = id_rx[1]; jedec3[1] = id_rx[2]; jedec3[2] = id_rx[3]; }
    if ((id_rx[1] == 0x00 && id_rx[2] == 0x00) || (id_rx[1] == 0xFF && id_rx[2] == 0xFF)) {
        return false; // No 25xx SPI flash attached on CS2
    }

    if (out_buf && len > 0) {
        uint8_t tx[132]{}, rx[132]{};
        tx[0] = 0x03; // Standard Read Data
        tx[1] = static_cast<uint8_t>((addr >> 16) & 0xFF);
        tx[2] = static_cast<uint8_t>((addr >> 8) & 0xFF);
        tx[3] = static_cast<uint8_t>(addr & 0xFF);
        if (!ar_bus_spi_xfer(2, 2000000, 0, tx, rx, 4 + len)) return false;
        std::memcpy(out_buf, &rx[4], len);
    }
    return true;
}

void ar_bench_release_all() {
    ar_bench_pwm_stop();
    ar_bench_uart_close();
    if (s_adc1) {
        adc_oneshot_del_unit(s_adc1);
        s_adc1 = nullptr;
    }
}

} // namespace stickos
