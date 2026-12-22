#include <atomic>
#include <cstdio>
#include <cstring>

#include <M5Unified.h>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "bsp/stickos_bsp.h"
#include "kernel/ar_audio.h"
#include "kernel/ar_bus.h"
#include "kernel/ar_ir.h"
#include "kernel/ar_logic.h"
#include "kernel/ar_power.h"
#include "kernel/ar_profile.h"
#include "kernel/ar_usb.h"
#include "runtime/psram_arenas.h"
#include "runtime/stickos_abi.h"
#include "runtime/wasm_cartridge.h"
#include "vfs/ar_vfs.h"

using namespace stickos;

static const char* TAG = "stickos_main";

enum class ui_mode_t : uint8_t {
    LAUNCHER = 0,
    WASM_APP,
    SETTINGS,
    DIAGNOSTICS
};

constexpr int SETTINGS_ITEMS = 9;
constexpr int DIAG_PAGES     = 5;
constexpr int VISIBLE_ROWS   = 5;

static ui_mode_t    s_mode = ui_mode_t::LAUNCHER;
static int          s_menu_idx = 0;
static int          s_set_idx  = 0;
static int          s_diag_page = 0;
static ir_capture_t s_last_ir{};
static bool         s_has_ir = false;
static char         s_toast[64] = "StickOS v2.1 Ready";
static uint32_t     s_toast_until_ms = 0;
static int64_t      s_last_tilt_ms = 0;

// Kill-chord, exit-hold & double-tap tracking on Core 0
static int64_t      s_chord_start_ms  = 0;
static bool         s_chord_fired     = false;
static int64_t      s_b_hold_start_ms = 0;
static bool         s_b_hold_fired    = false;
static int64_t      s_last_b_click_ms = 0;

// Remote launch request posted from Core 0 WebUSB Studio task
static char              s_remote_launch_id[32]{};
static std::atomic<bool> s_remote_launch_pending{false};
static SemaphoreHandle_t s_canvas_mux = nullptr;

static M5Canvas s_canvas(&M5.Display);

static void set_toast(const char* msg, uint32_t duration_ms = 2600) {
    std::snprintf(s_toast, sizeof(s_toast), "%s", msg);
    s_toast_until_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000) + duration_ms;
}

static bool launch_vfs_app_by_id(const char* app_id) {
    ar_vfs_refresh_apps();
    const auto* entry = ar_vfs_find_app(app_id);
    if (!entry) {
        ESP_LOGW(TAG, "App '%s' not found in /apps/", app_id);
        return false;
    }
    if (ar_ir_get_status().rx_active) {
        ar_ir_rx_release();
    }
    if (wasm_cartridge_launch_vfs(entry->id, entry->name, entry->wasm_path)) {
        s_mode = ui_mode_t::WASM_APP;
        return true;
    }
    set_toast("Wasm Load Failed!");
    return false;
}

// Callback from ar_usb (Studio WebUSB)
static bool on_usb_remote_launch(const char* app_id) {
    if (!app_id || !app_id[0]) return false;
    if (!ar_vfs_find_app(app_id)) return false;
    std::snprintf(s_remote_launch_id, sizeof(s_remote_launch_id), "%s", app_id);
    s_remote_launch_pending.store(true, std::memory_order_release);
    return true;
}

static bool on_usb_screenshot(uint16_t* dst_rgb565) {
    if (wasm_cartridge_is_app_running()) {
        return wasm_cartridge_snapshot_fb(dst_rgb565);
    }
    if (!s_canvas_mux) return false;
    if (xSemaphoreTake(s_canvas_mux, pdMS_TO_TICKS(150)) != pdTRUE) return false;
    const auto* raw = static_cast<const uint16_t*>(s_canvas.getBuffer());
    bool ok = false;
    if (raw) {
        // M5Canvas stores big-endian RGB565 for SPI DMA; swap back to LE RGB565 for Studio
        for (size_t i = 0; i < static_cast<size_t>(STICKOS_FB_W * STICKOS_FB_H); ++i) {
            uint16_t v = raw[i];
            dst_rgb565[i] = static_cast<uint16_t>((v >> 8) | (v << 8));
        }
        ok = true;
    }
    xSemaphoreGive(s_canvas_mux);
    return ok;
}

