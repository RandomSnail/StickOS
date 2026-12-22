#pragma once

#include <cstddef>
#include <cstdint>

namespace stickos {

// StickOS 8 MB Octal PSRAM Arena Budgets (per AGENTS.md & PLAN.md)
constexpr size_t ARENA_SLOT_A_BYTES    = 2048u * 1024u; // 2.0 MB Foreground App
constexpr size_t ARENA_SLOT_B_BYTES    = 1536u * 1024u; // 1.5 MB Suspended App
constexpr size_t ARENA_AUDIO_DSP_BYTES = 1536u * 1024u; // 1.5 MB Audio / DSP
constexpr size_t ARENA_CAPTURE_BYTES   = 2560u * 1024u; // 2.5 MB Logic / RF Capture
constexpr size_t ARENA_KERNEL_BYTES    =  512u * 1024u; // 0.5 MB Kernel PSRAM Heap

// WAMR custom PSRAM allocator callbacks (zero app heap in internal DRAM)
void* wamr_psram_malloc(unsigned int size);
void* wamr_psram_realloc(void* ptr, unsigned int size);
void  wamr_psram_free(void* ptr);

struct psram_arena_stats_t {
    uint32_t active_allocs;
    size_t   total_alloc_calls;
    size_t   psram_free;
    size_t   sram_free;
};

psram_arena_stats_t psram_arenas_get_stats();

} // namespace stickos
