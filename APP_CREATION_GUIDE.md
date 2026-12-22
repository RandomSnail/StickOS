# StickOS Ecosystem — Mini-App Creation Guide & Templates

> Create mini-apps for **all three tiers** of your ecosystem — **M5StickS3** (`.wasm` instant-load cartridges), **M5StickC Plus2** (modular native apps + LittleFS packs), and **Generic ESP32s** (`StickLink-Node` sketches) — and manage them all from **StickOS Studio** (`http://localhost:8080`).

---

## Part 1 — M5StickS3 Mini-Apps (`.wasm` Cartridges)

StickS3 apps compile to tiny WebAssembly binaries (~5–15 KB) that load directly into **8 MB Octal PSRAM** in ~26 ms with **zero flash wear** and can be tested instantly in your browser before touching hardware.

### 1.1 Quick Start (4 Commands)

```powershell
# 1. Scaffold a new mini-app (supports: c, zig, rust)
C:\Python314\python.exe sdk/cli/stickos_cli.py new c my_mini_app

# 2. Edit my_mini_app/src/app.c, then build to .wasm
.\my_mini_app\build.ps1

# 3. Validate ABI compliance & memory bounds
C:\Python314\python.exe sdk/cli/stickos_cli.py validate my_mini_app\build\app.wasm

# 4. Run in Browser Simulator OR 1-click Install to StickS3!
#    Open http://localhost:8080 -> PC Simulator ("Load Local .wasm")
#    or StickS3 Manager -> drop app.wasm onto the Install Zone!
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

**Button Grammar (Consistent Across Every App):**
| Input Flag | Physical Control | Standard Role |
| :--- | :--- | :--- |
| `INPUT_KEY1_CLICK` | Front `[A]` short press | Primary Action / Confirm / Start |
| `INPUT_KEY1_LONG` | Front `[A]` hold | Secondary Action / Mode Toggle |
| `INPUT_KEY2_CLICK` | Side `[B]` short press | Next Item / Cycle Option / Reset |
| `INPUT_KEY2_LONG` | Side `[B]` hold (600 ms) | **RESERVED BY KERNEL** — Exits cleanly back to Launcher |
| `[A] + [B]` (1.5 s) | Both buttons held | **RESERVED BY KERNEL** — Force Kill-Chord (`wasm_runtime_terminate`) |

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

    // 1. Poll buttons & BMI270 IMU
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

### 1.4 Complete StickOS v2.1 Host ABI Cheat-Sheet (`stickos_v1.h`)

All declarations live in [apps_demo/include/stickos_v1.h](file:///d:/App%20ideas/Projects/M5%20stick%20s3%20Ultimate%20os/apps_demo/include/stickos_v1.h):

| Subsystem | Key Syscalls |
| :--- | :--- |
| **Display (`240×135`)** | `gfx_fb_ptr()`, `gfx_rect()`, `gfx_round_rect()`, `gfx_line()`, `gfx_text()`, `gfx_text_scaled()`, `gfx_present()` |
| **Input, IMU & System** | `input_poll()`, `input_imu_read()`, `sys_millis()`, `sys_battery_pct()`, `sys_trng()`, `sys_yield()`, `sys_log()` |
| **Storage (VFS `/data/`)** | `vfs_open(name, is_write)`, `vfs_read()`, `vfs_write()`, `vfs_close()`, `vfs_has_sd()` |
| **Infrared (Auto-Muted)** | `ir_rx_start()`, `ir_rx_poll()`, `ir_rx_copy_raw()`, `ir_rx_stop()`, `ir_tx_nec()`, `ir_tx_raw()` |
| **Audio, DSP & WAV** | `audio_tone(hz, ms)`, `audio_mic_start/stop()`, `audio_fft_read()`, `audio_pitch_read()`, `audio_cadence_poll()`, `audio_wav_start/pump/stop()` |
| **Wi-Fi, HTTP & PCAP** | `net_wifi_scan()`, `net_wifi_get_ap()`, `net_wifi_connect()`, `net_http_req()`, `net_wol()`, `net_tcp_probe()`, `net_ap_share_start()`, `net_pcap_start/set_ch/poll()` |
| **BLE (Scan/HID/MIDI/GATT)** | `net_ble_scan_start()`, `net_ble_get_dev()`, `net_ble_hid_start/conn/send()`, `net_ble_midi_start/conn/send()`, `net_ble_bridge_start/conn/poll()`, `net_ble_gatt_conn/info/write()` |
| **Crypto** | `crypto_totp(base32_secret, epoch_sec)` (RFC 6238 HMAC-SHA1, zero radio) |
| **USB-C OTG & Logic** | `usb_set_mode(0=Studio,1=MSC,2=HID)`, `usb_hid_key()`, `usb_hid_type()`, `logic_live_mask()`, `logic_capture()` |
| **Hardware Bench (Hat2)** | `hw_adc_mv()`, `hw_adc_burst()`, `hw_pwm_set()`, `hw_freq_measure()`, `hw_ws2812_send()`, `hw_uart_open/read/write/close()`, `hw_spiflash_read()` |
| **Expansion Bus (I2C/SPI)** | `bus_scan_all()`, `bus_i2c_xfer()`, `bus_spi_xfer()`, `bus_rail_ext5v()`, `exp_cc1101_*()`, `exp_pn532_*()`, `exp_lora_gps_*()`, `exp_mlx_*()` |
| **Companions** | `cu_start/get_status/set_slot/scan_tag/raw_cmd()` (ChameleonUltra), `sl_start/poll_peers/send()` (StickLink v2) |

### 1.5 Adding Your Mini-App to StickOS Studio's Community Catalog

1. Save your source file as `catalog_src/<my_app>.c`.
2. Add `"<my_app>"` to the `$apps = @(...)` array in [catalog_src/build_catalog.ps1](file:///d:/App%20ideas/Projects/M5%20stick%20s3%20Ultimate%20os/catalog_src/build_catalog.ps1).
3. Add a JSON card entry to [studio/catalog/catalog.json](file:///d:/App%20ideas/Projects/M5%20stick%20s3%20Ultimate%20os/studio/catalog/catalog.json).
4. Run `.\catalog_src\build_catalog.ps1` and refresh **http://localhost:8080** — your app immediately appears in the catalog with 1-click **Try in Simulator** and **Install to StickS3**!

---

## Part 2 — M5StickC Plus2 Mini-Apps & Custom Packs

On **Plus2 Companion OS v2.2** ([companion/sticklink_node_plus2/src/main.cpp](file:///d:/App%20ideas/Projects/M5%20stick%20s3%20Ultimate%20os/companion/sticklink_node_plus2/src/main.cpp)), you have **two** ways to add functionality:

### 2.1 Zero-Code Custom Packs (`.txt`, `.ir`, `.json`) via Studio
1. Open **StickOS Studio** (`http://localhost:8080`) → **Plus2 Companion** tab → click **Connect Plus2 (WebSerial)** (`COM3`).
2. Under **LittleFS Custom Packs (`/packs/`)**, click **Upload `.txt` / `.ir`** to push custom notes, Flipper `.ir` files, or config packs straight to Plus2's 1.5 MB LittleFS.

