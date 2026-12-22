# StickOS — Ultimate M5StickS3 Micro-Kernel & Cartridge OS Plan

> **Working Codename:** `StickOS`  
> **Target Hardware:** M5Stack M5StickS3 (SKU: K150 — `ESP32-S3-PICO-1-N8R8`)  
> **Core Concept:** A zero-flash-wear, micro-kernel OS that treats the M5StickS3's unique silicon and board quirks as first-class kernel arbiters, hot-swaps sandboxed WebAssembly (`.wasm`) "cartridge" apps in 8 MB Octal PSRAM, and scales seamlessly from standalone 8 MB Flash to multi-gigabyte MicroSD and modular Hat2/Grove hardware expansions.

---

## 1. Design Philosophy & Core Pillars

1. **Zero-Flash App Swapping (PSRAM Cartridge Model):** Apps are small, sandboxed `.wasm` bundles loaded on demand into 8 MB Octal PSRAM from internal storage, MicroSD, or USB/Wi-Fi. Switching apps takes milliseconds, never erases/re-flashes app partitions (unlike M5Launcher), and never bricks the device.
2. **Hardware Arbiters Over App Hacks:** Board-level quirks—like AW8737 amplifier noise corrupting GPIO 42 IR reception, M5PM1 power rails, BMI270 wake interrupts, and internal SRAM exhaustion—are owned exclusively by kernel arbiters. Apps request *capabilities*, never raw conflicting peripherals.
3. **3-Tier Adaptive Power Governance:** Respect the 250 mAh battery by combining dynamic CPU scaling, PSRAM-retaining Light Sleep, and M5PM1 L1/L2 deep sleep with hardware BMI270 motion wake.
4. **Honest 135×240 / 3-Button Ergonomics + Browser Companion:** Keep on-device interaction fast, glanceable, and wrist-driven; offload heavy authoring (macro editing, waveform decoding, script writing, app installing) to a zero-install **WebUSB / WebSerial** companion web app (**StickOS Studio**).
5. **Expansion-Ready From Day One:** Standardize a conflict-free **Hat2-Bus + Grove** driver and virtual filesystem (VFS) architecture so future add-ons—starting with a **MicroSD + Extended Battery Backpack**—plug in cleanly without rewriting apps.

---

## 2. Verified Hardware Baseline (M5StickS3 / K150)

