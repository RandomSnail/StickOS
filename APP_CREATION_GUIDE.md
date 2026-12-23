# StickOS Ecosystem — Mini-App Creation & Porting Guide

> Create mini-apps for **all three tiers** of your ecosystem — **M5StickS3 & M5StickC Plus2 OS v3.0** (shared `.wasm` instant-load cartridges in PSRAM), **M5StickC Plus2 Native Modules** (ESP-IDF v5.4.2 + LittleFS packs), and **Generic ESP32s** (`StickLink-Node` sketches) — and manage them all from **StickOS Studio v2.3** (`http://localhost:8080`).

---

## Part 1 — Shared `.wasm` Cartridges (M5StickS3 **and** M5StickC Plus2 OS v3.0!)

Both **StickOS v2.1.1 (M5StickS3)** and **Plus2 Companion OS v3.0 (M5StickC Plus2)** run the **WAMR Fast Interpreter** in PSRAM (`8 MB` Octal on StickS3, `2 MB` Quad on Plus2) and implement the exact same **`stickos_v1` Host ABI** on a **`240×135` RGB565** framebuffer.

That means **one compiled `.wasm` binary (~5–15 KB)** runs with **zero flash wear** on:
- **M5StickS3** (via WebUSB in StickOS Studio)
- **M5StickC Plus2 OS v3.0** (via WebSerial in StickOS Studio or Wi-Fi `Plus2-Setup` AP)
- **PC / Browser Simulator** (`studio/sim.js`)

### 1.1 Quick Start (4 Commands)

```powershell
# 1. Scaffold a new mini-app (supports: c, zig, rust)
python sdk/cli/stickos_cli.py new c my_mini_app

# 2. Edit my_mini_app/src/app.c, then build to .wasm
.\my_mini_app\build.ps1

# 3. Validate ABI compliance & memory bounds
python sdk/cli/stickos_cli.py validate my_mini_app\build\app.wasm

# 4. Run in Browser Simulator OR 1-click Install to StickS3 / Plus2!
#    - Simulator:  http://localhost:8080 -> PC Simulator -> "Load Local .wasm"
#    - StickS3:    StickS3 Manager -> drop app.wasm onto the Install Zone
#    - Plus2 v3.0: Plus2 Companion -> "Install Local .wasm" (or Catalog -> "Install Plus2")
```

### 1.2 Standard Screen Layout (`240×135` RGB565) & Controls

```text
+--------------------------------------------------+ y = 0
|  HEADER BAR (height 16 px, COL_SLATE)            | y = 16
+--------------------------------------------------+
|                                                  |
|  MAIN CONTENT AREA (240 x 103 px, COL_DARKBG)    | y = 16..118
|  Use gfx_round_rect() cards & gfx_text_scaled()  |
|                                                  |
+--------------------------------------------------+ y = 119
|  FOOTER HINTS (height 16 px, COL_SLATE)          | y = 135
+--------------------------------------------------+
```

**Button Grammar (Identical Across StickS3 & Plus2):**
| Input Flag | Physical Control | Standard Role |
| :--- | :--- | :--- |
| `INPUT_KEY1_CLICK` | Front `[A]` short press | Primary Action / Confirm / Start |
| `INPUT_KEY1_LONG` | Front `[A]` hold | Secondary Action / Mode Toggle |
| `INPUT_KEY2_CLICK` | Side `[B]` short press | Next Item / Cycle Option / Reset |
| `INPUT_KEY2_LONG` / `[C]` | Hold `[B]` (600 ms) · or Plus2 `[PWR/C]` click | **RESERVED BY KERNEL** — Exits cleanly back to Launcher |
| `[A] + [B]` (1.5 s) | Both buttons held | **RESERVED BY KERNEL** — Core 0 Force Kill-Chord (`wasm_runtime_terminate`) |

### 1.3 Copy-Paste C Mini-App Starter Template (`app.c`)

