#pragma once

#include <cstddef>
#include <cstdint>

namespace stickos {

// ADC1 on Hat2 GPIOs G1..G8 (ESP32-S3 ADC1 CH0..CH7)
int32_t  ar_bench_adc_mv(uint8_t gpio_num);
int      ar_bench_adc_burst(uint8_t gpio_num, uint16_t* out_mv, int count, uint32_t delay_us);

// LEDC Hardware PWM (Servo 50Hz, LED 1kHz, PC Fan 25kHz, etc.)
// freq_hz == 0 stops PWM cleanly
bool     ar_bench_pwm_set(uint8_t gpio_num, uint32_t freq_hz, uint32_t duty_permille);
void     ar_bench_pwm_stop();

// Frequency & Duty-Cycle Counter on Hat2 G1..G8
uint32_t ar_bench_freq_measure(uint8_t gpio_num, uint32_t window_ms, uint32_t* out_duty_pct);

// WS2812B / NeoPixel RMT TX Driver (rgb_bytes = 3 bytes/LED in R,G,B order)
bool     ar_bench_ws2812_send(uint8_t gpio_num, const uint8_t* rgb_bytes, uint32_t num_leds);

// Hat2 Hardware UART Terminal (UART_NUM_2 on G43=TX, G44=RX)
bool     ar_bench_uart_open(uint32_t baud);
int      ar_bench_uart_read(uint8_t* out_buf, size_t max_len);
int      ar_bench_uart_write(const uint8_t* data, size_t len);
void     ar_bench_uart_close();

// 25xx SPI Flash JEDEC ID & Read on Hat2 CS2=G2
bool     ar_bench_spiflash_read(uint8_t jedec3[3], uint32_t addr, uint8_t* out_buf, size_t len);

// Release all active bench peripherals (called on app exit / Kill-Chord)
void     ar_bench_release_all();

} // namespace stickos
