/**
 * M5StickC Plus2 — Modular Mini-App Template Snippet
 *
 * Copy these 4 small blocks into `companion/sticklink_node_plus2/src/main.cpp`
 * to add a brand-new native app that automatically integrates with:
 *   - Plus2 3-button Launcher ([A] Open, [B] Next, [PWR/C] Home)
 *   - Background StickLink v2 ESP-NOW + Grove UART daemon
 *   - StickOS Studio -> Plus2 Companion (Add/Remove checkbox & Remote Launch!)
 */

// === 1. Register in APP_COUNT / APP_TITLES / enum AppId (keep APP_SETTINGS last!) ===
// constexpr int APP_COUNT = 13;
// Add "My Custom Tool" right before "Settings & App Mgr" in APP_TITLES[]
// Add `APP_MY_TOOL = 11,` and bump `APP_SETTINGS = 12`
// Update default `s_app_mask = 0x1FFFu;`

// === 2. App State Variables (inside anonymous namespace) ===
static uint32_t s_my_counter = 0;
static bool     s_my_toggle  = false;

// === 3. Renderer (240x135 flicker-free M5Canvas `s_fb`) ===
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

// === 4. Input Handler (add inside `loop()` `else if` chain) ===
/*
    } else if (s_active_app == APP_MY_TOOL) {
        if (clickA) {
            s_my_counter++;
            s_my_toggle = !s_my_toggle;
            if (s_prefs.volume > 0) M5.Speaker.tone(1200, 35);
        }
        if (clickB) {
            char msg[32];
            snprintf(msg, sizeof(msg), "MyTool Count=%lu", (unsigned long)s_my_counter);
            sl_send(SL_CMD_TEXT, s_my_counter, 0, msg);
            if (s_prefs.volume > 0) M5.Speaker.tone(1500, 45);
        }
*/

// === 5. Render Switch (add inside `switch (s_active_app)` at bottom of `loop()`) ===
//     case APP_MY_TOOL: draw_app_my_tool(); break;