```c
#include "../apps_demo/include/stickos_v1.h"

static uint16_t* fb = 0;
static uint32_t  counter = 0;
static int       mode = 0;

// Tiny no-libc integer formatter (wasm32-freestanding has no printf)
static void fmt_u32(char* out, uint32_t v) {
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v && n < 10) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; ++i) out[i] = t[n - 1 - i];
    out[n] = 0;
}

STICKOS_EXPORT("app_init")
void app_init(void) {
    fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();
    counter = 0;
    mode = 0;

    // Optional: restore saved data from /flash/data/<app_id>/save.bin
    int fd = vfs_open("save.bin", 0);
    if (fd >= 0) {
        vfs_read(fd, &counter, sizeof(counter));
        vfs_close(fd);
    }
}

STICKOS_EXPORT("app_tick")
void app_tick(void) {
    if (!fb) fb = (uint16_t*)(uintptr_t)gfx_fb_ptr();

    // 1. Poll buttons & IMU (BMI270 on S3, MPU6886 on Plus2)
    uint32_t inp = input_poll();
    float ax=0, ay=0, az=1, gx=0, gy=0, gz=0;
    input_imu_read(&ax, &ay, &az, &gx, &gy, &gz);

    if (inp & INPUT_KEY1_CLICK) {
        counter++;
        audio_tone(1200, 35);
        int fd = vfs_open("save.bin", 1); // 1 = write/create
        if (fd >= 0) { vfs_write(fd, &counter, sizeof(counter)); vfs_close(fd); }
    }
    if (inp & INPUT_KEY2_CLICK) {
        mode = !mode;
        audio_tone(900, 30);
    }

    // 2. Render 240x135 RGB565 frame
    gfx_rect(0, 0, STICKOS_FB_W, STICKOS_FB_H, COL_DARKBG);
    gfx_rect(0, 0, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(6, 4, "MY MINI APP", COL_CYAN, COL_SLATE);
    gfx_text(172, 4, mode ? "MODE B" : "MODE A", COL_GREEN, COL_SLATE);

    char num[12]; fmt_u32(num, counter);
    gfx_round_rect(12, 26, 216, 60, 6, COL_SLATE);
    gfx_text(22, 34, "SAVED COUNTER:", COL_CYAN, COL_SLATE);
    gfx_text_scaled(22, 50, num, COL_YELLOW, COL_SLATE, 3);

    // 3. Footer + Present + Yield (REQUIRED!)
    gfx_rect(0, 119, STICKOS_FB_W, 16, COL_SLATE);
    gfx_text(4, 123, "[A]Add  [B]Mode   Hold[B]Exit", COL_WHITE, COL_SLATE);
    gfx_present();
    sys_yield();
}
```

### 1.4 `stickos_v1` Host ABI Compatibility Matrix (StickS3 vs. Plus2 OS v3.0)

All core declarations live in [apps_demo/include/stickos_v1.h](apps_demo/include/stickos_v1.h). Plus2 OS v3.0 registers **every** `stickos_v1` symbol so no catalog `.wasm` fails to link; S3-only peripherals cleanly return `0`/`-1`.

| Subsystem | Key Syscalls | StickS3 | Plus2 OS v3.0 |
| :--- | :--- | :---: | :---: |
| **Display (`240×135`)** | `gfx_fb_ptr`, `gfx_rect`, `gfx_round_rect`, `gfx_line`, `gfx_text`, `gfx_text_scaled`, `gfx_present` | Full | **Full** (`ST7789v2`) |
| **Input, IMU & System** | `input_poll`, `input_imu_read`, `sys_millis`, `sys_battery_pct`, `sys_trng`, `sys_yield`, `sys_log` | Full | **Full** (`MPU6886`) |
| **Storage (`/flash/data/`)** | `vfs_open`, `vfs_read`, `vfs_write`, `vfs_close`, `vfs_list`, `vfs_has_sd` | Flash + SD | **Full** (`3.62 MB` Flash) |
| **IR TX (`38 kHz`)** | `ir_tx_nec`, `ir_tx_raw` | `G46` | **Full** (`G19`) |
| **IR RX** | `ir_rx_start/poll/copy_raw/stop` | `G42` | Stub (no onboard RX) |
| **Audio & Mic FFT** | `audio_tone`, `audio_mic_start/stop`, `audio_fft_read`, `audio_pitch_read`, `audio_cadence_poll` | `ES8311` | **Full** (`G2` + `SPM1423`) |
| **Wi-Fi, HTTP & LAN** | `net_wifi_scan`, `net_wifi_get_ap`, `net_wifi_connect`, `net_http_req`, `net_wol`, `net_tcp_probe` | Full | **Full** (auto-pauses ESP-NOW) |
| **Crypto (RFC 6238)** | `crypto_totp(base32_secret, epoch_sec)` | Full | **Full** (uses `BM8563` RTC if `epoch == 0`!) |
| **StickLink v2** | `sl_start`, `sl_poll_peers`, `sl_send`, `sl_stop` | Full | **Full** (ESP-NOW + Grove UART) |
| **Grove I2C & Bench** | `bus_scan_all`, `bus_i2c_get/read/xfer`, `hw_adc_mv/burst`, `hw_pwm_set` | Full | **Full** (`G32/G33` I2C, `G36` ADC, LEDC PWM) |
| **Plus2 Bonus Extensions** | `p2_dac_set(pin, wave, val, en)`, `p2_rtc_epoch()` | — | **Plus2 Native** (`G25/G26` DAC, `BM8563`) |
| **USB OTG / Logic / BLE / Hat2 SPI3** | `usb_*`, `logic_*`, `cu_*`, `exp_*`, `net_ble_*`, `net_pcap_*`, `audio_wav_*` | Full | Graceful stub (`0`) |