static void draw_status_bar(const bsp_power_t& pwr, const power_state_t& pstate) {
    s_canvas.fillRect(0, 0, 240, 18, 0x0883);
    s_canvas.drawFastHLine(0, 18, 240, 0x19E7);
    s_canvas.setTextSize(1);

    s_canvas.setTextColor(0x07FF, 0x0883);
    s_canvas.setCursor(4, 5);
    s_canvas.print("StickOS");

    // USB & SD / CPU pills
    bool usb_ok = ar_usb_is_mounted();
    uint16_t usb_col = (ar_usb_get_mode() == usb_mode_t::MSC) ? 0xFD20 : (usb_ok ? 0x07E0 : 0x4A69);
    s_canvas.fillRoundRect(50, 2, 26, 13, 3, usb_col);
    s_canvas.setTextColor(TFT_BLACK, usb_col);
    s_canvas.setCursor(54, 5);
    s_canvas.print(ar_usb_get_mode() == usb_mode_t::MSC ? "MSC" : "USB");

    if (ar_vfs_has_sd()) {
        s_canvas.fillRoundRect(79, 2, 18, 13, 3, 0xFFE0);
        s_canvas.setTextColor(TFT_BLACK, 0xFFE0);
        s_canvas.setCursor(82, 5);
        s_canvas.print("SD");
    } else {
        s_canvas.fillRoundRect(79, 2, 30, 13, 3, 0x2124);
        s_canvas.setTextColor(0xFFE0, 0x2124);
        s_canvas.setCursor(82, 5);
        s_canvas.printf("%dM", pstate.cpu_mhz);
    }

    // Drawn battery icon + percentage
    int32_t pct = pwr.battery_pct < 0 ? 0 : (pwr.battery_pct > 100 ? 100 : pwr.battery_pct);
    uint16_t bat_col = pwr.is_charging ? 0x07FF : (pct > 25 ? 0x07E0 : 0xF800);

    s_canvas.drawRoundRect(166, 3, 24, 11, 2, 0xBDF7);
    s_canvas.fillRect(190, 6, 2, 5, 0xBDF7);
    int fill_w = (pct * 20) / 100;
    if (fill_w > 0) s_canvas.fillRect(168, 5, fill_w, 7, bat_col);

    s_canvas.setTextColor(bat_col, 0x0883);
    s_canvas.setCursor(196, 5);
    s_canvas.printf("%s%ld%%", pwr.is_charging ? "+" : "", static_cast<long>(pct));
}

static void draw_footer(const char* left_hint, const char* right_hint) {
    s_canvas.fillRect(0, 119, 240, 16, 0x10A2);
    s_canvas.drawFastHLine(0, 118, 240, 0x2965);
    s_canvas.setTextSize(1);
    uint32_t now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);

    if (now_ms < s_toast_until_ms) {
        s_canvas.setTextColor(0xFFE0, 0x10A2);
        s_canvas.setCursor(6, 123);
        s_canvas.print(s_toast);
    } else {
        s_canvas.setTextColor(0xBDF7, 0x10A2);
        s_canvas.setCursor(6, 123);
        s_canvas.printf("%-19s %s", left_hint, right_hint);
    }
}

static uint16_t profile_accent_color(const char* prof) {
    if (!prof) return 0x7BEF;
    if (std::strcmp(prof, "ir_io") == 0)      return 0xF81F; // Magenta
    if (std::strcmp(prof, "audio_dsp") == 0)  return 0x07E0; // Green
    if (std::strcmp(prof, "logic_cap") == 0)  return 0xFFE0; // Yellow
    if (std::strcmp(prof, "usb_gadget") == 0) return 0xFD20; // Orange
    if (std::strcmp(prof, "wireless") == 0)   return 0x07FF; // Cyan
    if (std::strncmp(prof, "exp_", 4) == 0)   return 0xB5FF; // Light Violet
    return 0x6B6D;                                           // Slate
}

