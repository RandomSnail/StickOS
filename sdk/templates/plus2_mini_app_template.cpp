/**
 * M5StickC Plus2 OS v3.0 — Native Built-In Mini-App Template Snippet (ESP-IDF v5.4.2)
 *
 * TIP: For most mini-apps, write a shared `.wasm` cartridge (see APP_CREATION_GUIDE.md Part 1)
 * so it runs on BOTH M5StickS3 and M5StickC Plus2 OS v3.0 with zero reflashing!
 *
 * Use this native template only when you need direct ESP-IDF driver access.
 * Copy these 5 small blocks into `companion/sticklink_node_plus2/src/`
 * (`plus2_hw.h`, `plus2_hw.cpp`, and `main.cpp`) to add a built-in app that
 * integrates with the Launcher, StickLink v2 daemon, and StickOS Studio v2.3.
 */

// === 1. Register in plus2_hw.h & plus2_hw.cpp (keep APP_SETTINGS last!) ===
// In plus2_hw.h:
//   constexpr int BUILTIN_APP_COUNT = 13;
//   Add `APP_MY_TOOL = 11,` and bump `APP_SETTINGS = 12` in `enum BuiltinAppId`
// In plus2_hw.cpp:
//   Insert `"My Custom Tool",` right before `"Settings & App Mgr"` in BUILTIN_APP_TITLES[]
//   Update default `static uint32_t s_app_mask = 0x1FFFu;`

// === 2. App State Variables (inside anonymous namespace in main.cpp) ===
static uint32_t s_my_counter = 0;
static bool     s_my_toggle  = false;

// === 3. Renderer (240x135 flicker-free M5Canvas `s_fb` in main.cpp) ===
static void draw_app_my_tool() {
    draw_chrome("MY CUSTOM TOOL", "[A]Count [B]SendS3 [C]Home");

    s_fb.fillRoundRect(8, 24, 224, 54, 5, 0x0841);
    s_fb.setTextColor(0x07FF, 0x0841);
    s_fb.setCursor(16, 30);
    s_fb.print("LIVE COUNTER:");

    s_fb.setTextSize(3);
    s_fb.setTextColor(s_my_toggle ? TFT_GREEN : TFT_YELLOW, 0x0841);
    s_fb.setCursor(16, 46);
    s_fb.printf("%lu", (unsigned long)s_my_counter);
    s_fb.setTextSize(1);

    s_fb.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    s_fb.setCursor(8, 92);
    s_fb.printf("Bat: %d%% | Press [B] to ping StickS3", M5.Power.getBatteryLevel());
}

// === 4. Input Handler (add inside `app_main()`'s `else if` chain in main.cpp) ===
/*
        } else if (s_active_app == APP_MY_TOOL) {
            if (clickA) {
                s_my_counter++;
                s_my_toggle = !s_my_toggle;
                hw_tone(1200, 35);
            }
            if (clickB) {
                char msg[32];
                std::snprintf(msg, sizeof(msg), "MyTool Count=%lu", (unsigned long)s_my_counter);
                link_send(SL_CMD_TEXT, s_my_counter, 0, msg);
                hw_tone(1500, 45);
            }
*/

// === 5. Render Switch (add inside `switch (s_active_app)` at bottom of app_main()) ===
//         case APP_MY_TOOL: draw_app_my_tool(); break;