### 1.5 Adding Your Mini-App to StickOS Studio's Community Catalog

1. Save your source file as `catalog_src/<my_app>.c`.
2. Add `"<my_app>"` to the `$apps = @(...)` array in [catalog_src/build_catalog.ps1](catalog_src/build_catalog.ps1).
3. Add a JSON card entry to [studio/catalog/catalog.json](studio/catalog/catalog.json).
4. Run `.\catalog_src\build_catalog.ps1` and refresh **http://localhost:8080** — your app immediately appears in the catalog with 1-click **Try in Simulator**, **Install S3**, and **Install Plus2**!

---

## Part 2 — M5StickC Plus2 OS v3.0: `.wasm` Cartridges, Custom Packs & Native Modules

With **Plus2 Companion OS v3.0** ([companion/sticklink_node_plus2/](companion/sticklink_node_plus2/), now built on **ESP-IDF v5.4.2 + WAMR** with `3.62 MB` LittleFS and `2 MB` Quad PSRAM), you have **three** ways to add apps or data:

### 2.1 Zero-Flash-Wear `.wasm` Cartridges (Recommended!)
No recompiling or reflashing firmware required:
- **From StickOS Studio (WebSerial `COM3`):**
  1. Open **Plus2 Companion** tab → click **Connect Plus2 (WebSerial)**.
  2. Click **Install Local `.wasm`** to upload any compiled cartridge, **or** go to **Community Catalog** and click **Install Plus2** on any cartridge!
  3. Cartridges are saved in `/flash/apps/<id>/app.wasm` and appear in the Plus2 Launcher with a cyan **`WSM`** badge.
- **Cable-Free over Wi-Fi (`Plus2-Setup` AP):**
  1. On Plus2, open **Settings & App Mgr → Web AppMgr & OTA**.
  2. Connect to `Plus2-Setup` and open `http://192.168.4.1` → **Install `.wasm` Cartridge to Plus2**.

### 2.2 Zero-Code Custom Packs (`.txt`, `.ir`, `.json`)
Push custom notes, Flipper `.ir` files, or JSON packs to `/flash/packs/` via **StickOS Studio → Plus2 Companion → Upload `.txt` / `.ir`** or `http://192.168.4.1`.

### 2.3 Adding a Built-In Native C++ App to Plus2 OS v3.0 (5-Step Checklist)

Use a native module only when you need direct ESP-IDF driver access (e.g., high-speed DMA or custom hardware interrupts). The Plus2 firmware is modularized across `src/plus2_hw.*`, `src/plus2_vfs.*`, `src/plus2_link.*`, `src/plus2_wasm.*`, `src/plus2_portal.*`, `src/plus2_serial.*`, and `src/main.cpp`. A ready-to-paste template is at [sdk/templates/plus2_mini_app_template.cpp](sdk/templates/plus2_mini_app_template.cpp):