static void draw_launcher(const mem_stats_t& mem, const runtime_status_t& rt) {
    const auto& apps = ar_vfs_get_apps();
    int total_items = static_cast<int>(apps.size()) + 2; // VFS apps + Settings + Diagnostics
    if (s_menu_idx >= total_items) s_menu_idx = 0;

    s_canvas.setTextSize(1);
    s_canvas.setTextColor(0x9CF3, TFT_BLACK);
    s_canvas.setCursor(4, 21);
    s_canvas.printf("RAM:%uK  PSRAM:%uM  %u/%u",
                    static_cast<unsigned>(mem.sram_free / 1024),
                    static_cast<unsigned>(mem.psram_free / (1024 * 1024)),
                    static_cast<unsigned>(s_menu_idx + 1),
                    static_cast<unsigned>(total_items));

    // Slot A / B compact status pills
    s_canvas.fillRoundRect(4, 31, 114, 11, 2, 0x10E3);
    s_canvas.setTextColor(0x07E0, 0x10E3);
    s_canvas.setCursor(7, 33);
    s_canvas.printf("A:%-14.14s", rt.slot_name[0]);

    s_canvas.fillRoundRect(122, 31, 114, 11, 2, 0x10E3);
    s_canvas.setTextColor(0x07FF, 0x10E3);
    s_canvas.setCursor(125, 33);
    s_canvas.printf("B:%-14.14s", rt.slot_name[1]);

    int scroll = 0;
    if (s_menu_idx >= VISIBLE_ROWS) {
        scroll = s_menu_idx - VISIBLE_ROWS + 1;
    }

    for (int row = 0; row < VISIBLE_ROWS && (scroll + row) < total_items; ++row) {
        int i = scroll + row;
        int y = 45 + row * 14;
        bool sel = (i == s_menu_idx);
        uint16_t bg = sel ? 0x035F : 0x0841;
        uint16_t fg = sel ? TFT_WHITE : 0xCE79;

        s_canvas.fillRoundRect(4, y, 226, 13, 2, bg);

        if (i < static_cast<int>(apps.size())) {
            const auto& app = apps[i];
            uint16_t acc = profile_accent_color(app.profile);
            s_canvas.fillRect(5, y + 2, 3, 9, acc);

            const char* slot_tag = "";
            if (std::strcmp(rt.slot_id[0], app.id) == 0) slot_tag = " [A]";
            else if (std::strcmp(rt.slot_id[1], app.id) == 0) slot_tag = " [B]";

            s_canvas.setTextColor(fg, bg);
            s_canvas.setCursor(11, y + 3);
            s_canvas.printf("%-16.16s%s", app.name, slot_tag);

            // [FLASH] or [SD] badge
            bool is_sd = (app.source == app_source_t::SD);
            uint16_t bcol = is_sd ? 0xFD20 : 0x24BE;
            s_canvas.fillRoundRect(194, y + 1, 33, 11, 2, bcol);
            s_canvas.setTextColor(is_sd ? TFT_BLACK : TFT_WHITE, bcol);
            s_canvas.setCursor(is_sd ? 204 : 196, y + 3);
            s_canvas.print(is_sd ? "SD" : "FLSH");
        } else if (i == static_cast<int>(apps.size())) {
            s_canvas.fillRect(5, y + 2, 3, 9, 0xFFE0);
            s_canvas.setTextColor(fg, bg);
            s_canvas.setCursor(11, y + 3);
            s_canvas.print("Settings & Preferences");
        } else {
            s_canvas.fillRect(5, y + 2, 3, 9, 0x07FF);
            s_canvas.setTextColor(fg, bg);
            s_canvas.setCursor(11, y + 3);
            s_canvas.print("Kernel & Bus Diagnostics");
        }
    }

    // Smooth right-edge scrollbar
    if (total_items > VISIBLE_ROWS) {
        int track_y = 45, track_h = VISIBLE_ROWS * 14 - 1;
        s_canvas.fillRect(234, track_y, 3, track_h, 0x2104);
        int thumb_h = (VISIBLE_ROWS * track_h) / total_items;
        if (thumb_h < 10) thumb_h = 10;
        int max_scroll = total_items - VISIBLE_ROWS;
        int thumb_y = track_y + (scroll * (track_h - thumb_h)) / max_scroll;
        s_canvas.fillRoundRect(233, thumb_y, 5, thumb_h, 2, 0x07FF);
    }

    draw_footer("[A]Run [B]Next", "2x[B]Swap");
}

