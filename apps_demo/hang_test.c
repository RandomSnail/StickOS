#include "stickos_v1.h"

// Intentional infinite-loop test cartridge to verify Core 0 Kill-Chord
// (Hold KEY1 + KEY2 for 1.5s -> wasm_runtime_terminate -> clean launcher return)
static volatile uint32_t sink = 0;

STICKOS_EXPORT("app_init")
void app_init(void) {
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, rgb565(90, 0, 0));
    gfx_rect(0, 0, STICKOS_FB_W, 20, COL_RED);
    gfx_text(12, 6, "HANG TEST (INFINITE LOOP)", COL_WHITE, COL_RED);

    gfx_text(10, 38, "Core 1 WAMR is now FROZEN", COL_YELLOW, rgb565(90, 0, 0));
    gfx_text(10, 54, "inside while(1) {} loop!", COL_WHITE, rgb565(90, 0, 0));

    gfx_rect(10, 78, 220, 40, COL_BLACK);
    gfx_text(18, 86, "HOLD [KEY1 + KEY2] 1.5s", COL_CYAN, COL_BLACK);
    gfx_text(18, 102, "to trigger Core 0 Kill!", COL_GREEN, COL_BLACK);

    gfx_present();
    sys_log("hang_test.wasm entering intentional infinite loop...");
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    // Never calls sys_yield()! Only Core 0 wasm_runtime_terminate() can kill this.
    while (1) {
        sink++;
    }
}