| Subsystem | Exact Hardware | Key Specs / Notes |
| :--- | :--- | :--- |
| **SoC** | `ESP32-S3-PICO-1-N8R8` | Dual-core Xtensa LX7 (up to 240 MHz), SIMD/vector instructions, native USB-OTG |
| **Flash** | **8 MB** internal SPI Flash | *(Important: 8 MB, not 16 MB—drives partition strategy below)* |
| **PSRAM** | **8 MB** Octal PSRAM | Primary arena for Wasm app slots, DSP buffers, and capture rings |
| **Internal SRAM** | ~512 KB (~300 KB usable DRAM) | Precious bottleneck for DMA descriptors, Wi-Fi/BLE, TinyUSB, ISRs |
| **PMIC** | **M5PM1** (I2C `0x6E`) | Controls L0–L3 rails, `EXT_5V`, `3V3_L2`, AW8737 enable (`PYG3`), IMU wake (`PYG4`) |
| **IMU** | **BMI270** (I2C `0x68`) | 6-axis accel/gyro; `INT1` hardwired to M5PM1 `PYG4` for deep-sleep motion wake |
| **Audio Codec & Mic** | **ES8311** + MEMS Mic | 24-bit mono I2S audio codec + high-sensitivity onboard mic |
| **Speaker Amp** | **AW8737** (1W @ 8Ω) | Controlled via M5PM1 `PYG3`; **must be muted before IR RX** |
| **Display** | **ST7789P3** (1.14", 135×240) | RGB565 (full framebuffer = **64.8 KB**); MOSI `G39`, SCK `G40`, CS `G41`, DC `G45`, RST `G21`, BL `G38` |
| **Infrared** | Onboard IR TX + IR RX | TX: `G46`, RX: `G42` (known 200–500 ms power-inrush ghost-pulse transient on arm) |
| **Internal I2C** | System Bus | SDA: `G47`, SCL: `G48` (M5PM1 + BMI270 + ES8311) |
| **Buttons** | 3 Physical Buttons | `KEY1`: `G11`, `KEY2`: `G12`, Power/Reset via M5PM1 |
| **Battery** | 250 mAh LiPo | Charge & telemetry managed by M5PM1 |
| **Grove (Port.A)** | HY2.0-4P (Bottom) | `GND`, `EXT_5V` (switchable), `G9` (SDA), `G10` (SCL) |

### Hat2-Bus (16-Pin, 2×8, 2.54 mm Top Header) Pin Map

Looking at the front of the StickS3 (screen facing you, Hat2 at top):

| Left Pin | Function | Right Pin | Function |
| :---: | :--- | :---: | :--- |
| **1** | `GND` | **2** | `G5` (GPIO / ADC) |
| **3** | `EXT_5V` (Switchable 5V rail, shared w/ IR & Grove) | **4** | `G4` (GPIO / ADC) |
| **5** | `G0` (`BOOT` strapping — avoid pull-down at boot!) | **6** | `G6` (GPIO / ADC) |
| **7** | `G1` (GPIO / ADC) | **8** | `G7` (GPIO / ADC) |
| **9** | `G8` (GPIO / ADC) | **10** | `G43` (UART0 TX / GPIO) |
| **11** | `BAT` (Unregulated LiPo ~3.7V) | **12** | `G44` (UART0 RX / GPIO) |
| **13** | `3V3_L2` (Switched regulated 3.3V rail) | **14** | `G2` (GPIO / ADC) |
| **15** | `5V_IN` (Dedicated 5V input from external battery/hat) | **16** | `G3` (GPIO / ADC) |

> **Total Exposed Expansion GPIOs:** 11 on Hat2 (`G0–G8, G43, G44`) + 2 on Grove (`G9, G10`) = **13 GPIOs**, with 8 full ADC channels (`G1–G8`) and arbitrary peripheral routing via the ESP32-S3 GPIO matrix.

---

## 3. Memory, Partition & Unified Storage Architecture

### 3.1 Corrected 8 MB Flash Partition Table

Because the StickS3 has **8 MB Flash** (not 16 MB), traditional A/B OTA + giant ESP-SR models would exhaust flash immediately. StickOS uses a tight, pragmatic layout that works standalone and expands cleanly when an SD card is attached:

```csv
# Name,      Type, SubType,  Offset,  Size,    Notes
nvs,         data, nvs,      0x9000,  0x6000,  # 24 KB: Wi-Fi creds, power state, last-app snapshot, prefs
phy_init,    data, phy,      ,        0x1000,  # 4 KB: RF calibration
recovery,    app,  factory,  ,        512K,    # Minimal USB-DFU / Wi-Fi / SD kernel flasher (failsafe)
kernel,      app,  ota_0,    ,        2816K,   # ~2.75 MB: StickOS micro-kernel, WAMR, LVGL/gfx, drivers, TinyUSB
sr_model,    data, spiffs,   ,        1024K,   # 1 MB: Compact WakeNet wake-word model (optional MultiNet on SD)
storage,     data, littlefs, ,        3712K,   # ~3.6 MB: Core .wasm apps, IR macros, scripts, user configs
```

* **Why a 512 KB `recovery` partition instead of full A/B OTA?** You save ~2.2 MB of precious flash while staying unbrickable—holding a boot button chord launches `recovery`, which can flash a new `kernel.bin` from MicroSD, WebUSB, or a local Wi-Fi upload page.
* **Why LittleFS on internal flash?** Power-loss safe and wear-leveled for frequent small writes (settings, saved IR remotes, 2FA seeds).

### 3.2 Unified Virtual Filesystem (VFS) & SD Card Overlay

Apps never hardcode flash vs. SD paths; they use logical VFS roots mediated by `ar_vfs`:

* `/flash/...` — Always-available internal LittleFS (core apps, credentials, critical macros).
* `/sd/...` — Auto-mounted when a MicroSD Hat2 is detected (FAT32 / exFAT).
* `/apps/` — **Merged virtual overlay:** The launcher seamlessly aggregates `/flash/apps/` and `/sd/apps/`, letting users keep 5–10 essential apps built-in and hundreds of add-on apps, assets, and databases on SD.
* `/data/<app_id>/` — Sandboxed per-app storage directory (auto-routed to `/sd/data/<app_id>` when available for large captures like WAV, PCAP, or logic traces).

### 3.3 8 MB Octal PSRAM Arena Allocation

| Arena | Size | Owner | Purpose |
| :--- | :---: | :--- | :--- |
| **App Slot A (Foreground)** | 2.0 MB | WAMR | Active app linear memory, stack, module bytecode, 64.8 KB framebuffer |
| **App Slot B (Suspended)** | 1.5 MB | WAMR | Quick-switch background app ("Alt-Tab" in <50 ms) |
| **Audio & DSP Arena** | 1.5 MB | `ar_audio` | I2S ring buffers, FFT windows, ESP-SR scratchpad, WAV stream buffer |
| **Capture / Protocol Buffer** | 2.5 MB | `ar_cap` | Logic analyzer edge-timings, raw IR/Sub-GHz frames, Wi-Fi PCAP ring, camera/thermal frames |
| **Kernel PSRAM Heap** | 0.5 MB | Kernel | Fonts, icons, JSON caches, companion web UI assets |

### 3.4 Internal SRAM (~300 KB Usable) & Exclusive Resource Profiles

PSRAM cannot hold Wi-Fi/BLE/I2S/SPI DMA descriptors or high-speed ISRs. To prevent internal DRAM OOM crashes, the kernel enforces **Resource Profiles** declared in each app's `manifest.json`:

| Profile | Active Subsystems | Mutually Exclusive With |
| :--- | :--- | :--- |
| `minimal` | Display + IMU + Input + VFS | None (always available) |
| `ir_io` | RMT IR TX/RX (AW8737 muted) + Display | `audio_out` (speaker) |
| `audio_dsp` | ES8311 I2S + ESP-SR / FFT + AW8737 | `wifi_ble_heavy`, `ir_rx` |
| `wireless` | Wi-Fi +/or BLE + lwIP | `audio_dsp` (heavy ESP-SR), `logic_cap` |
| `usb_gadget` | TinyUSB (HID / CDC / Vendor / SD-MSC) | `wifi_ble_heavy` (optional coexistence for BT-to-USB bridge using BLE-only) |
| `logic_cap` | High-rate GPIO/RMT/I2S-parallel capture | `wireless`, `audio_dsp` |

When switching apps, `ar_profile` cleanly tears down incompatible subsystems and reclaims internal DRAM before instantiating the new Wasm module.

---

## 4. Micro-Kernel & Hardware Arbiters

### 4.1 Core Split (Aligned With ESP-IDF Defaults)

* **Core 0 (`PRO_CPU`):** Wi-Fi / BLE stacks, lwIP, TinyUSB device task, `ar_power` governor, button/IMU interrupts, and the **App Watchdog / Kill-Chord Monitor**.
* **Core 1 (`APP_CPU`):** WAMR execution loop, ST7789P3 DMA display compositor, ES8311 I2S audio/DSP pipeline, and real-time capture tasks.

### 4.2 The Five Kernel Arbiters

1. **`ar_ir` — IR & Amplifier Conflict Arbiter**
   * `ir_rx_acquire()` locks the audio amp mutex, pulls AW8737 enable (`M5PM1 PYG3`) LOW, configures `G42` with `INPUT_PULLUP`, waits **350–500 ms** (or until `G42` reads stably HIGH for 50 ms continuously) to eliminate the known StickS3 inrush ghost-pulse transient, flushes the RMT RX ring, and arms capture.
   * `ir_rx_release()` disarms RMT and restores AW8737 availability.

2. **`ar_power` — 3-Tier M5PM1 + BMI270 Governor**
   * **Tier 0 (Active):** 240 MHz (or 160 MHz for light apps), backlight at user brightness.
   * **Tier 1 (Idle Menu — 5s no input):** Scale CPU down to 10–40 MHz (or 80 MHz floor if Wi-Fi is associated), dim backlight to 20%.
   * **Tier 2 (Light Sleep — 30s idle):** Display off, ESP32-S3 Light Sleep (~0.3–1 mA). **PSRAM stays powered**, enabling true zero-latency resume on button press or wrist raise.
   * **Tier 3 (Desk Deep Sleep — 5 min flat/still via BMI270):** Save active app ID + tiny app checkpoint blob to NVS/LittleFS, power down `3V3_L2` / `EXT_5V` / display, arm BMI270 `INT1` -> M5PM1 `PYG4` wake policy, enter M5PM1 L1/L2 sleep (~52–102 µA). Waking cold-boots straight back into the saved app in <500 ms.

3. **`ar_usb` — Dynamic USB-C OTG Persona Controller**
   * Performs clean TinyUSB soft-disconnect (`tud_disconnect()` -> swap descriptors -> `tud_connect()`) without rebooting.
   * Personas:
     * **StickOS Studio (Default):** Composite `CDC` (logs/CLI) + `WebUSB / Vendor` (binary framing for app install, screen mirror, macro sync, logic analyzer streaming).
     * **HID Gadget:** Keyboard + Mouse + Consumer Control (BadUSB runner, BT-to-USB bridge, macro pad).
     * **SD Card Reader (MSC):** Available when a MicroSD Hat2 is present—unmounts `/sd` locally, exposes raw SD blocks to the PC, and auto-remounts `/sd` on eject.
     * **USB-UART / I2C Bridge:** Turns StickS3 into a hardware serial/I2C bench adapter.

4. **`ar_bus` — Expansion Bus & Power Rail Manager**
   * Scans Grove Port.A (`G9`/`G10`) and Hat2 I2C/EEPROM signatures on boot or hot-plug request; disambiguates colliding I2C addresses (e.g., `0x68`, `0x76`, `0x3C`) via `WHO_AM_I` register probes.
   * Manages shared Hat2 SPI bus mutexes so MicroSD + CC1101 + nRF24/LoRa can safely coexist on separate CS pins.
   * Gates `EXT_5V` and `3V3_L2` rails with **battery-voltage protection** (warns or refuses `EXT_5V` boost below configurable battery threshold, e.g., 15%, to avoid brownouts on the 250 mAh cell).

5. **`ar_security` — Permissions & Safety Gate**
   * Every app declares capabilities in `manifest.json` (e.g., `["usb_hid", "wifi", "fs_sd"]`).
   * Sensitive actions (BadUSB script execution, Sub-GHz/IR transmit, `EXT_5V` enable) require explicit on-device physical button confirmation.
   * Hardware **Kill Chord** (e.g., Hold `KEY1 + KEY2` for 1.5s) is handled in Core 0 ISR/task and calls `wasm_runtime_terminate()` to immediately kill frozen/infinite-loop Wasm apps and return to the launcher.

---

## 5. Wasm App Contract & Host ABI (`stickos_v1`)

### 5.1 Runtime Choice: WAMR Fast Interpreter
* Uses **WAMR (WebAssembly Micro Runtime)** in **Fast Interpreter** mode (~60–100 KB flash), with heap and linear memory allocated via `MALLOC_CAP_SPIRAM`.
* Avoids Xtensa AOT executable-memory complexity while supporting apps compiled from **Rust, C, C++, Zig, TinyGo, or AssemblyScript**.
* Heavy math/DSP (FFT, pitch detection, AES/TOTP crypto, protocol decoding, compression) runs as **native Xtensa/ESP-DSP host functions** called from Wasm.

### 5.2 Cartridge Package Format (`.stx` or App Folder)

```text
/apps/ir_debugger/
├── manifest.json   # id, name, version, icon (32x32 RGB565), profile, permissions[], hw_requires[]
├── app.wasm        # Standard wasm32-unknown-unknown binary (typically 8–120 KB)
└── assets/         # Optional icons, fonts, lookup tables
```

### 5.3 Minimal, High-Performance Syscall ABI

| Namespace | Key Host Functions | Notes |
| :--- | :--- | :--- |
| **`gfx_*`** | `gfx_fb_ptr()`, `gfx_present()`, `gfx_rect()`, `gfx_text()`, `gfx_blit()` | Exposes a 64.8 KB RGB565 framebuffer in Wasm memory + DMA flush so apps hit 60 fps without per-pixel call overhead |
| **`input_*`** | `input_poll()`, `input_imu_read()`, `input_gesture_pop()` | Buttons (short/long/double/chord) + BMI270 accel/gyro/tilt/gestures |
| **`ir_*`** | `ir_rx_start()`, `ir_rx_read()`, `ir_rx_stop()`, `ir_tx_send()` | Automatically invokes `ar_ir` amp muting + ghost-pulse settle |
| **`audio_*`** | `audio_mic_start()`, `audio_fft_read()`, `audio_tone()`, `audio_wav_play()`, `sr_listen()` | Native ESP-DSP FFT & ESP-SR wake-word hooks |
| **`net_*`** | `wifi_scan()`, `http_req()`, `ble_scan()`, `ble_gatt_open/rw()`, `ble_hid_send()`, `espnow_send/recv()`, `mqtt_pub()` | Profile-gated Wi-Fi, BLE Central/Peripheral (e.g., ChameleonUltra NUS), and ESP-NOW peer links |
| **`usb_*`** | `usb_set_mode()`, `usb_hid_key()`, `usb_stream_write/read()`, `usb_host_cdc_rw()` | Drives Device HID/WebUSB/SD-MSC and optional USB-OTG Host CDC (wired Chameleon/ESP32 serial) |
| **`vfs_*`** | `vfs_open()`, `vfs_read()`, `vfs_write()`, `vfs_list()`, `vfs_has_sd()` | Sandboxed `/data/<app>` + shared `/sd` libraries |
| **`bus_*`** | `bus_i2c_xfer()`, `bus_spi_xfer()`, `bus_uart_rw()`, `bus_gpio_cfg()`, `bus_rail_set()`, `bus_detect()` | Unified Hat2/Grove expansion API |
| **`sys_*`** | `sys_millis()`, `sys_yield()`, `sys_battery()`, `sys_notify()`, `sys_save_state()` | Must call `sys_yield()` in frame loop for cooperative scheduling |

---

## 6. Future Hardware Expansions & SD Card Architecture

The M5StickS3's 16-pin **Hat2-Bus** + bottom **Grove Port.A** make it a miniature modular platform. Defining a **StickOS Hat2 Pinout Standard** upfront guarantees that custom PCBs, breadboard prototypes, and off-the-shelf breakouts can stack or coexist cleanly.

### 6.1 Proposed StickOS Hat2 Standard Pinout Convention

By reserving a shared SPI bus and standardized Chip Selects across Hat2 GPIOs, multiple peripherals (like **MicroSD + CC1101 + nRF24**) can live on a single compact PCB:

| Hat2 Pin | GPIO | Standard StickOS Role | Notes / Alternate Use |
| :--- | :--- | :--- | :--- |
| Pin 2 | `G5` | `SPI_SCK` (Shared Expansion SPI Clock) | Or SDMMC `CLK` in dedicated 4-bit SD mode |
| Pin 4 | `G4` | `SPI_MOSI` (Shared Expansion SPI MOSI) | Or SDMMC `CMD` |
| Pin 6 | `G6` | `SPI_MISO` (Shared Expansion SPI MISO) | Or SDMMC `D0` |
| Pin 8 | `G7` | `SPI_CS0` — **MicroSD Card CS** | Primary storage slot (or SDMMC `D1`) |
| Pin 7 | `G1` | `SPI_CS1` — **Primary RF / Radio CS** (CC1101 / SX1262 LoRa) | Or SDMMC `D2` |
| Pin 14 | `G2` | `SPI_CS2` — **Secondary Module CS** (nRF24 / MCP2515 CAN / NFC) | Or SDMMC `D3` |
| Pin 16 | `G3` | `EXP_IRQ0` — Radio / Module Interrupt (e.g., CC1101 GDO0 / LoRa DIO1) | ADC capable |
| Pin 9 | `G8` | `EXP_IRQ1` / `HAT_ID_ADC` — Secondary IRQ or resistive Hat-ID sense | ADC capable |
| Pin 10 | `G43` | `EXP_UART_TX` — Hardware UART TX (GPS, RS-485, Serial Console) | Shared w/ UART0 |
| Pin 12 | `G44` | `EXP_UART_RX` — Hardware UART RX (GPS, RS-485, Serial Console) | Shared w/ UART0 |
| Pin 5 | `G0` | *Avoid for active drivers* (ESP32-S3 BOOT strapping pin) | Safe only as normally-HIGH button/detect |
| Grove | `G9/G10` | `EXT_I2C` (`SDA` / `SCL`) — Plug-and-play Grove Units & Hat ID EEPROM | Always free even when SPI + UART are busy! |
| Power | `3V3_L2` | Switched 3.3V logic rail for SD/RF/Sensors (auto-off in sleep!) | Powered by M5PM1 |
| Power | `EXT_5V` | Switchable 5V boost rail (Grove / high-power sensors) | Battery-guarded |
| Power | `5V_IN` / `BAT` | External Battery Sled input | Powers StickS3 from Backpack Hat |

### 6.2 Expansion Hardware Roadmap

#### Tier 1 — Foundation: Storage & Battery
1. **MicroSD Card Hat2 (Compact Top Cap):**
   * Uses `SPI_SCK/MOSI/MISO` + `CS0` (`G7`) + `3V3_L2` (so SD idle current drops to 0 µA during sleep!).
   * Optional mode switch/wiring for **4-bit SDMMC** (`G1–G7`) when high throughput is needed (uncompressed audio recording, continuous logic capture).
   * Unlocks: huge `.wasm` app library, USB-MSC drag-and-drop, Flipper-compatible IRDB/Sub-GHz databases, multi-hour audio/PCAP/vibration logs, offline MultiNet voice models.
2. **"Pro Backpack" Sled (MicroSD + 1200–1500 mAh LiPo + Pass-Through Header):**
   * Clips onto the magnetic back of the StickS3 and feeds `5V_IN` (or protected `BAT`), multiplying runtime 5–6× while embedding a flush MicroSD slot and exposing a top Hat2 pass-through for RF/sensor caps.

#### Tier 2 — Wireless, RF & Positioning
3. **Sub-GHz RF Hat2 (`CC1101` — 315/433/868/915 MHz):** Plugs into shared SPI (`CS1` + `G3` GDO0) with SMA antenna; pairs with MicroSD for signal capture/replay/analysis.
4. **2.4 GHz RF Hat2 (`nRF24L01+ PA/LNA`):** Shares SPI (`CS2` + `G8` CE) for 2.4 GHz spectrum scanning, wireless peripheral auditing, and custom telemetry links.
5. **"Hydra" Multi-Tool Hat2 (MicroSD + CC1101 + nRF24L01+):** All three on one tiny Hat2 PCB using `CS0`, `CS1`, `CS2` + `3V3_L2` power gating.
6. **LoRa / Meshtastic Hat2 (`SX1262` + Optional GPS):** Uses SPI (`CS1`) for LoRa and `G43/G44` UART for GPS—turns StickS3 into a pocket off-grid communicator/tracker.
7. **GPS / GNSS Grove Unit (`AT6558` / `ATGM336H` / `u-blox`):** Plugs into `G43/G44` or Grove UART for wardriving, speed/altitude logging, and Stratum-1 pocket NTP/PPS timing.

#### Tier 3 — NFC, Industrial & Automotive
8. **NFC / RFID Hat2 or Grove (`PN532` or `ST25R3916` 13.56 MHz + Optional 125 kHz LF):** Read, analyze, log, and emulate access cards, Amiibo/NTAG, and transit tags.
9. **Automotive CAN-Bus / OBD-II Hat2 (`MCP2515` SPI or ESP32-S3 internal TWAI + `SN65HVD230` transceiver):** Live vehicle telemetry, DTC fault reader/clearer, CAN frame sniffer to SD.
10. **RS-485 / Modbus & Isolated UART Hat2:** Industrial PLC, solar inverter, and BMS diagnostics straight from your pocket.

#### Tier 4 — Imaging, Sensing & Bench Probes
11. **Thermal IR Camera Grove (`MLX90640` 32×24):** Live false-color thermal imager on the 135×240 screen for spotting hot PCB components, fuses, and HVAC leaks.
12. **USB-C / DC Power Profiler Grove (`INA226` / `INA219`):** High-precision voltage, current, wattage, and mAh capacity grapher with CSV logging to SD.
13. **Protected Bench Probe Hat2:** ESD-protected 8-channel logic analyzer header + resistive voltage dividers (0–24 V safe ADC probing) + continuity buzzer/LED.
14. **Laser Rangefinder / ToF Grove (`VL53L1X` / `VL53L5CX` 8×8 depth matrix):** Pocket laser tape measure & 3D surface mapper.
15. **Environmental & Air Quality Grove (`BME688`, `SCD41` CO₂, `PMS5003` PM2.5, Geiger counter):** Pocket air-quality/radiation monitor with long-term SD logging.
16. **Control & Input Hat2 (Rotary Encoder / 5-Way Thumbstick / Mini-Keypad):** Tactile upgrade for apps like the logic analyzer, synthesizer, or retro games.
17. **Hardware Security Hat2 (`ATECC608B` Secure Element / Fingerprint Unit):** Hardware-backed key storage for SSH/FIDO2/TOTP/password vault apps.

### 6.3 Companion Device Interoperability (ChameleonUltra, M5StickC Plus2 & Other ESP32s)

Because the StickS3 has onboard BLE 5, Wi-Fi/ESP-NOW, USB-OTG, and Grove Port.A, it can speak to and control external smart gadgets **with zero extra Hat2 hardware**—turning the StickS3 into a pocket command screen for headless tools and older ESP32 boards.

#### A. ChameleonUltra / ChameleonLite (Standalone Pocket Screen & Controller)
The ChameleonUltra is normally headless and requires a phone app. StickOS implements a native/Wasm **BLE GATT Client** speaking the ChameleonUltra's **Nordic UART Service (NUS)** binary frame protocol:
* **BLE GATT UUIDs:** Service `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` · RX Write `6E400002-...` · TX Notify `6E400003-...`
* **Binary Frame Protocol (Big-Endian, 10–522 bytes):**
  `[SOF=0x11] [LRC1=0xEF] [CMD:2] [STATUS:2] [LEN:2] [LRC2] [DATA:LEN] [LRC3]` where `LRC = ((~sum) + 1) & 0xFF`.
* **Optional Wired Fallback:** USB-OTG Host CDC-ACM over a direct USB-C to USB-C cable (same binary frame protocol, zero BLE pairing needed).
* **Capabilities Unlocked on StickS3:**
  * View & switch all 8 Chameleon slots by **human-readable slot nicknames** + active HF/LF mode & battery percentage.
  * Trigger live **HF (ISO14443A / MIFARE / NTAG) & LF (EM410x / HID)** tag scans and display UID/ATQA/SAK directly on the 135×240 screen.
  * Pull **MFKey32 reader detection logs** off the Chameleon, compute/store recovered keys, and back up or restore tag dumps directly to `/flash` or `/sd/chameleon/`.

#### B. M5StickC Plus2 (`ESP32-PICO-V3-02`) & Generic ESP32 Fleet (`StickLink`)
StickOS defines a lightweight, transport-agnostic messaging layer (**`StickLink`**) so a StickS3 can discover, read telemetry from, push commands to, or tether with an **M5StickC Plus2**, Cardputer, or any ESP32 (Classic / S2 / S3 / C3 / C6):
1. **ESP-NOW (`StickLink-RF`, Zero-Router Wireless):**
   * Works natively across all Espressif chips (including the M5StickC Plus2's `ESP32-PICO-V3-02`), encrypted with optional PMK/LMK keys, with simple packet chunking for files/dumps/JSON telemetry.
   * Ideal for turning an older M5StickC Plus2 into a **remote wireless IR blaster, drop-in motion/temp sensor node, Hat1 carrier, or Wi-Fi/BLE scout** controlled from the StickS3.
2. **BLE GATT Client (`StickLink-BLE` & Generic NUS):**
   * Connects to any ESP32 advertising Nordic UART or custom GATT characteristics (e.g., sensor telemetry, Marauder/companion CLI, or low-power beacons).
3. **Wired Grove-to-Grove Link (`StickLink-Wire`):**
   * Direct HY2.0-4P cable between **StickS3 Port.A (`G9` / `G10`)** and **M5StickC Plus2 Port.A (`G32` / `G33`)** running high-speed UART (up to 921.6 kbps) or I2C master/slave.
   * **Critical Safety Guard in `ar_bus`:** When `Grove-Link` mode is active, the StickS3 **must keep `EXT_5V` OFF** (or use a 3-wire GND/TX/RX cable) so the StickS3 and Plus2 5V boost rails never back-feed each other.
4. **Wi-Fi HTTP / WebSocket Bridge:**
   * Pulls data from or controls ESP32s already running **ESPHome, WLED, Tasmota, Bruce, or custom REST/WS endpoints**.
5. **Optional `StickLink-Node` Micro-Firmware:**
   * A tiny standalone ESP-IDF/Arduino sketch you can flash onto an M5StickC Plus2 or spare ESP32 so it immediately appears in the StickS3's device list as a plug-and-play remote sensor/IO/IR/RF node.

---

## 7. UX & Companion Web App ("StickOS Studio")

### 7.1 On-Device Navigation Grammar (135×240 + 3 Buttons + IMU)
* **Short Press `KEY1` (Front):** Confirm / Select / Primary Action.
* **Short Press `KEY2` (Side):** Next item / Cycle mode.
* **Long Press `KEY2`:** Context menu / Back.
* **Wrist Tilt (Optional Toggle):** Smooth BMI270 tilt-to-scroll through app carousels and long lists.
* **Quick-Switch (`Power` double-tap):** Instant Alt-Tab between App Slot A and App Slot B in PSRAM.
* **Kernel Kill Chord (Hold `KEY1 + KEY2` 1.5s):** Force-terminates hung Wasm apps cleanly and returns to Launcher.
* **System Settings Menu (Persisted in NVS):** Display rotation (`Left-Hand / Right-Hand Landscape` `rot 1 / rot 3` + `Portrait`, with automatic BMI270 screen-axis transform), brightness, auto-sleep timeouts, USB mode switcher, and speaker volume.

### 7.2 Browser Companion (`StickOS Studio`)
A single static HTML/JS app (hosted locally or on GitHub Pages, works offline as a PWA) talking to the StickS3 over **WebUSB / WebSerial** (or local Wi-Fi AP):
* **App Manager:** Drag-and-drop `.wasm` / `.stx` installs to `/flash` or `/sd`, browse community catalog, inspect PSRAM/flash usage.
* **Logic Analyzer & Oscilloscope UI:** Renders high-speed traces streamed from the 2.5 MB PSRAM capture buffer with UART/I2C/SPI/1-Wire protocol decoders.
* **Macro & IR Studio:** Visual editor for chaining BMI270 gestures -> IR blasts / BLE HID / Wi-Fi webhooks; import Flipper `.ir` files directly.
* **BadUSB & Keymap Editor:** Write, lint, and push DuckyScript payloads safely.
* **Live Screen Mirror & Remote Control:** Stream the 135×240 framebuffer to a PC monitor for demos, screenshots, or debugging.

---

## 8. Comprehensive Add-On App Catalog (To Build Later)

> **Legend — Hardware Tags:**  
> `[Base]` = Works on stock M5StickS3 (8 MB Flash) · `[SD]` = Needs/enhanced by MicroSD · `[Chameleon]` / `[ESP32]` = Wireless/wired companion device (no Hat2 needed) · `[CC1101]` / `[nRF24]` / `[LoRa]` / `[NFC]` / `[GPS]` / `[CAN]` / `[Thermal]` / `[INA226]` / `[ToF]` / `[Env]` / `[Probe]` = Expansion Hat2/Grove.

### A. Bench, Electronics & Hardware Diagnostics
| App | Hardware | What It Does |
| :--- | :--- | :--- |
| **WebSerial Logic Analyzer** | `[Base]` `[Probe]` | Captures up to 8 channels on Hat2 (`G1–G8`) into the 2.5 MB PSRAM buffer and streams waveforms to StickOS Studio for UART/I2C/SPI/1-Wire decoding. |
| **Pocket Oscilloscope** | `[Base]` `[Probe]` | Samples Hat2 ADC pins (`G1–G8`) with trigger modes (rising/falling), Vpp/freq readout, and live trace on the ST7789P3. |
| **I2C Bus Scanner & Register Peek** | `[Base]` | Sweeps Grove/Hat2 I2C, identifies known chips via `WHO_AM_I`, and lets you live-read/write registers. |
| **Pocket UART Serial Terminal** | `[Base]` `[SD]` | Inspects router/MCU boot logs on `G43/G44` with auto-baud detection, hex/ASCII toggle, and log-to-SD. |
| **PWM, Servo & Fan Exerciser** | `[Base]` | Generates exact PWM frequencies (1 Hz–40 MHz) and duty cycles to test servos, ESCs, LED dimmers, and 4-pin PC fans. |
| **Frequency Counter & Pulse Meter** | `[Base]` | Uses ESP32-S3 PCNT/RMT hardware to measure crystal oscillators, tachometer RPMs, and PWM pulse widths. |
| **Continuity & Voltage Probe** | `[Base]` `[Probe]` | Audible speaker beep continuity tester + DC voltage readout using a simple resistive divider plug. |
| **SPI Flash / EEPROM Dumper** | `[Base]` `[SD]` | Reads/verifies/backs up 24xx I2C EEPROMs and 25xx SPI Flash chips straight onto MicroSD. |
| **WS2812 / NeoPixel Tester** | `[Base]` | Drives addressable RGB/RGBW LED strips via RMT to test dead pixels, color order, and current draw. |
| **USB/DC Power Meter & Logger** | `[INA226]` `[SD]` | Live V / A / W / mAh grapher for testing chargers, solar panels, and embedded boards. |
| **Thermal PCB Inspector** | `[Thermal]` `[SD]` | Live 32×24 false-color thermal camera with hotspot crosshairs and BMP/CSV snapshot to SD. |
| **Component Reference & Pinout Cheat Sheet** | `[Base]` `[SD]` | Offline resistor color-code calculator, SMD code lookup, and common IC/connector pinouts. |

### B. Audio, Music, Acoustics & Offline Voice (ES8311 + AW8737 + ESP-SR)
| App | Hardware | What It Does |
| :--- | :--- | :--- |
| **60 fps FFT Spectrum Analyzer** | `[Base]` | Native ESP-DSP real-time frequency bars & scrolling spectrogram waterfall from the onboard MEMS mic. |
| **Chromatic Guitar & Instrument Tuner** | `[Base]` | Zero-latency autocorrelation/YIN pitch detector with crisp needle gauge, strobe mode, and alternate tunings. |
| **Offline Voice Command Launcher** | `[Base]` `[SD]` | WakeNet wake-word triggers macros/apps completely offline; expanded MultiNet command packs load from SD. |
| **Pocket dB SPL Meter & Noise Logger** | `[Base]` `[SD]` | Tracks real-time, peak, and rolling average decibels; logs workplace/room noise history to CSV on SD. |
| **Acoustic Tone & Sweep Generator** | `[Base]` | Outputs sine, square, triangle, pink/white noise, and log sweeps for speaker polarity and audio cable tracing. |
| **Haptic / Visual / Audio Metronome** | `[Base]` | Hardware-timer accurate BPM clicker with visual screen strobe, subdivisions, and tap-tempo. |
| **Pocket Voice Memo Recorder** | `[SD]` | One-button instant WAV/ADPCM voice notes using the ES8311 MEMS mic, timestamped onto MicroSD. |
| **Mini Chiptune / Drum Sequencer** | `[Base]` `[SD]` | 4-channel step sequencer & mini synth playing out of the AW8737 speaker or over BLE MIDI. |
| **BLE MIDI Gesture Controller** | `[Base]` | Turns wrist pitch/roll/yaw (BMI270) and buttons into wireless MIDI CC expression controls for DAWs/synths. |
| **DTMF & AFSK / Morse Encoder-Decoder** | `[Base]` | Generates and decodes DTMF phone tones, Morse code (CW audio + visual), and basic packet tones. |

### C. IR, Smart Home & Gesture Automation
| App | Hardware | What It Does |
| :--- | :--- | :--- |
| **Universal IR Clone & Protocol Inspector** | `[Base]` `[SD]` | Uses `ar_ir` auto-amp-muting to cleanly capture NEC/Sony/RC5/Samsung/raw AC remotes, inspect pulse timings, and store JSON/Flipper `.ir` files. |
| **IR TV-B-Gone / Universal Power Sweeper** | `[Base]` `[SD]` | Cycles through curated power-off code libraries (massive Flipper IRDB packs supported via SD). |
| **Macro & Rule Engine ("If Tilt Then Blast")** | `[Base]` | Chains BMI270 gestures, buttons, or voice wake-words to multi-step sequences (IR -> wait -> BLE HID -> Wi-Fi webhook). |
| **Home Assistant / MQTT Pocket Remote** | `[Base]` | Sends REST webhooks or MQTT commands to toggle lights, scenes, garage doors, and view sensor states. |
| **Air-Gesture Presentation Wand** | `[Base]` | Flick right/left for next/prev slide over BLE HID, hold button for timer vibration/visual cue. |
| **Automatic Desk-Stand Dashboard** | `[Base]` | Sleeps at ~52–102 µA when flat; wakes on tilt into a live clock, server uptime monitor, weather, or MQTT tile. |
| **Wake-on-LAN (WoL) Trigger** | `[Base]` | One-click magic packet launcher to wake home PCs, NAS boxes, or homelab servers over Wi-Fi. |

### D. USB-C OTG, Security, Auditing & Networking
| App | Hardware | What It Does |
| :--- | :--- | :--- |
| **BadUSB / DuckyScript Runner** | `[Base]` `[SD]` | Hot-swaps USB-OTG to HID keyboard/mouse to run IT automation or authorized pentest scripts (button-confirmed). |
| **Wireless BT-to-USB HID Bridge** | `[Base]` | Pairs to a phone over BLE and types into any plugged-in PC/server/BIOS over USB-C. |
| **Wi-Fi Spectrum & Channel Visualizer** | `[Base]` | Graphs 2.4 GHz AP congestion by channel, tracks live RSSI signal-strength meter for AP placement. |
| **Wi-Fi Packet / Beacon Monitor & PCAP Logger** | `[Base]` `[SD]` | Promiscuous-mode management frame monitor (deauth detector, probe analyzer) writing standard `.pcap` files to SD. |
| **BLE Scanner, Beacon Tracker & "Hot/Cold" Finder** | `[Base]` | Lists nearby BLE devices, decodes Apple/AirTag/Tile/Eddystone frames, and plays Geiger-style proximity beeps to find lost tags. |
| **LAN Ping, Port & mDNS Discovery Tool** | `[Base]` | Joins Wi-Fi to ping hosts, check open TCP ports, and list local `.local` mDNS services without a laptop. |
| **Air-Gapped TOTP / 2FA Vault** | `[Base]` | Stores PIN-encrypted 2FA secrets locally (zero Wi-Fi/BLE) and displays rotating 6-digit codes. |
| **USB Hardware Password / Snippet Typer** | `[Base]` | Types long recovery keys, Wi-Fi passwords, or terminal macros over USB-HID after button-PIN unlock. |
| **BLE Mouse Jiggler / Anti-Sleep Dongle** | `[Base]` | Subtle USB-HID or BLE cursor nudger to keep kiosks/builds awake during long installs. |
| **Captive Portal / Local File Share AP** | `[Base]` `[SD]` | Spins up an ad-hoc Wi-Fi hotspot serving files from `/sd/share` over HTTP to any phone browser. |
| **ESP-NOW Mesh Pager / Chat** | `[Base]` | Zero-infrastructure, low-latency text/status messaging between multiple StickS3 units. |

### E. Expansion-Powered: Sub-GHz RF, LoRa, NFC & Automotive
| App | Hardware | What It Does |
| :--- | :--- | :--- |
| **Sub-GHz Frequency Analyzer & Capture/Replay** | `[CC1101]` `[SD]` | Detects peak Sub-GHz frequency (315/433/868/915 MHz), records raw/decoded OOK/FSK signals to SD, and replays authorized remotes. |
| **433 MHz Weather / TPMS / Sensor Decoder** | `[CC1101]` `[SD]` | Passively decodes ISM weather stations, tire pressure sensors (TPMS), and doorbell/motion sensors. |
| **2.4 GHz Scanner & nRF24 Inspector** | `[nRF24]` | High-speed 126-channel 2.4 GHz waterfall scanner (great for spotting Wi-Fi/BT/Zigbee/RC interference). |
| **Off-Grid LoRa Text Pager & Beacon** | `[LoRa]` `[GPS]` `[SD]` | Long-range point-to-point or Meshtastic-compatible pocket communicator with GPS location sharing and message history. |
| **NFC / RFID Reader, Dumper & Emulator** | `[NFC]` `[SD]` | Inspects 13.56 MHz MIFARE/NTAG/ISO14443 tags, saves dumps to SD, emulates UIDs/NDEF links, and triggers StickOS macros on tap. |
| **OBD-II / CAN-Bus Live Gauge & Fault Scanner** | `[CAN]` `[SD]` | Displays live RPM, coolant temp, boost, battery voltage; reads/clears DTC error codes; logs CAN traffic to SD. |
| **RS-485 / Modbus Field Debugger** | `[RS485]` `[SD]` | Polls industrial sensors, solar inverters, and LiFePO4 BMS packs right from the pocket. |

### F. Motion, Field, GPS & Environmental Utilities
| App | Hardware | What It Does |
| :--- | :--- | :--- |
| **Digital Spirit Level & Clinometer** | `[Base]` | Dual-axis bubble level + numeric pitch/roll angle readout with audible 0°/45°/90° chime. |
| **Vibration & Bearing Diagnostic Logger** | `[Base]` `[SD]` | High-rate BMI270 accelerometer FFT + peak-G logging to spot unbalanced fans, drones, motors, or appliances. |
| **Laser Tape Measure & Area Calculator** | `[ToF]` | Point-and-shoot distance, height, and room area/volume calculator with running sum. |
| **GPS Speedometer, Altimeter & GPX Tracker** | `[GPS]` `[SD]` | Pocket bike/hike trip computer logging standard `.gpx` tracks to MicroSD. |
| **Wardriving Wi-Fi/BLE Geo-Mapper** | `[GPS]` `[SD]` | Logs Wi-Fi/BLE sightings with GPS coordinates in Wigle-compatible CSV format onto SD. |
| **Pocket Air Quality & CO₂ Monitor** | `[Env]` `[SD]` | Tracks CO₂, VOCs, temp, humidity, and pressure with trend sparklines and ventilation alerts. |
| **Tilt-Compensated Compass** | `[Mag]` | Combines BMI270 tilt data with an external magnetometer for accurate pocket bearings. |

### G. Everyday Pocket Utilities & Productivity
| App | Hardware | What It Does |
| :--- | :--- | :--- |
| **Flip-to-Pause Pomodoro & Focus Timer** | `[Base]` | Flipping face-down pauses and triggers low-power sleep; flipping up resumes automatically. |
| **Ultra-Low-Power Tally Counter & Lap Stopwatch** | `[Base]` | Multi-channel counter/stopwatch running at 10 MHz idle for multi-day battery life. |
| **QR Code & Barcode Wallet** | `[Base]` `[SD]` | Crisp full-screen QR display for Wi-Fi guest login, vCard contact share, loyalty cards, or crypto addresses. |
| **Pocket Dice / RNG / Coin Flip** | `[Base]` | Shake-to-roll (BMI270) polyhedral RPG dice (`d4`–`d100`) using ESP32-S3 hardware TRNG. |
| **BLE Camera Shutter & Teleprompter Remote** | `[Base]` | Discreet wrist/pocket trigger for phone camera photos, video start/stop, or scrolling scripts. |
| **E-Book / Markdown Note & Cheat-Sheet Viewer** | `[SD]` | Scroll short reference docs, checklists, or flight/dive/field procedures stored as `.txt`/`.md` on MicroSD. |
| **Mini Calculator & Unit/Hex Converter** | `[Base]` | Quick programmer's hex/dec/bin and engineering unit converter. |

### H. Creative, Badges & Instant-Load Micro-Games
| App | Hardware | What It Does |
| :--- | :--- | :--- |
| **Animated Name Badge & Pixel Art Scroller** | `[Base]` `[SD]` | Loops animated GIF/sprite badges, custom scrolling banners, or sound-reactive equalizer badges from SD. |
| **Ambient Desk Pet / Status Orb** | `[Base]` | Procedural virtual companion reacting to room sound, tilt, time of day, and battery charge. |
| **Tilt-Controlled Marble Maze** | `[Base]` | Uses BMI270 pitch/roll physics at 60 fps—classic showcase for Wasm framebuffer speed. |
| **Classic Pocket Arcades** | `[Base]` | Instant-load `.wasm` cartridges: Snake, Tetris, Pong, Flappy Bird, 2048, Minesweeper, Space Invaders. |
| **Chip-8 / Pico-Mini Bytecode Runner** | `[SD]` | Tiny emulator cartridge that loads classic Chip-8 ROMs straight from `/sd/roms/`. |

### I. Multi-Device & Companion Control (ChameleonUltra, M5StickC Plus2 & ESP32s)
| App | Hardware | What It Does |
| :--- | :--- | :--- |
| **ChameleonUltra Pocket Controller** | `[Base]` `[Chameleon]` | Wirelessly connects over BLE NUS (or USB-OTG Host CDC) to switch all 8 named slots, toggle Reader/Emulator mode, view HF/LF UIDs, and monitor Chameleon battery—no phone needed. |
| **Chameleon Dump Vault & MFKey32 Helper** | `[Base]` `[Chameleon]` `[SD]` | Reads MIFARE/NTAG/EM410x dumps from ChameleonUltra into `/flash` or `/sd/chameleon/`, loads saved cards into any slot on the fly, and pulls MFKey32 reader detection logs. |
| **StickLink ESP-NOW Hub & Telemetry Monitor** | `[Base]` `[ESP32]` | Auto-discovers nearby M5StickC Plus2 and ESP32 nodes over ESP-NOW, graphs live sensor/battery feeds, and lets you send remote GPIO/IR/relay triggers. |
| **M5StickC Plus2 Tethered Companion & Hat1 Bridge** | `[Base]` `[ESP32]` | Connects over ESP-NOW or Grove-to-Grove UART (`G9/G10` <-> `G32/G33`, `EXT_5V` off) so an older StickC Plus2 acts as a remote IR repeater, spare screen, or legacy Hat1 sensor carrier. |
| **Universal BLE UART / GATT Explorer** | `[Base]` `[ESP32]` | Connects to any BLE peripheral (Nordic UART, ESP32 sensors, smart gadgets), browses services/characteristics, and streams live notifications or sends hex/text commands. |
| **ESP32 Fleet Control (WLED / ESPHome / REST)** | `[Base]` `[ESP32]` | Quick pocket controller for Wi-Fi ESP32 devices—toggle ESPHome switches, pick WLED presets, or query custom JSON status endpoints. |
| **Pocket ESP32 Serial Monitor & Field Flasher** | `[Base]` `[ESP32]` `[SD]` | Connects via Grove/Hat2 UART (`G43/G44` or `G9/G10`) to view live logs from another ESP32 and (with `/sd`) flash `.bin` firmware images onto field ESP32s without a laptop. |

---

## 9. Phased Build Roadmap

Every phase produces a verifiable milestone on real M5StickS3 hardware before moving to the next:

| Status | Phase | Milestone | Key Deliverables & Exit Criteria |
| :---: | :---: | :--- | :--- |
| `[x]` | **Phase 0** | **Repo & Hardware Bring-Up** | ✅ Verified on `ESP32-S3-PICO-1 (rev v0.2)`: PlatformIO + ESP-IDF v5.4.2, exact 8 MB QIO `partitions.csv`, 8 MB Octal PSRAM (`8187 KB` free), `ST7789P3`, `M5PM1`, `BMI270`, `ES8311`, `AW8737`, `RMT IR`, buttons. |
| `[x]` | **Phase 1** | **The Hardware Arbiter Kernel** | ✅ Verified on StickS3: `ar_ir` (auto AW8737 mute + 350 ms GPIO 42 ghost-pulse settle + NEC/RAW RMT + TX), `ar_power` (3-tier DFS/Light/Deep sleep + NVS checkpoint + USB-tethered guard), `ar_profile` DRAM monitor + PSRAM retention canary. |
| `[x]` | **Phase 2** | **WAMR Cartridge Runtime in PSRAM** | ✅ Verified on StickS3: WAMR Fast Interpreter on Core 1 `pthread` with 16-byte-aligned PSRAM allocator, `stickos_v1` ABI (64.8 KB shared FB), Core 0 Kill-Chord (`KEY1+KEY2` 1.5s), **10× Slot A↔B hot-swaps avg `26.33 ms`, `0 B` DRAM leak**. |
| `[x]` | **Phase 3** | **Unified VFS, SD Card & StickOS Studio** | ✅ Verified on StickS3: LittleFS `/flash` (`3712K`) + hot-plug Hat2 SPI MicroSD `/sd` overlay (`/apps/` merge + sandboxed `/data/<app_id>/`), `ar_usb` zero-driver Composite CDC (`COM5`) + WebUSB WinUSB (`PID 0x4001`) + SD-MSC (`PID 0x4002`), Settings menu (`Rot 1/3` NVS + IMU flip), and **StickOS Studio v0.1** (`studio/`). |
| `[x]` | **Phase 4** | **Flagship Base Apps (No Expansion Needed)** | ✅ Verified on StickS3: `ar_audio` (ES8311 MEMS mic + 256-pt FFT + YIN tuner + cadence trigger), `ar_logic` (8-ch Hat2 `G1–G8` PSRAM capture), `ar_usb` `USB_MODE_HID` (`PID 0x4003`), and all 5 flagship `.wasm` apps (`ir_cloner`, `fft_tuner`, `voice_cmd`, `logic_probe`, `badusb_pad`) + live StickOS Studio (`http://localhost:8080`). |
| `[x]` | **Phase 5** | **Companion Device Interop (ChameleonUltra, Plus2 & ESP32s)** | ✅ Verified on StickS3 & M5StickC Plus2: `ar_chameleon` NimBLE NUS Central + `chameleon_ctrl.wasm`, `ar_sticklink` ESP-NOW/Grove-Link (`EXT_5V` forcibly OFF) + `sticklink_hub.wasm`, and `companion/sticklink_node_plus2` flashed & running on M5StickC Plus2 (`COM3`). |
| `[x]` | **Phase 6** | **Expansion Bus & Driver Ecosystem** | ✅ Verified on StickS3 (`v0.6.2-polish`): `ar_bus` shared SPI3/CS + Grove I2C `WHO_AM_I` + 15% `EXT_5V` guard, native drivers & apps for **CC1101**, **PN532**, **SX1262 LoRa/GPS**, **MLX90640 Thermal**, full 4-wave UI/module polish (RAW IR replay, 3× Tuner + Tone Gen, DuckyScript parser, Studio v0.2). |
| `[x]` | **Phase 7** | **SDK & Community Cartridge Ecosystem** | ✅ Completed & Verified: Published `sdk/` (**C**, **Zig**, **Rust `no_std`** templates + `sdk/cli/stickos_cli.py` scaffolder & ABI validator passing 23/23 `.wasm` binaries), zero-install **PC/Browser `stickos_v1` Wasm Simulator** (`studio/sim.js`), and **StickOS Studio v1.0** with a live **8-app Community Cartridge Catalog** (`pomodoro_timer`, `dice_rng`, `tally_stopwatch`, `hex_calc`, `snake_arcade`, `marble_maze`, `hello_c`, `hello_zig` — 1-click Simulate or Install to StickS3). |