static void draw_settings() {
    auto vfs = ar_vfs_get_info();
    const char* labels[SETTINGS_ITEMS] = {
        "Flip Display",
        "Brightness",
        "Speaker Volume",
        "Auto-Sleep",
        "Tilt-to-Scroll",
        "USB Persona",
        "Rescan SD & /apps",
        "Re-seed Built-in Apps",
        "Bench 10x Hot-Swap"
    };

    s_canvas.setTextSize(1);
    s_canvas.setTextColor(0x07FF, TFT_BLACK);
    s_canvas.setCursor(6, 22);
    s_canvas.printf("SETTINGS  Fl:%u/%uK  SD:%s",
                    static_cast<unsigned>(vfs.flash_used_bytes / 1024),
                    static_cast<unsigned>(vfs.flash_total_bytes / 1024),
                    vfs.sd_mounted ? "OK" : (vfs.sd_msc_locked ? "MSC" : "--"));
    s_canvas.drawFastHLine(4, 33, 232, 0x39E7);

    int scroll = 0;
    if (s_set_idx >= VISIBLE_ROWS) scroll = s_set_idx - VISIBLE_ROWS + 1;

    uint8_t bri = bsp_get_brightness_pref();
    uint8_t vol = bsp_get_volume_pref();

    for (int row = 0; row < VISIBLE_ROWS && (scroll + row) < SETTINGS_ITEMS; ++row) {
        int i = scroll + row;
        int y = 38 + row * 15;
        bool sel = (i == s_set_idx);
        uint16_t bg = sel ? 0x035F : 0x0841;
        uint16_t fg = sel ? TFT_WHITE : 0xCE79;

        s_canvas.fillRoundRect(4, y, 226, 14, 2, bg);
        s_canvas.setTextColor(fg, bg);
        s_canvas.setCursor(9, y + 3);
        s_canvas.printf("%s %s", sel ? ">" : " ", labels[i]);

        s_canvas.setCursor(174, y + 3);
        s_canvas.setTextColor(0xFFE0, bg);
        if (i == 0) {
            s_canvas.printf("ROT %u", static_cast<unsigned>(bsp_get_rotation()));
        } else if (i == 1) {
            s_canvas.print(bri <= 80 ? "LOW " : (bri <= 170 ? "MED " : "HIGH"));
        } else if (i == 2) {
            s_canvas.print(vol == 0 ? "MUTE" : (vol <= 100 ? "LOW " : (vol <= 170 ? "MED " : "HIGH")));
        } else if (i == 3) {
            s_canvas.setTextColor(bsp_get_auto_sleep_pref() ? 0x07E0 : 0xF800, bg);
            s_canvas.print(bsp_get_auto_sleep_pref() ? "ON  " : "OFF ");
        } else if (i == 4) {
            s_canvas.setTextColor(bsp_get_tilt_scroll_pref() ? 0x07E0 : 0x7BEF, bg);
            s_canvas.print(bsp_get_tilt_scroll_pref() ? "ON  " : "OFF ");
        } else if (i == 5) {
            s_canvas.setTextColor(ar_vfs_has_sd() ? 0x07E0 : 0x7BEF, bg);
            s_canvas.print(ar_usb_get_mode() == usb_mode_t::MSC ? "MSC " : "STD ");
        }
    }

    // Settings scrollbar
    int track_y = 38, track_h = VISIBLE_ROWS * 15 - 1;
    s_canvas.fillRect(234, track_y, 3, track_h, 0x2104);
    int thumb_h = (VISIBLE_ROWS * track_h) / SETTINGS_ITEMS;
    int thumb_y = track_y + (scroll * (track_h - thumb_h)) / (SETTINGS_ITEMS - VISIBLE_ROWS);
    s_canvas.fillRoundRect(233, thumb_y, 5, thumb_h, 2, 0xFFE0);

    draw_footer("[A]Change [B]Next", "Hold[B]Home");
}