1. **Register ID & Title** in [plus2_hw.h](companion/sticklink_node_plus2/src/plus2_hw.h) and [plus2_hw.cpp](companion/sticklink_node_plus2/src/plus2_hw.cpp):
   - Increment `BUILTIN_APP_COUNT` (`12` → `13`) and keep `APP_SETTINGS = BUILTIN_APP_COUNT - 1` **last** so Settings is always un-hideable.
   - Insert your title right before `"Settings & App Mgr"` in `BUILTIN_APP_TITLES[]` and update default `s_app_mask` (`0x0FFFu` → `0x1FFFu`).
   - *(Tip: if your board already saved an older `appmask` in NVS, check the new app's box in StickOS Studio → Plus2 Companion after flashing!)*
2. **Add state variables** inside the anonymous `namespace` in [main.cpp](companion/sticklink_node_plus2/src/main.cpp).
3. **Write `draw_app_<name>()`** calling `draw_chrome("MY TOOL", "[A]Act [B]Opt [C]Home")` and drawing into the `240×135` `M5Canvas s_fb` (content safe area: `y = 18..118`).
4. **Wire input handling** inside `app_main()`'s `else if (s_active_app == APP_MY_TOOL)` branch (`clickA`, `holdA`, `clickB`, `now = hw_millis()`).
5. **Add `case APP_MY_TOOL: draw_app_my_tool(); break;`** to the render `switch`.

### 2.4 Porting Existing Arduino / `M5StickCPlus` Sketches to Plus2 Native
1. **Use `M5Unified.h`** (already initialized in `hw_init()` — never call `M5.begin()` or `M5.update()` inside your app).
2. **Draw to `s_fb.*`** instead of `M5.Lcd.*` so frames stay flicker-free with `draw_chrome()`.
3. **Eliminate blocking loops & `delay()`** — convert to non-blocking `hw_millis()` state machines so StickLink v2, WebSerial, Sentry, DAC, and `BtnPWR` stay responsive.
4. **Use Plus2 helpers:** `hw_tone()`, `hw_ir_send_nec/samsung/sony12()`, `hw_dac_set()`, `hw_hat_adc_mv()`, `hw_grove_set_i2c_mode()`, `link_send()`, `vfs_*()`.

### 2.5 Build, USB Flash & Cable-Free Wi-Fi OTA (Plus2 OS v3.0)

```powershell
# Ensure a space-free NTFS junction on Windows (required by ESP-IDF CMake)
# mklink /J D:\stickos "D:\App ideas\Esp 32\M5 stick s3 Ultimate os"

# Compile & flash over USB (COM3)
C:\Users\steve\.platformio\penv\Scripts\pio.exe run -d D:\stickos\companion\sticklink_node_plus2 -t upload --upload-port COM3

# Or compile only & upload `.pio\build\m5stick-c-plus2\firmware.bin` via Wi-Fi OTA at http://192.168.4.1
C:\Users\steve\.platformio\penv\Scripts\pio.exe run -d D:\stickos\companion\sticklink_node_plus2
```

---

## Part 3 — Generic ESP32 Mini-Apps (`StickLink-Node`)

Start from [companion/sticklink_node_generic/sticklink_node_generic.ino](companion/sticklink_node_generic/sticklink_node_generic.ino) (also downloadable from StickOS Studio → **ESP32 Fleet**).

```cpp
// Inside loop()'s serial command parser:
else if (s_ser == "@RELAY_ON") {
    digitalWrite(RELAY_PIN, HIGH);
    sl_send(0x06, "Relay ON!");       // Notify StickS3 & Plus2 over ESP-NOW!
    send_info();                      // Reply <<<{json} to StickOS Studio!
}

// Inside on_rx() to react when StickS3 or Plus2 sends a StickLink command:
if (p.cmd == 0x04) {                  // SL_CMD_BEEP / Trigger
    digitalWrite(RELAY_PIN, !digitalRead(RELAY_PIN));
}
```
Open **StickOS Studio → ESP32 Fleet → Connect ESP32** to send `@RELAY_ON` over WebSerial, or bookmark its LAN IP in the **LAN ESP32 Fleet Dashboard** if it exposes HTTP/REST!

---

## Part 4 — Ecosystem Golden Rules & Pitfalls to Avoid

- **Shared `.wasm` Cartridges (StickS3 & Plus2 v3.0):**
  - **Never bind `INPUT_KEY2_LONG`** — Core 0 reserves Hold `[B]` (600 ms) (and Plus2 `[PWR/C]` click) to exit back to Launcher.
  - **Always call `sys_yield()`** once per `app_tick()` frame so Core 1 feeds the watchdog cleanly.
  - **No standard `libc` (`printf`/`malloc`)** in `wasm32-freestanding` — use static arrays and tiny helpers like `fmt_u32()`.
  - **Check hardware return codes** if using S3-only syscalls (`usb_*`, `ir_rx_*`, `logic_*`, `exp_*`) so your cartridge degrades gracefully on Plus2.
- **M5StickS3 Flashing:** Always keep bootloader (`0x0000`) in `--flash_mode dio` (standard `pio run -t upload` handles this automatically).
- **M5StickC Plus2 OS v3.0:**
  - Always use `hw_tone()` / `hw_mic_stop()` — while `SPM1423` mic is enabled, the `G2` passive buzzer cannot play tones.
  - Always restore `hw_grove_set_i2c_mode(false)` when exiting an I2C routine so wired StickLink UART2 resumes.
  - Keep `board_upload.flash_size = 8MB` and `partitions.csv` (`ota_0` + `ota_1` + `3712K` LittleFS) intact in `platformio.ini`.
- **Grove-to-Grove Link (StickS3 ↔ Plus2):**
  - Keep `EXT_5V` **OFF** on StickS3 when wiring Grove Port.A to another powered ESP32 so 5 V rails never back-feed each other.
