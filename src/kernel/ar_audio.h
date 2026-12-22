#pragma once

#include <cstddef>
#include <cstdint>

namespace stickos {

struct audio_fft_t {
    uint8_t  bins[32];    // 32 frequency bands scaled 0..255
    uint16_t peak_hz;     // Dominant frequency in Hz
    int16_t  db_x10;      // Approximate dB SPL * 10 (e.g. 645 = 64.5 dB)
    uint16_t rms;         // Raw 16-bit PCM RMS amplitude
};

struct audio_pitch_t {
    float    freq_hz;     // Detected fundamental Hz (0 if silence/unvoiced)
    int16_t  cents;       // Offset from nearest chromatic note (-50..+50)
    int8_t   midi_note;   // MIDI note number (e.g., E2=40, A4=69), -1 if none
    uint16_t rms;         // Signal amplitude
};

bool ar_audio_init();
bool ar_audio_mic_start();
void ar_audio_mic_stop();
bool ar_audio_is_mic_active();

// Native Xtensa DSP functions called from Wasm cartridges
bool ar_audio_compute_fft(audio_fft_t* out);
bool ar_audio_compute_pitch(audio_pitch_t* out);

// Offline acoustic cadence/command trigger: returns 0 (none), 1, 2, or 3 pulses detected
int  ar_audio_poll_cadence(uint16_t threshold_rms, uint16_t* out_rms, int8_t* out_wave64);

void ar_audio_play_tone(uint16_t freq_hz, uint16_t duration_ms);

// Real 16-bit 16 kHz mono RIFF WAV voice memo recorder (/sd if mounted, else /flash)
bool     ar_audio_wav_start(const char* app_id, const char* filename);
int32_t  ar_audio_wav_pump(uint16_t* out_rms); // Returns total PCM bytes written (or -1 on cap/err)
uint32_t ar_audio_wav_stop();

} // namespace stickos