static void draw_diagnostics(const mem_stats_t& mem, const bsp_imu_t& imu, const power_state_t& ps) {
    s_canvas.setTextSize(1);
    if (s_diag_page == 0) {
        s_canvas.setTextColor(TFT_WHITE, TFT_BLACK);
        s_canvas.setCursor(6, 24);
        s_canvas.printf("BOARD: %s (Core 0+1)", bsp_get_board_name());
        s_canvas.setTextColor(0x07FF, TFT_BLACK);
        s_canvas.setCursor(6, 38);
        s_canvas.printf("SRAM : %3u / %3u KB free",
                        static_cast<unsigned>(mem.sram_free / 1024),
                        static_cast<unsigned>(mem.sram_total / 1024));
        s_canvas.setTextColor(0x07E0, TFT_BLACK);
        s_canvas.setCursor(6, 52);
        s_canvas.printf("PSRAM: %4u / %4u KB [%s]",
                        static_cast<unsigned>(mem.psram_free / 1024),
                        static_cast<unsigned>(mem.psram_total / 1024),
                        mem.psram_canary_ok ? "OK" : "ERR");
        s_canvas.drawFastHLine(6, 67, 228, 0x39E7);
        s_canvas.setTextColor(0xFDA0, TFT_BLACK);
        s_canvas.setCursor(6, 74);
        s_canvas.printf("BMI270 P:%+5.1f R:%+5.1f", imu.pitch_deg, imu.roll_deg);
        s_canvas.setCursor(6, 88);
        s_canvas.printf("STATE: %s / %s", imu.is_flat ? "FLAT" : "TILT", imu.is_still ? "STILL" : "MOVING");
        draw_footer("[A]Beep [B]Page", "Hold[B]Home");
    } else if (s_diag_page == 1) {
        auto st = ar_ir_get_status();
        s_canvas.setCursor(6, 24);
        s_canvas.setTextColor(st.rx_active ? 0x07E0 : 0xFDA0, TFT_BLACK);
        s_canvas.printf(st.rx_active ? "IR RX: ARMED (%ums)" : "IR RX: STANDBY",
                        static_cast<unsigned>(st.settle_time_ms));
        s_canvas.setTextColor(0x9CF3, TFT_BLACK);
        s_canvas.setCursor(6, 38);
        s_canvas.printf("Cap:%u NoiseRej:%u", static_cast<unsigned>(st.total_captures),
                        static_cast<unsigned>(st.rejected_noise));
        if (s_has_ir) {
            s_canvas.setTextColor(0x07FF, TFT_BLACK);
            s_canvas.setCursor(6, 62);
            if (s_last_ir.protocol == ir_proto_t::NEC) {
                s_canvas.printf("NEC ADDR:0x%04X CMD:0x%02X", s_last_ir.address, s_last_ir.command);
            } else {
                s_canvas.printf("RAW %u syms (%u us)",
                                static_cast<unsigned>(s_last_ir.symbol_count),
                                static_cast<unsigned>(s_last_ir.duration_us));
            }
        } else {
            s_canvas.setTextColor(0x7BEF, TFT_BLACK);
            s_canvas.setCursor(6, 62);
            s_canvas.print("Press [A] to arm auto-muted IR RX");
        }
        draw_footer("[A]Arm/Stop", "Hold[B]Home");
    } else if (s_diag_page == 2) {
        s_canvas.setTextColor(TFT_WHITE, TFT_BLACK);
        s_canvas.setCursor(6, 24);
        s_canvas.print("ES8311 + AW8737 AUDIO ARBITER");
        s_canvas.setTextColor(bsp_speaker_is_enabled() ? 0x07E0 : 0xF800, TFT_BLACK);
        s_canvas.setCursor(6, 46);
        s_canvas.printf("Speaker Amp: %s", bsp_speaker_is_enabled() ? "ENABLED" : "MUTED");
        s_canvas.setTextColor(0xBDF7, TFT_BLACK);
        s_canvas.setCursor(6, 72);
        s_canvas.print("Press [A] for test chime");
        draw_footer("[A]Chime [B]Page", "Hold[B]Home");
    } else if (s_diag_page == 3) {
        s_canvas.setTextColor(TFT_WHITE, TFT_BLACK);
        s_canvas.setCursor(6, 24);
        s_canvas.print("M5PM1 + BMI270 POWER GOVERNOR");
        s_canvas.setTextColor(0x07FF, TFT_BLACK);
        s_canvas.setCursor(6, 42);
        s_canvas.printf("Boot #%u  LightWakes:%u",
                        static_cast<unsigned>(ps.boot_count),
                        static_cast<unsigned>(ps.light_sleep_wakes));
        s_canvas.setTextColor(0xBDF7, TFT_BLACK);
        s_canvas.setCursor(6, 66);
        s_canvas.print("[A] Tier 2 Light Sleep");
        s_canvas.setCursor(6, 82);
        s_canvas.print("Hold [A] Tier 3 Deep Sleep");
        draw_footer("[A]L-Slp [B]Page", "Hold[B]Home");
    } else {
        auto bs = ar_bus_get_status();
        s_canvas.setTextColor(TFT_WHITE, TFT_BLACK);
        s_canvas.setCursor(6, 24);
        s_canvas.print("EXPANSION BUS ARBITER (ar_bus)");
        s_canvas.setTextColor(0x07FF, TFT_BLACK);
        s_canvas.setCursor(6, 42);
        s_canvas.printf("Grove I2C: %ld dev  Hat: %s",
                        static_cast<long>(bs.i2c_count), bs.hat_id_str);
        s_canvas.setTextColor(0x07E0, TFT_BLACK);
        s_canvas.setCursor(6, 58);
        s_canvas.printf("SPI3:%s  SD:%s  EXT5V:%s",
                        (bs.flags & BUS_FLAG_SPI3_READY) ? "OK" : "--",
                        (bs.flags & BUS_FLAG_SD_MOUNTED) ? "OK" : "--",
                        (bs.flags & BUS_FLAG_EXT5V_ON) ? "ON" : "OFF");
        s_canvas.setTextColor((bs.flags & BUS_FLAG_EXT5V_GUARD) ? 0xF800 : 0xBDF7, TFT_BLACK);
        s_canvas.setCursor(6, 76);
        s_canvas.printf("5V Guard: %s (%ldmV)",
                        (bs.flags & BUS_FLAG_EXT5V_GUARD) ? "LOCKED <15%" : "SAFE",
                        static_cast<long>(bs.battery_mv));
        draw_footer("[A]Scan [B]Page", "Hold[B]Home");
    }
}

