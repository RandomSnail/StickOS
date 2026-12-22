#include "psram_arenas.h"

#include <atomic>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_log.h>

namespace stickos {

static const char* TAG = "psram_arenas";
static std::atomic<uint32_t> s_active_allocs{0};
static std::atomic<size_t>   s_total_calls{0};

// 16-byte header guarantees >=16-byte alignment (WAMR ems_gc requires 8-byte alignment)
struct alignas(16) psram_hdr_t {
    uint32_t magic;
    uint32_t size;
    uint64_t reserved;
};
constexpr uint32_t PSRAM_HDR_MAGIC = 0x57A31600u;

void* wamr_psram_malloc(unsigned int size) {
    if (size == 0) size = 1;
    size_t total = sizeof(psram_hdr_t) + static_cast<size_t>(size);
    auto* hdr = static_cast<psram_hdr_t*>(
        heap_caps_aligned_alloc(16, total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
    );
    if (!hdr) {
        ESP_LOGE(TAG, "PSRAM aligned_alloc(%u) FAILED!", size);
        return nullptr;
    }
    hdr->magic = PSRAM_HDR_MAGIC;
    hdr->size  = size;
    s_active_allocs.fetch_add(1, std::memory_order_relaxed);
    s_total_calls.fetch_add(1, std::memory_order_relaxed);
    return reinterpret_cast<uint8_t*>(hdr) + sizeof(psram_hdr_t);
}

void* wamr_psram_realloc(void* ptr, unsigned int size) {
    if (!ptr) {
        return wamr_psram_malloc(size);
    }
    if (size == 0) {
        wamr_psram_free(ptr);
        return nullptr;
    }
    auto* old_hdr = reinterpret_cast<psram_hdr_t*>(
        reinterpret_cast<uint8_t*>(ptr) - sizeof(psram_hdr_t)
    );
    uint32_t old_size = (old_hdr->magic == PSRAM_HDR_MAGIC) ? old_hdr->size : 0;

    void* next = wamr_psram_malloc(size);
    if (!next) return nullptr;

    uint32_t copy_len = (old_size < size) ? old_size : size;
    if (copy_len > 0) {
        std::memcpy(next, ptr, copy_len);
    }
    wamr_psram_free(ptr);
    return next;
}

void wamr_psram_free(void* ptr) {
    if (!ptr) return;
    auto* hdr = reinterpret_cast<psram_hdr_t*>(
        reinterpret_cast<uint8_t*>(ptr) - sizeof(psram_hdr_t)
    );
    hdr->magic = 0;
    heap_caps_free(hdr);
    s_active_allocs.fetch_sub(1, std::memory_order_relaxed);
}

psram_arena_stats_t psram_arenas_get_stats() {
    psram_arena_stats_t st{};
    st.active_allocs     = s_active_allocs.load(std::memory_order_relaxed);
    st.total_alloc_calls = s_total_calls.load(std::memory_order_relaxed);
    st.psram_free        = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    st.sram_free         = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return st;
}

} // namespace stickos