### 2.2 Adding a Native Mini-App to Plus2 (5-Step Checklist)

A full copy-paste starter snippet is saved at [sdk/templates/plus2_mini_app_template.cpp](file:///d:/App%20ideas/Projects/M5%20stick%20s3%20Ultimate%20os/sdk/templates/plus2_mini_app_template.cpp). In `companion/sticklink_node_plus2/src/main.cpp`:

1. **Increment `APP_COUNT`** (e.g. `12` → `13`) and keep `APP_SETTINGS` as the **last** entry (`APP_COUNT - 1`) so Settings is always pinned and un-hideable.
2. **Add your title** to `APP_TITLES[]` and your enum ID (e.g. `APP_MY_TOOL = 11`, bumping `APP_SETTINGS = 12`).
3. **Update default `s_app_mask`** (e.g. `0x1FFFu` for 13 apps) so your new app starts enabled.
4. **Write `draw_app_my_tool()`** using `draw_chrome("MY TOOL", "[A]Act [B]Opt [C]Home")` + `s_fb` (`240×135` flicker-free sprite).
5. **Wire `clickA`/`clickB` inside `loop()`** and add `case APP_MY_TOOL: draw_app_my_tool(); break;` to the render `switch`.

Then flash in 1 command:
```powershell
C:\Users\steve\.platformio\penv\Scripts\pio.exe run -d D:\stickos\companion\sticklink_node_plus2 -t upload --upload-port COM3
```
Your new app **automatically appears** in StickOS Studio's **Plus2 Companion** checkbox list for 1-click Show/Hide and Remote Launch!

---

## Part 3 — Generic ESP32 Mini-Apps (`StickLink-Node`)

Start from [companion/sticklink_node_generic/sticklink_node_generic.ino](file:///d:/App%20ideas/Projects/M5%20stick%20s3%20Ultimate%20os/companion/sticklink_node_generic/sticklink_node_generic.ino) (also downloadable from StickOS Studio → **ESP32 Fleet**).

To add your own custom sensor, relay, or servo command:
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

- **M5StickS3 (`.wasm`):**
  - **Never bind `INPUT_KEY2_LONG`** (Core 0 uses Hold `[B]` 600 ms to exit back to Launcher).
  - **Always call `sys_yield()`** once per `app_tick()` frame so Core 1 feeds the watchdog smoothly.
  - **No standard `libc` (`printf`/`malloc`)** in `wasm32-freestanding` — use static arrays and tiny helpers like `fmt_u32()`.
  - **Flashing StickS3:** Always keep bootloader (`0x0000`) in `--flash_mode dio` (standard `pio run -t upload` handles this automatically).
- **M5StickC Plus2:**
  - Always keep `board_upload.flash_size = 8MB` when using `default_8MB.csv` in `platformio.ini`.
  - Keep `M5.Mic.end()` called whenever you are not actively sampling `SPM1423` so the passive buzzer (`G2`) works cleanly.
- **Grove-to-Grove Link (StickS3 ↔ Plus2):**
  - Keep `EXT_5V` **OFF** on StickS3 when wiring Grove Port.A to another powered ESP32 so 5V rails never back-feed each other.