extern "C" void app_main(void) {
    s_canvas_mux = xSemaphoreCreateMutex();

    bsp_init();
    ar_profile_init();
    ar_power_init();
    ar_ir_init();
    ar_audio_init();
    ar_logic_init();
    ar_vfs_init();
    ar_bus_init();

    // Start TinyUSB Studio composite (CDC console + WebUSB WinUSB) on Core 0
    ar_usb_init(on_usb_remote_launch, on_usb_screenshot);

    ESP_LOGI(TAG, "=== StickOS Phase 6 (Expansion Bus + Drivers + Companion + VFS) Booted on Core %d ===",
             xPortGetCoreID());

    if (!wasm_cartridge_system_init()) {
        ESP_LOGE(TAG, "WAMR system init failed!");
    }

    // Pre-warm first two VFS cartridges into PSRAM Slot A & Slot B
    const auto& boot_apps = ar_vfs_get_apps();
    if (boot_apps.size() >= 1) {
        wasm_cartridge_launch_vfs(boot_apps[0].id, boot_apps[0].name, boot_apps[0].wasm_path);
    }
    if (boot_apps.size() >= 2) {
        wasm_cartridge_launch_vfs(boot_apps[1].id, boot_apps[1].name, boot_apps[1].wasm_path);
    }
    wasm_cartridge_pause_to_launcher();

    s_canvas.setPsram(true);
    s_canvas.setColorDepth(16);
    s_canvas.createSprite(M5.Display.width(), M5.Display.height());

    ESP_LOGI(TAG, "StickOS Phase 3 Launcher live (%u apps in merged /apps/)",
             static_cast<unsigned>(boot_apps.size()));

    while (true) {
        M5.update();
        int64_t now_ms = esp_timer_get_time() / 1000;

        // Handle remote launch triggered by StickOS Studio over WebUSB
        if (s_remote_launch_pending.exchange(false, std::memory_order_acq_rel)) {
            if (launch_vfs_app_by_id(s_remote_launch_id)) {
                continue;
            }
        }

        // --- Core 0 Hardware Kill-Chord Monitor (KEY1 + KEY2 held 1.5s) ---
        bool raw_a = (gpio_get_level(PIN_BTN_A) == 0);
        bool raw_b = (gpio_get_level(PIN_BTN_B) == 0);
        if (raw_a && raw_b) {
            if (s_chord_start_ms == 0) {
                s_chord_start_ms = now_ms;
                s_chord_fired = false;
            } else if (!s_chord_fired && (now_ms - s_chord_start_ms) >= 1500) {
                s_chord_fired = true;
                ESP_LOGW(TAG, "[KILL-CHORD] Triggered on Core %d!", xPortGetCoreID());
                if (wasm_cartridge_is_app_running()) {
                    wasm_cartridge_kill_active();
                    set_toast("Killed by Kill-Chord!", 3500);
                } else {
                    set_toast("Kill-Chord OK (Idle)", 2000);
                }
            }
        } else {
            s_chord_start_ms = 0;
            s_chord_fired = false;
        }

        auto imu = bsp_read_imu();
        stickos_abi_update_imu(imu);

        bool btn_a_click = M5.BtnA.wasClicked();
        bool btn_a_hold  = M5.BtnA.wasHold();
        bool btn_b_click = M5.BtnB.wasClicked();
        bool btn_b_hold  = M5.BtnB.wasHold();

        if (btn_a_click || btn_a_hold || btn_b_click || btn_b_hold || raw_a || raw_b) {
            ar_power_note_activity();
        }

        if (s_mode == ui_mode_t::WASM_APP && !wasm_cartridge_is_app_running()) {
            s_mode = ui_mode_t::LAUNCHER;
            if (wasm_cartridge_consume_kill_event()) {
                set_toast("App killed cleanly!", 3500);
            }
        }

        if (s_mode == ui_mode_t::WASM_APP) {
            // Reliable raw-GPIO Hold [B] (600ms without [A]) -> Return to Launcher
            if (raw_b && !raw_a) {
                if (s_b_hold_start_ms == 0) {
                    s_b_hold_start_ms = now_ms;
                    s_b_hold_fired = false;
                } else if (!s_b_hold_fired && (now_ms - s_b_hold_start_ms) >= 600) {
                    s_b_hold_fired = true;
                    s_last_b_click_ms = 0;
                    wasm_cartridge_pause_to_launcher();
                    s_mode = ui_mode_t::LAUNCHER;
                    set_toast("Returned to Launcher");
                    while (gpio_get_level(PIN_BTN_B) == 0) {
                        vTaskDelay(pdMS_TO_TICKS(15));
                    }
                    M5.update();
                    continue;
                }
            } else {
                s_b_hold_start_ms = 0;
                s_b_hold_fired = false;
            }

            // Double-tap [B] -> Instant <50ms Slot A <-> Slot B Alt-Tab
            if (btn_b_click && !raw_a && !s_b_hold_fired) {
                if ((now_ms - s_last_b_click_ms) < 420) {
                    s_last_b_click_ms = 0;
                    wasm_cartridge_hotswap();
                } else {
                    s_last_b_click_ms = now_ms;
                }
            }

            if (!raw_a || !raw_b) {
                uint32_t down_mask = (raw_a ? INPUT_KEY1_DOWN : 0) | (raw_b ? INPUT_KEY2_DOWN : 0);
                uint32_t ev_mask   = (btn_a_click ? INPUT_KEY1_CLICK : 0) |
                                     (btn_b_click ? INPUT_KEY2_CLICK : 0) |
                                     (btn_a_hold  ? INPUT_KEY1_LONG  : 0);
                stickos_abi_update_input(down_mask, ev_mask);
            }

            vTaskDelay(pdMS_TO_TICKS(15));
            continue;
        }

        // --- Launcher Mode ---
        if (s_mode == ui_mode_t::LAUNCHER) {
            const auto& apps = ar_vfs_get_apps();
            int total_items = static_cast<int>(apps.size()) + 2;
            if (s_menu_idx >= total_items) s_menu_idx = 0;

            // Optional BMI270 wrist-tilt scrolling (Settings -> Tilt-to-Scroll)
            if (bsp_get_tilt_scroll_pref() && imu.valid && (now_ms - s_last_tilt_ms) >= 260) {
                if (imu.pitch_deg > 28.0f) {
                    s_menu_idx = (s_menu_idx + 1) % total_items;
                    s_last_tilt_ms = now_ms;
                    ar_power_note_activity();
                } else if (imu.pitch_deg < -28.0f) {
                    s_menu_idx = (s_menu_idx + total_items - 1) % total_items;
                    s_last_tilt_ms = now_ms;
                    ar_power_note_activity();
                }
            }

            if (btn_b_click && !raw_a) {
                if ((now_ms - s_last_b_click_ms) < 380) {
                    s_last_b_click_ms = 0;
                    if (wasm_cartridge_hotswap()) {
                        s_mode = ui_mode_t::WASM_APP;
                        continue;
                    }
                } else {
                    s_last_b_click_ms = now_ms;
                    s_menu_idx = (s_menu_idx + 1) % total_items;
                }
            } else if (btn_a_click && !raw_b) {
                if (s_menu_idx < static_cast<int>(apps.size())) {
                    if (launch_vfs_app_by_id(apps[s_menu_idx].id)) continue;
                } else if (s_menu_idx == static_cast<int>(apps.size())) {
                    s_mode = ui_mode_t::SETTINGS;
                } else {
                    s_mode = ui_mode_t::DIAGNOSTICS;
                }
            }
        } else if (s_mode == ui_mode_t::SETTINGS) {
            if (btn_b_hold && !raw_a) {
                s_mode = ui_mode_t::LAUNCHER;
            } else if (btn_b_click && !raw_a) {
                s_set_idx = (s_set_idx + 1) % SETTINGS_ITEMS;
            } else if (btn_a_click && !raw_b) {
                if (s_set_idx == 0) {
                    bsp_set_rotation(bsp_get_rotation() == 1 ? 3 : 1);
                    set_toast("Display Rotated!");
                } else if (s_set_idx == 1) {
                    uint8_t cur = bsp_get_brightness_pref();
                    uint8_t nxt = (cur <= 80) ? 150 : ((cur <= 170) ? 230 : 60);
                    bsp_set_brightness_pref(nxt);
                    set_toast(nxt <= 80 ? "Brightness: LOW" : (nxt <= 170 ? "Brightness: MED" : "Brightness: HIGH"));
                } else if (s_set_idx == 2) {
                    uint8_t cur = bsp_get_volume_pref();
                    uint8_t nxt = (cur == 0) ? 80 : ((cur <= 100) ? 150 : ((cur <= 170) ? 220 : 0));
                    bsp_set_volume_pref(nxt);
                    if (nxt > 0) M5.Speaker.tone(1000, 45);
                    set_toast(nxt == 0 ? "Speaker: MUTED" : (nxt <= 100 ? "Volume: LOW" : (nxt <= 170 ? "Volume: MED" : "Volume: HIGH")));
                } else if (s_set_idx == 3) {
                    bool nxt = !bsp_get_auto_sleep_pref();
                    ar_power_set_auto_sleep(nxt);
                    set_toast(nxt ? "Auto-Sleep: ON" : "Auto-Sleep: OFF");
                } else if (s_set_idx == 4) {
                    bool nxt = !bsp_get_tilt_scroll_pref();
                    bsp_set_tilt_scroll_pref(nxt);
                    set_toast(nxt ? "Tilt-Scroll: ON" : "Tilt-Scroll: OFF");
                } else if (s_set_idx == 5) {
                    if (ar_usb_get_mode() == usb_mode_t::STUDIO) {
                        if (ar_usb_set_mode(usb_mode_t::MSC)) {
                            set_toast("USB -> SD Card Reader");
                        } else {
                            set_toast("No MicroSD Detected!");
                        }
                    } else {
                        ar_usb_set_mode(usb_mode_t::STUDIO);
                        set_toast("USB -> Studio Mode");
                    }
                } else if (s_set_idx == 6) {
                    bool sd = ar_vfs_sd_mount();
                    ar_vfs_refresh_apps();
                    set_toast(sd ? "MicroSD Mounted!" : "Refreshed /flash");
                } else if (s_set_idx == 7) {
                    ar_vfs_reseed_builtins(true);
                    ar_vfs_refresh_apps();
                    set_toast("Re-seeded Built-in Apps!");
                } else if (s_set_idx == 8) {
                    wasm_cartridge_run_swap_benchmark(10);
                    wasm_cartridge_pause_to_launcher();
                    auto rt = wasm_cartridge_get_status();
                    char msg[48];
                    std::snprintf(msg, sizeof(msg), "10x Swap: %.2fms", rt.last_swap_us / 1000.0f);
                    set_toast(msg, 3500);
                }
            }
        } else if (s_mode == ui_mode_t::DIAGNOSTICS) {
            if (btn_b_hold && !raw_a) {
                if (ar_ir_get_status().rx_active) ar_ir_rx_release();
                s_mode = ui_mode_t::LAUNCHER;
            } else if (btn_b_click && !raw_a) {
                s_diag_page = (s_diag_page + 1) % DIAG_PAGES;
            } else if (s_diag_page == 0 && btn_a_click) {
                bsp_speaker_chime();
            } else if (s_diag_page == 1 && btn_a_click) {
                if (ar_ir_get_status().rx_active) {
                    ar_ir_rx_release();
                    set_toast("IR RX Released");
                } else if (ar_ir_rx_acquire()) {
                    set_toast("IR RX Armed (Muted)");
                }
            } else if (s_diag_page == 2 && btn_a_click) {
                bsp_speaker_set_enabled(true);
                bsp_speaker_chime();
            } else if (s_diag_page == 3) {
                if (btn_a_click) {
                    bool ok = ar_power_enter_light_sleep();
                    set_toast(ok ? "LightWake: PSRAM OK" : "LightWake: ERR");
                } else if (btn_a_hold) {
                    ar_power_enter_desk_sleep(s_diag_page);
                }
            } else if (s_diag_page == 4 && btn_a_click) {
                auto bs = ar_bus_scan_all();
                char msg[48];
                std::snprintf(msg, sizeof(msg), "Bus Scan: %ld I2C, %s",
                              static_cast<long>(bs.i2c_count), bs.hat_id_str);
                set_toast(msg);
            }

            ir_capture_t cap{};
            if (ar_ir_rx_poll(&cap)) {
                s_last_ir = cap;
                s_has_ir = true;
                set_toast(cap.protocol == ir_proto_t::NEC ? "Decoded NEC!" : "IR Captured!");
            }
        }

        auto pwr = bsp_read_power();
        auto mem = ar_profile_get_mem();
        auto rt  = wasm_cartridge_get_status();
        ar_power_update(imu, ar_ir_get_status().rx_active || ar_usb_get_mode() == usb_mode_t::MSC);
        auto ps  = ar_power_get_state();

        xSemaphoreTake(s_canvas_mux, portMAX_DELAY);
        s_canvas.fillScreen(TFT_BLACK);
        draw_status_bar(pwr, ps);
        if (s_mode == ui_mode_t::LAUNCHER) {
            draw_launcher(mem, rt);
        } else if (s_mode == ui_mode_t::SETTINGS) {
            draw_settings();
        } else {
            draw_diagnostics(mem, imu, ps);
        }
        s_canvas.pushSprite(0, 0);
        xSemaphoreGive(s_canvas_mux);

        vTaskDelay(pdMS_TO_TICKS(33));
    }
}
