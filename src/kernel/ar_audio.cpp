#include "ar_audio.h"

#include "bsp/stickos_bsp.h"
#include "kernel/ar_profile.h"
#include "vfs/ar_vfs.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <M5Unified.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

namespace stickos {

static const char* TAG = "ar_audio";

constexpr uint32_t AUDIO_SAMPLE_RATE = 16000;
constexpr size_t   FFT_N             = 256;
constexpr size_t   PITCH_N           = 512;

static bool     s_mic_active = false;
static bool     s_spk_was_on = false;
static int16_t* s_pcm_buf    = nullptr; // Allocated in 8 MB Octal PSRAM Audio Arena
static float*   s_fft_re     = nullptr;
static float*   s_fft_im     = nullptr;
static float    s_hann[FFT_N]{};

// Offline acoustic cadence detector state (1/2/3 sharp vocal/clap syllables within 900ms)
static bool     s_in_burst      = false;
static int      s_burst_count   = 0;
static int64_t  s_last_burst_ms = 0;

bool ar_audio_init() {
    // Keep 1 KB I2S PCM capture buffer in internal DMA-capable RAM; FFT scratch in Octal PSRAM
    s_pcm_buf = static_cast<int16_t*>(
        heap_caps_calloc(PITCH_N, sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)
    );
    s_fft_re = static_cast<float*>(
        heap_caps_calloc(FFT_N, sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    s_fft_im = static_cast<float*>(
        heap_caps_calloc(FFT_N, sizeof(float), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );

    constexpr float PI2 = 6.28318530718f;
    for (size_t i = 0; i < FFT_N; ++i) {
        s_hann[i] = 0.5f * (1.0f - std::cos(PI2 * static_cast<float>(i) / static_cast<float>(FFT_N - 1)));
    }

    ESP_LOGI(TAG, "ar_audio ready (PSRAM Audio Arena: PCM=%p, SR=%u Hz)",
             s_pcm_buf, static_cast<unsigned>(AUDIO_SAMPLE_RATE));
    return (s_pcm_buf && s_fft_re && s_fft_im);
}

bool ar_audio_mic_start() {
    if (s_mic_active) return true;
    if (!ar_profile_acquire(profile_t::AUDIO_DSP)) {
        return false;
    }

    // ES8311 on StickS3 is half-duplex: cleanly stop speaker before starting MEMS mic
    s_spk_was_on = bsp_speaker_is_enabled();
    bsp_speaker_set_enabled(false);

    auto mcfg = M5.Mic.config();
    mcfg.sample_rate        = AUDIO_SAMPLE_RATE;
    mcfg.stereo             = false;
    mcfg.magnification      = 16; // Boost MEMS mic gain for crisp room FFT & tuner pickup
    mcfg.noise_filter_level = 0;
    M5.Mic.config(mcfg);

    if (!M5.Mic.begin()) {
        ESP_LOGE(TAG, "M5.Mic.begin() failed!");
        if (s_spk_was_on) bsp_speaker_set_enabled(true);
        ar_profile_release(profile_t::AUDIO_DSP);
        return false;
    }

    s_mic_active  = true;
    s_in_burst    = false;
    s_burst_count = 0;
    ESP_LOGI(TAG, "ES8311 MEMS Mic STARTED (%u Hz)", static_cast<unsigned>(AUDIO_SAMPLE_RATE));
    return true;
}

void ar_audio_mic_stop() {
    if (!s_mic_active) return;
    M5.Mic.end();
    s_mic_active = false;
    if (s_spk_was_on) {
        bsp_speaker_set_enabled(true);
    }
    ar_profile_release(profile_t::AUDIO_DSP);
    ESP_LOGI(TAG, "ES8311 MEMS Mic STOPPED");
}

bool ar_audio_is_mic_active() {
    return s_mic_active;
}

// Fast in-place iterative Radix-2 Cooley-Tukey FFT (N=256)
static void fft_radix2(float* re, float* im, size_t n) {
    size_t j = 0;
    for (size_t i = 0; i < n; ++i) {
        if (i < j) {
            float tr = re[i]; re[i] = re[j]; re[j] = tr;
            float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
        size_t m = n >> 1;
        while (m >= 1 && j >= m) {
            j -= m;
            m >>= 1;
        }
        j += m;
    }

    constexpr float PI = 3.14159265359f;
    for (size_t len = 2; len <= n; len <<= 1) {
        float ang = -2.0f * PI / static_cast<float>(len);
        float wlen_r = std::cos(ang);
        float wlen_i = std::sin(ang);
        for (size_t i = 0; i < n; i += len) {
            float wr = 1.0f, wi = 0.0f;
            size_t half = len >> 1;
            for (size_t k = 0; k < half; ++k) {
                size_t u = i + k;
                size_t v = u + half;
                float vr = re[v] * wr - im[v] * wi;
                float vi = re[v] * wi + im[v] * wr;
                re[v] = re[u] - vr;
                im[v] = im[u] - vi;
                re[u] += vr;
                im[u] += vi;
                float nwr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = nwr;
            }
        }
    }
}

static bool record_blocking(int16_t* dst, size_t samples) {
    if (!M5.Mic.record(dst, samples, AUDIO_SAMPLE_RATE)) {
        return false;
    }
    uint32_t guard = 0;
    while (M5.Mic.isRecording() && guard++ < 150) {
        vTaskDelay(1);
    }
    return !M5.Mic.isRecording();
}

bool ar_audio_compute_fft(audio_fft_t* out) {
    if (!s_mic_active || !s_pcm_buf || !out) return false;
    if (!record_blocking(s_pcm_buf, FFT_N)) {
        return false;
    }

    // Remove DC offset & compute RMS
    int64_t sum = 0;
    for (size_t i = 0; i < FFT_N; ++i) sum += s_pcm_buf[i];
    float mean = static_cast<float>(sum) / static_cast<float>(FFT_N);

    double sq = 0.0;
    for (size_t i = 0; i < FFT_N; ++i) {
        float v = static_cast<float>(s_pcm_buf[i]) - mean;
        sq += static_cast<double>(v) * static_cast<double>(v);
        s_fft_re[i] = v * s_hann[i];
        s_fft_im[i] = 0.0f;
    }

    float rms = static_cast<float>(std::sqrt(sq / static_cast<double>(FFT_N)));
    out->rms = static_cast<uint16_t>(rms > 32767.0f ? 32767.0f : rms);
    float db = (rms > 1.0f) ? (20.0f * std::log10(rms / 32768.0f) + 96.0f) : 20.0f;
    if (db < 20.0f) db = 20.0f;
    if (db > 110.0f) db = 110.0f;
    out->db_x10 = static_cast<int16_t>(db * 10.0f);

    fft_radix2(s_fft_re, s_fft_im, FFT_N);

    // Find peak bin (bins 2..127 -> 125 Hz .. 7937 Hz)
    float max_mag = 0.0f;
    size_t peak_bin = 0;
    float mags[FFT_N / 2];
    for (size_t k = 1; k < FFT_N / 2; ++k) {
        float m = std::sqrt(s_fft_re[k] * s_fft_re[k] + s_fft_im[k] * s_fft_im[k]) / (FFT_N * 0.5f);
        mags[k] = m;
        if (k >= 2 && m > max_mag) {
            max_mag = m;
            peak_bin = k;
        }
    }
    out->peak_hz = (max_mag > 12.0f)
        ? static_cast<uint16_t>((peak_bin * AUDIO_SAMPLE_RATE) / FFT_N)
        : 0;

    // Pack 127 bins logarithmically into 32 display bands (0..255)
    for (int b = 0; b < 32; ++b) {
        size_t k0 = static_cast<size_t>(std::pow(126.0f, static_cast<float>(b) / 32.0f));
        size_t k1 = static_cast<size_t>(std::pow(126.0f, static_cast<float>(b + 1) / 32.0f));
        if (k0 < 1) k0 = 1;
        if (k1 <= k0) k1 = k0 + 1;
        if (k1 >= FFT_N / 2) k1 = (FFT_N / 2) - 1;

        float peak_band = 0.0f;
        for (size_t k = k0; k <= k1; ++k) {
            if (mags[k] > peak_band) peak_band = mags[k];
        }
        float scaled = std::log1pf(peak_band * 0.25f) * 42.0f;
        if (scaled > 255.0f) scaled = 255.0f;
        out->bins[b] = static_cast<uint8_t>(scaled);
    }
    return true;
}

bool ar_audio_compute_pitch(audio_pitch_t* out) {
    if (!s_mic_active || !s_pcm_buf || !out) return false;
    *out = {};
    out->midi_note = -1;

    if (!record_blocking(s_pcm_buf, PITCH_N)) {
        return false;
    }

    int64_t sum = 0;
    for (size_t i = 0; i < PITCH_N; ++i) sum += s_pcm_buf[i];
    float mean = static_cast<float>(sum) / static_cast<float>(PITCH_N);

    double energy = 0.0;
    for (size_t i = 0; i < PITCH_N; ++i) {
        float v = static_cast<float>(s_pcm_buf[i]) - mean;
        s_pcm_buf[i] = static_cast<int16_t>(v);
        energy += static_cast<double>(v) * static_cast<double>(v);
    }
    float rms = static_cast<float>(std::sqrt(energy / static_cast<double>(PITCH_N)));
    out->rms = static_cast<uint16_t>(rms > 32767.0f ? 32767.0f : rms);

    if (rms < 120.0f) {
        return true; // Too quiet for reliable pitch
    }

    // Normalized autocorrelation (YIN-style difference) for lags 18..240 (~67 Hz .. 888 Hz)
    constexpr int MIN_LAG = 18;
    constexpr int MAX_LAG = 240;
    float best_corr = 0.0f;
    int   best_lag  = 0;
    float corr_arr[MAX_LAG + 2]{};

    for (int lag = MIN_LAG; lag <= MAX_LAG; ++lag) {
        double num = 0.0, d1 = 0.0, d2 = 0.0;
        for (size_t i = 0; i < PITCH_N - MAX_LAG; ++i) {
            float a = static_cast<float>(s_pcm_buf[i]);
            float b = static_cast<float>(s_pcm_buf[i + lag]);
            num += a * b;
            d1  += a * a;
            d2  += b * b;
        }
        float c = (d1 > 1.0 && d2 > 1.0) ? static_cast<float>(num / std::sqrt(d1 * d2)) : 0.0f;
        corr_arr[lag] = c;
        if (c > best_corr) {
            best_corr = c;
            best_lag  = lag;
        }
    }

    if (best_corr < 0.52f || best_lag <= MIN_LAG || best_lag >= MAX_LAG) {
        return true;
    }

    // Parabolic interpolation around best_lag for sub-sample precision
    float y0 = corr_arr[best_lag - 1];
    float y1 = corr_arr[best_lag];
    float y2 = corr_arr[best_lag + 1];
    float denom = (2.0f * (y0 - 2.0f * y1 + y2));
    float delta = (std::fabs(denom) > 1e-6f) ? ((y0 - y2) / denom) : 0.0f;
    float exact_lag = static_cast<float>(best_lag) + delta;

    float freq = static_cast<float>(AUDIO_SAMPLE_RATE) / exact_lag;
    out->freq_hz = freq;

    float midi_f = 69.0f + 12.0f * std::log2(freq / 440.0f);
    int   midi_i = static_cast<int>(std::round(midi_f));
    out->midi_note = static_cast<int8_t>(midi_i);
    out->cents     = static_cast<int16_t>(std::round((midi_f - static_cast<float>(midi_i)) * 100.0f));
    return true;
}

int ar_audio_poll_cadence(uint16_t threshold_rms, uint16_t* out_rms, int8_t* out_wave64) {
    if (!s_mic_active || !s_pcm_buf) return 0;
    if (!record_blocking(s_pcm_buf, FFT_N)) {
        return 0;
    }

    int64_t sum = 0;
    for (size_t i = 0; i < FFT_N; ++i) sum += s_pcm_buf[i];
    float mean = static_cast<float>(sum) / static_cast<float>(FFT_N);

    double sq = 0.0;
    for (size_t i = 0; i < FFT_N; ++i) {
        float v = static_cast<float>(s_pcm_buf[i]) - mean;
        sq += static_cast<double>(v) * static_cast<double>(v);
        if (out_wave64 && (i & 3) == 0) {
            int s = static_cast<int>(v / 128.0f);
            if (s > 127) s = 127;
            if (s < -127) s = -127;
            out_wave64[i >> 2] = static_cast<int8_t>(s);
        }
    }

    uint16_t rms = static_cast<uint16_t>(std::sqrt(sq / static_cast<double>(FFT_N)));
    if (out_rms) *out_rms = rms;

    int64_t now_ms = esp_timer_get_time() / 1000;
    uint16_t low_thresh = threshold_rms / 2;

    if (!s_in_burst && rms >= threshold_rms) {
        if (now_ms - s_last_burst_ms >= 110) { // Debounce syllables/claps
            s_in_burst = true;
            s_burst_count++;
            if (s_burst_count > 3) s_burst_count = 3;
            s_last_burst_ms = now_ms;
        }
    } else if (s_in_burst && rms <= low_thresh) {
        s_in_burst = false;
    }

    // Once quiet for 650 ms after a burst sequence, emit the command count (1, 2, or 3)
    if (s_burst_count > 0 && !s_in_burst && (now_ms - s_last_burst_ms) >= 650) {
        int cmd = s_burst_count;
        s_burst_count = 0;
        ESP_LOGI(TAG, "Offline acoustic cadence detected: %d pulse(s)", cmd);
        return cmd;
    }
    return 0;
}

void ar_audio_play_tone(uint16_t freq_hz, uint16_t duration_ms) {
    bool was_mic = s_mic_active;
    if (was_mic) ar_audio_mic_stop();

    if (!bsp_speaker_is_enabled()) {
        bsp_speaker_set_enabled(true);
    }
    M5.Speaker.tone(freq_hz, duration_ms);
    vTaskDelay(pdMS_TO_TICKS(duration_ms + 15));

    if (was_mic) ar_audio_mic_start();
}

// --- Real RIFF WAV Voice Memo Recorder (16 kHz, 16-bit signed PCM, mono) ---
static FILE*    s_wav_fp     = nullptr;
static uint32_t s_wav_bytes  = 0;
static uint32_t s_wav_max    = 0;

static void write_u32_le(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

static void write_u16_le(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

bool ar_audio_wav_start(const char* app_id, const char* filename) {
    if (s_wav_fp) ar_audio_wav_stop();
    if (!app_id || !app_id[0] || !filename || !filename[0]) return false;
    if (!ar_audio_mic_start()) return false;

    auto vinfo = ar_vfs_get_info();
    const char* root = vinfo.sd_mounted ? "/sd/data" : "/flash/data";
    char dir[96], path[144];
    mkdir(root, 0775);
    std::snprintf(dir, sizeof(dir), "%s/%s", root, app_id);
    mkdir(dir, 0775);
    std::snprintf(path, sizeof(path), "%s/%s", dir, filename);

    s_wav_fp = std::fopen(path, "wb");
    if (!s_wav_fp) {
        ESP_LOGE(TAG, "WAV open failed: %s", path);
        return false;
    }

    uint8_t hdr[44]{};
    std::memcpy(hdr + 0,  "RIFF", 4);
    write_u32_le(hdr + 4,  36);
    std::memcpy(hdr + 8,  "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    write_u32_le(hdr + 16, 16);
    write_u16_le(hdr + 20, 1); // PCM
    write_u16_le(hdr + 22, 1); // Mono
    write_u32_le(hdr + 24, AUDIO_SAMPLE_RATE);
    write_u32_le(hdr + 28, AUDIO_SAMPLE_RATE * 2);
    write_u16_le(hdr + 32, 2);
    write_u16_le(hdr + 34, 16);
    std::memcpy(hdr + 36, "data", 4);
    write_u32_le(hdr + 40, 0);
    std::fwrite(hdr, 1, 44, s_wav_fp);

    s_wav_bytes = 0;
    s_wav_max   = vinfo.sd_mounted ? (2u * 1024u * 1024u) : (128u * 1024u);
    ESP_LOGI(TAG, "WAV recording started: %s (cap=%u KB)", path, static_cast<unsigned>(s_wav_max / 1024));
    return true;
}

int32_t ar_audio_wav_pump(uint16_t* out_rms) {
    if (!s_wav_fp || !s_mic_active || !s_pcm_buf) return -1;
    if (s_wav_bytes >= s_wav_max) return -1;

    if (!record_blocking(s_pcm_buf, PITCH_N)) return static_cast<int32_t>(s_wav_bytes);

    int64_t sum = 0;
    for (size_t i = 0; i < PITCH_N; ++i) sum += s_pcm_buf[i];
    int32_t mean = static_cast<int32_t>(sum / static_cast<int64_t>(PITCH_N));
    double sq = 0.0;
    for (size_t i = 0; i < PITCH_N; ++i) {
        int32_t v = static_cast<int32_t>(s_pcm_buf[i]) - mean;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        s_pcm_buf[i] = static_cast<int16_t>(v);
        sq += static_cast<double>(v) * static_cast<double>(v);
    }
    if (out_rms) *out_rms = static_cast<uint16_t>(std::sqrt(sq / static_cast<double>(PITCH_N)));

    size_t chunk_bytes = PITCH_N * sizeof(int16_t);
    size_t w = std::fwrite(s_pcm_buf, 1, chunk_bytes, s_wav_fp);
    s_wav_bytes += static_cast<uint32_t>(w);
    return static_cast<int32_t>(s_wav_bytes);
}

uint32_t ar_audio_wav_stop() {
    uint32_t total = s_wav_bytes;
    if (s_wav_fp) {
        uint8_t sz[4];
        std::fseek(s_wav_fp, 4, SEEK_SET);
        write_u32_le(sz, total + 36u);
        std::fwrite(sz, 1, 4, s_wav_fp);
        std::fseek(s_wav_fp, 40, SEEK_SET);
        write_u32_le(sz, total);
        std::fwrite(sz, 1, 4, s_wav_fp);
        std::fclose(s_wav_fp);
        s_wav_fp = nullptr;
        ESP_LOGI(TAG, "WAV recording stopped (%u bytes PCM)", static_cast<unsigned>(total));
    }
    if (s_mic_active) ar_audio_mic_stop();
    s_wav_bytes = 0;
    return total;
}

} // namespace stickos
