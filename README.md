<p align="center">
  <img src="assets/stickos-logo.png" alt="StickOS Cartridge Logo" width="220" />
</p>

<h1 align="center">StickOS v2.1.1 &middot; Studio v2.3 &middot; Plus2 Companion OS v3.0 (WAMR)</h1>

<p align="center">
  <a href="https://randomsnail.github.io/StickOS/studio/"><img src="https://img.shields.io/badge/Launch%20StickOS%20Studio-Live%20WebUSB%20%2F%20Simulator-f97316?style=for-the-badge" alt="Launch StickOS Studio" /></a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Target-M5StickS3%20%2B%20M5StickC%20Plus2%20%2B%20ESP32-0ea5e9" alt="Target" />
  <img src="https://img.shields.io/badge/Kernel-ESP--IDF%20v5.4.2%20%2B%20WAMR-22d3ee" alt="Kernel" />
  <img src="https://img.shields.io/badge/Wasm%20Cartridges-78%20Verified-10b981" alt="Cartridges" />
  <img src="https://img.shields.io/badge/Web%20Companion-StickOS%20Studio%20v2.3-6366f1" alt="Studio" />
  <a href="#license--notice"><img src="https://img.shields.io/badge/License-MIT-f59e0b" alt="License" /></a>
</p>

> A **zero-flash-wear WebAssembly micro-kernel** for the **M5Stack M5StickS3 (`K150` / `ESP32-S3-PICO-1-N8R8`)** and **M5StickC Plus2 (`K016-P2` / `ESP32-PICO-V3-02`)** that hot-swaps sandboxed `.wasm` cartridges directly in **PSRAM** (`8 MB` Octal on StickS3, `2 MB` Quad on Plus2) with **zero flash wear**, paired with **ChameleonUltra BLE control**, a **Generic ESP32 StickLink Fleet**, and the zero-install **[StickOS Studio v2.3](https://randomsnail.github.io/StickOS/studio/)** browser companion.

---

## Pre-Built Firmware Binaries (`releases/`)

Flash either device in one command (compatible with `esptool`, M5Burner, and ESP Web Tools — see [releases/FLASHING.md](releases/FLASHING.md) for SHA-256 checksums):

| Device | File | Size | Flash Offset / Use |
| :--- | :--- | :---: | :--- |
| **M5StickS3** | `StickOS-v2.1.1-M5StickS3-Full-8MB.bin` | `3,109.2 KB` | **`0x0`** — Full merged image (`dio` bootloader + partitions + `otadata` + StickOS v2.1.1 + `165 KB` bootable recovery at `0x2E0000`) |
| **M5StickC Plus2** | `Plus2-Companion-OS-v3.0-M5StickCPlus2-Full-8MB.bin` | `1,630.5 KB` | **`0x0`** — Full merged ESP-IDF v5.4.2 image (`dio` 8 MB bootloader + dual `2.1 MB` OTA + `3.62 MB` LittleFS + Plus2 OS v3.0 WAMR) |
| **M5StickC Plus2 (OTA)** | `Plus2-Companion-OS-v3.0-OTA-AppOnly.bin` | `1,502.5 KB` | App-only image for cable-free Wi-Fi Web OTA (`Plus2-Setup` → `http://192.168.4.1`) |
| **Android Companion APK** | `StickOS-Studio-v2.3.0-Android.apk` | `2.91 MB` | Offline Android app (Android 8.0+): native USB-C OTG for **StickS3** + **Plus2 (`CH9102`)** + **ESP32 Fleet** + all **63 `.wasm` cartridges** (**37 `v2.0.0`**) bundled |

### Quick Flash Commands (`esptool`)

```bash
# M5StickS3 — Full merged image (hold side Power ~2s until green LED blinks for download mode)
esptool --chip esp32s3 --port COM4 --baud 460800 write_flash -z --flash_mode dio --flash_size 8MB 0x0 releases/StickOS-v2.1.1-M5StickS3-Full-8MB.bin

# M5StickC Plus2 — Full merged v3.0 image (first-time install or upgrade from v2.2)
esptool --chip esp32 --port COM3 --baud 1500000 write_flash -z --flash_mode dio --flash_size 8MB 0x0 releases/Plus2-Companion-OS-v3.0-M5StickCPlus2-Full-8MB.bin
```

*(After flashing the M5StickS3, single-tap the side Power button to boot into StickOS.)*

---

## Ecosystem Overview

```mermaid
flowchart LR
    Studio["StickOS Studio v2.3\n(Chrome / Edge WebUSB + WebSerial + Simulator)"]
    S3["M5StickS3 (StickOS v2.1.1)\n8 MB Flash + 8 MB Octal PSRAM\nWAMR Fast Interpreter · 78 Wasm Cartridges"]
    P2["M5StickC Plus2 (Companion OS v3.0)\n8 MB Flash (3.62 MB LittleFS) + 2 MB PSRAM\nWAMR .wasm Cartridges · 12 Native Apps · RTC · DAC"]
    CU["ChameleonUltra\nBLE NUS Controller & Vault"]
    ESP["Generic ESP32 Fleet\nESP-NOW Ch1 · WebSerial · LAN REST/WLED"]

    Studio <-->|"WebUSB Bulk\n(Apps · Mirror · Live Logic)"| S3
    Studio <-->|"WebSerial 115200\n(.wasm · App Mgr · RTC · Packs)"| P2
    Studio <-->|"WebSerial / HTTP"| ESP
    S3 <-->|"StickLink v2\nESP-NOW Ch1 / Grove UART (5V OFF)"| P2
    S3 <-->|"BLE NUS"| CU
    S3 <-->|"ESP-NOW Ch1"| ESP
```

---

## Key Highlights

### 1. M5StickS3 Micro-Kernel (`StickOS v2.1.1`)
- **Zero-Flash PSRAM App Hot-Swapping:** Runs **WAMR (WebAssembly Micro Runtime)** Fast Interpreter on Core 1 with 16-byte-aligned Octal PSRAM arenas (`26.3 ms` average Slot A ↔ Slot B swap, `0 B` internal DRAM leak). No partition reboots, no flash wear.
- **Hardware Arbiters Over App Hacks:**
  - `ar_ir` — Automatically mutes the **AW8737** speaker amp (`M5PM1 PYG3` LOW) and waits out the `GPIO 42` power-inrush ghost pulse before arming RMT IR RX (NEC + Raw 38 kHz capture & replay).
  - `ar_power` — 3-tier **M5PM1 + BMI270** governor (`240 MHz` Active → `40 MHz` Idle → Light Sleep with PSRAM retained → Deep Sleep with NVS checkpoint).
  - `ar_usb` — Dynamic reboot-free **TinyUSB** personas (`Studio Composite CDC + WebUSB`, `MicroSD MSC`, `USB-HID Keyboard`) plus hands-free `1200-baud` bootloader touch and live `CMD_LOGIC_DUMP` streaming.
  - `ar_bus` — Shared Hat2 SPI3 mutex (`CS0` SD / `CS1` RF / `CS2` Secondary), Grove I2C `WHO_AM_I` auto-detection, and a `15%` battery guard protecting the 250 mAh cell on `EXT_5V`.
  - **Core 0 Kill-Chord & Unified VFS:** Hold `[A]+[B]` for 1.5 s to terminate any frozen `.wasm` app via `wasm_runtime_terminate()`; `/apps/` merges internal LittleFS (`/flash`) and hot-plug MicroSD (`/sd`) transparently.
- **Bootable Failsafe Recovery (`recovery/`):** Standalone `165 KB` ESP-IDF rescue image flashed into `ota_1` (`0x2E0000`) to verify/boot `kernel`, wipe corrupt `/flash` LittleFS superblocks, or force ROM download mode.
- **Verified Footprint (`ESP-IDF v5.4.2`):** `22.8% RAM` (`74.7 KB / 327.7 KB`) · `73.9% Flash` (`2.13 MB / 2.88 MB`).

### 2. StickOS Studio v2.3 (Zero-Install Browser Companion)
Served locally (`studio/`) — runs in Chrome/Edge with **no drivers required**:
- **StickS3 Manager (WebUSB):** Live SRAM/PSRAM/LittleFS/SD/Battery telemetry, 240×135 live screen mirror with **1-click Save PNG**, drag-and-drop `.wasm` installer, **1-click App Data Pusher presets** (BadUSB, TOTP Seeds, QR Wallet, Badge Name, Markdown Note, USB Vault), remote app launch, graceful USB unplug handling, and 1-click bootloader reboot.
- **Community Cartridge Catalog (`63` Verified `.wasm` Apps — `37` Upgraded to `v2.0.0`):** Live **instant search bar** + category filters (*Expansion, Wireless, Audio, Tools, Utility, Games, SDK*) — every app supports **1-click Try in Simulator**, **1-click Install S3**, and **1-click Install Plus2**!
- **Android Companion App (`android/` → `releases/StickOS-Studio-v2.3.0-Android.apk`):** Full offline mobile Studio with a native Kotlin USB-C OTG bridge (`UsbManager` Bulk for StickS3 + `usb-serial-for-android` for Plus2 `CH9102` / ESP32s) and all 63 `.wasm` cartridges bundled on-device.
- **PC/Browser `stickos_v1` Simulator (`studio/sim.js`):** Runs real compiled `.wasm` binaries pixel-for-pixel in the browser with virtual buttons, live running-app badge, BMI270 pitch/roll/shake/flick + **Zero 0° IMU reset**, and simulated audio/radio hooks.
- **Pro Tools:** Live **WebUSB 8-Channel Logic Analyzer Protocol Decoder** (UART / I2C / SPI), **Flipper Zero `.ir` Importer** (file upload, drag-and-drop, or paste → pushes directly to `ir_cloner`), and **Visual Macro & Rule Builder** (`macro_engine/rules.txt`).
- **Plus2 Companion Tab (WebSerial):** Connect your M5StickC Plus2 (`COM3`) alongside your StickS3 — live Heap/PSRAM/LittleFS telemetry, **Modular `.wasm` Cartridge Manager** (install local `.wasm`, 1-click Run/Stop/Delete), checkbox **Add/Remove Built-In Apps**, 1-click Remote Launch, 1-click `BM8563` RTC sync, brightness/volume/rotation controls, and `3.62 MB` LittleFS `/packs/` manager.
- **ESP32 Fleet Tab:** Universal WebSerial console (`115200`/`9600`/`921600`, RTS reset, `@INFO`/`@PING`/`@LED`), downloadable generic `sticklink_node_generic.ino`, and saved LAN ESP32 REST/WLED/ESPHome cards.

### 3. M5StickC Plus2 Companion OS v3.0 — Modular WAMR (`companion/sticklink_node_plus2/`)
Built on **ESP-IDF v5.4.2 + WAMR Fast Interpreter** (`16.3% RAM`, `69.0% Flash`, `2 MB` Quad PSRAM + `3.62 MB` LittleFS + dual `2.1 MB` OTA), turning the **M5StickC Plus2 (`ESP32-PICO-V3-02`)** into a **true modular `.wasm` cartridge device** AND StickLink v2 wingman:
- **Hot-Load StickOS `.wasm` Cartridges in 2 MB PSRAM:** Implements the full `stickos_v1` Host ABI (`gfx_*`, `input_*`, `MPU6886` IMU, `vfs_*`, `G2` buzzer + `SPM1423` mic FFT, `G19` IR TX, `BM8563` TOTP, Wi-Fi/HTTP/WoL/TCP, StickLink v2, Grove I2C, `G36` ADC, LEDC PWM) plus Plus2 bonus syscalls (`p2_dac_set`, `p2_rtc_epoch`). Ships with 2 starter `.wasm` cartridges (`snake_arcade`, `pomodoro_timer`) and supports Core 0 instant exit (`[PWR/C]` click or Hold `[B]`) & hard Kill-Chord (`[A]+[B]` 1.5 s).
- **Offline `BM8563` RTC Time Beacon:** Broadcasts accurate Unix time (`SL_CMD_TIME_SYNC`) so StickS3's air-gapped `totp_vault` and `desk_dash` stay accurate with zero Wi-Fi.
- **True 8-Bit Analog DAC Generator (`G25`/`G26`):** Real hardware analog DC / Sine / Triangle / Sawtooth / Square output (usable locally or controlled remotely from StickS3).
- **12 Toggleable Built-In Companion Apps:** *StickLink Dashboard, BM8563 Clock/Stopwatch & RTC Beacon, MPU6886 Tripwire Sentry, 12+ Brand IR Universal Remote & TV-B-Gone (`G19`), ESP-NOW Pager Chat & RF Range Walk-Tester, True Analog DAC Gen, Telemetry & Grove I2C/G36 ADC Probe, Spirit Level & SPM1423 dB Meter, 6-Axis Motion Scope, Shake Coin Toss, StickCast Wireless Second HUD & Remote Fob,* and *Settings + Cable-Free Wi-Fi `.wasm`/OTA Portal (`192.168.4.1`)*.

---

## Complete Cartridge & App Catalog (**78 StickS3 `.wasm` Apps** + **12 Plus2 Apps**)

### 15 Built-In StickS3 Cartridges (`apps_demo/`, pre-seeded on `/flash`)
`spirit_level` · `bouncing_ball` · `hang_test` · `ir_cloner` (NEC + Raw Replay) · `fft_tuner` (FFT + YIN Tuner + Tone Gen) · `voice_cmd` · `logic_probe` (8-ch Hat2) · `badusb_pad` (DuckyScript + Jiggler) · `chameleon_ctrl` (ChameleonUltra BLE NUS) · `sticklink_hub` (StickLink v2 + Remote DAC & StickCast) · `bus_explorer` (I2C/SPI/EXT_5V) · `subghz_cc1101` · `nfc_pn532` · `lora_gps` · `thermal_mlx`

### 63 Community Catalog Cartridges (`catalog_src/` → `studio/catalog/apps/`, `37` Polished to `v2.0.0`)
| Category | Cartridges |
| :--- | :--- |
| **Wireless & Companions (12)** | `wifi_survey`, `wifi_pcap` (`v2` PPS sparkline + deauth siren + `.pcap`), `wifi_share_ap` (`v2` 4 SSIDs + traffic graph), `lan_scanner` (`v2` 9-port + IP stepper + log), `smart_remote` (WLED/HA/WoL), `espnow_chat` (`v2` multi-peer inbox + 10 quick msgs), `ble_finder` (AirTag/Tile/ESP32), `ble_remote` (`v2` 4 profiles + 3s self-timer), `bt_usb_bridge` (`v2` history + 4 HID macros), `ble_gatt_exp` (`v2` 16-dev + 5 TX payloads + log), `chameleon_vault` (MFKey32 + UID dumps), `wardrive_gps` (WiGLE CSV) |
| **Hardware Bench & Tools (16)** | `pocket_scope` (`v2` 5 timebases + trigger lock), `pwm_servo` (`v2` 5 presets + IMU-tilt drive + wave), `freq_counter` (`v2` Hz/Period/RPM + sparkline), `volt_probe` (`v2` 3.3V/33V/LiPo% + sparkline), `neopixel_test` (`v2` 9 FX + 4 brightness + 8–32 LEDs), `uart_term` (`v2` 6 bauds + 5 TX macros + log), `eeprom_dumper` (`v2` paged hex+ASCII + JEDEC decode + 256B dump), `esp_flasher` (UART + SLIP ROM Sync), `ir_universal` (`v2` 24 brands × 6 keys + VFS fav), `ir_tvbgone` (`v2` 24 brands + Fast/Silent), `macro_engine`, `motion_scope` (`v2` X/Y/Z + Peak G + Hold + shock log), `vib_logger`, `resistor_ref` (`v2` Resistor/SMD + LED Ohm's Law + S3 & Plus2 pinouts), `hex_calc` (`v2` 10-op dual-reg ALU), `totp_vault` (`v2` 8 accounts + VFS epoch + clock adjust), `usb_vault` (`v2` 12 `vault.txt` entries + auto-lock) |
| **Pro Expansions (8)** | `ina226_power`, `tof_measure` (VL53L1X), `air_quality` (SCD41/BME688), `tilt_compass` (QMC5883L + gyro), `nrf24_scanner` (126-ch), `can_obd2` (MCP2515), `modbus_rs485`, `subghz_weather` (`v2` 315/433/868 MHz + pulse preview + log) |
| **Audio & Music (6)** | `db_spl_meter`, `metronome` (`v2` tap + tune + subdivisions + VFS), `dtmf_morse` (`v2` ITU `msg.txt` + loop beacon + DTMF dialer), `chiptune_seq` (`v2` 16-step + 3 scales + VFS save), `ble_midi` (`v2` 3 scales + tilt arp + CC bars), `voice_memo` (`v2` VOX auto-rec + VFS file browser) |
| **Utilities & Badges (8)** | `qr_wallet` (Reed-Solomon QR), `desk_dash` (`v2` 3 modes + night clock + VFS), `desk_pet` (`v2` VFS stats + 5 actions + 4 evolutions), `pixel_badge` (`v2` 5 FX + on-device editor), `pomodoro_timer` (`v2` 4 presets + face-down pause + streaks), `tally_stopwatch`, `dice_rng` (`v2` TRNG 1d–4d + Adv/Disadv), `coin_toss` (`v2` Coin / Best-of-3 / 8-Ball + VFS stats), `md_viewer` (`v2` multi-file VFS + 3 guides) |
| **Instant-Load Games & Emulators (9)** | `chip8_emu` (64×32 VM), `tetris_arcade`, `pong_arcade` (`v2` 3 AI tiers + trail + VFS), `flappy_stick` (`v2` 3 speeds + 3 themes + medals), `game_2048`, `minesweeper`, `space_invaders`, `snake_arcade` (`v2` Wrap/Walls + bonus apple + steer toggle), `marble_maze` |
| **SDK Starters (2)** | `hello_c`, `hello_zig` (+ Rust `no_std` template in `sdk/rust/`) |

---

## Hardware Architecture & Pinouts

### M5StickS3 (`K150`) — 8 MB Flash Partition Table ([partitions.csv](partitions.csv))
| Partition | Type / SubType | Offset | Size | Purpose |
| :--- | :--- | :---: | :---: | :--- |
| `nvs` / `otadata` / `phy_init` | data | `0x9000` | 36 KB | User prefs, boot selection, RF cal |
| `kernel` | `app` / `ota_0` | `0x20000` | **2816 KB** | StickOS micro-kernel + WAMR + built-in `.wasm` |
| `recovery` | `app` / `ota_1` | `0x2E0000` | **512 KB** | Standalone `165 KB` failsafe rescue image |
| `sr_model` | `data` / `spiffs` | `0x360000` | **1024 KB** | Reserved offline speech model partition |
| `storage` | `data` / `littlefs` | `0x460000` | **3712 KB** | `/flash/apps/` & `/flash/data/` user storage |

### Verified M5StickS3 Pin Map & Hat2 Expansion Standard
| Subsystem | Pins / Address | Notes |
| :--- | :--- | :--- |
| **Internal I2C** | SDA `G47`, SCL `G48` | M5PM1 (`0x6E`), BMI270 (`0x68`), ES8311 Audio Codec |
| **Display (ST7789P3)** | MOSI `G39`, SCK `G40`, CS `G41`, DC `G45`, RST `G21`, BL `G38` | 1.14" IPS, 135×240 RGB565 (64.8 KB framebuffer) |
| **Infrared** | TX `G46`, RX `G42` | AW8737 muted via M5PM1 `PYG3` before RX arm |
| **Buttons** | `KEY1` (`[A]`) `G11`, `KEY2` (`[B]`) `G12` | Hold `[B]` = Exit app · Hold `[A]+[B]` 1.5 s = Kill-Chord |
| **Grove (Port.A)** | SDA `G9`, SCL `G10`, `EXT_5V` | **Keep `EXT_5V` OFF** on Grove-to-Grove UART links! |
| **Hat2 Shared SPI3** | SCK `G5`, MOSI `G4`, MISO `G6` | `CS0=G7` (MicroSD), `CS1=G1` (CC1101/LoRa), `CS2=G2` (nRF24/CAN/Flash) |
| **Hat2 IRQs & UART2** | `IRQ0=G3`, `IRQ1=G8`, TX `G43`, RX `G44` | `G1–G8` = ADC1 Scope/Logic channels; avoid `G0` (`BOOT`) |

---

## Quick Start — Build, Flash & Launch Studio

### Prerequisites
- [PlatformIO Core](https://platformio.org/) (handles ESP-IDF v5.4.2 + Arduino-ESP32 automatically)
- [Zig](https://ziglang.org/) (`0.14+`, used as a fast zero-config `wasm32-freestanding` C/Zig compiler)
- Python 3.10+ (for `stickos_cli.py` and serving StickOS Studio locally)
- **Windows Path Tip:** ESP-IDF CMake does not allow spaces in project paths — if cloning into a path with spaces, create a junction first: `mklink /J D:\stickos "D:\path with spaces\repo"`.

### 1. Build & Flash M5StickS3 (StickOS + Bootable Recovery)
```powershell
# Optional: rebuild built-in .wasm apps & 63-app Community Catalog
.\apps_demo\build.ps1
.\catalog_src\build_catalog.ps1
python sdk/cli/stickos_cli.py validate studio/catalog/apps

# Compile & flash StickOS v2.1.1 (hold StickS3 side Power ~2s until green LED blinks -> COM4)
pio run -d D:\stickos -j 4
pio run -d D:\stickos -t upload --upload-port COM4

# Optional: build standalone 165 KB failsafe recovery image (flashes to 0x2E0000)
pio run -d D:\stickos\recovery -j 4
```
*(After flashing via ROM download mode, single-tap the StickS3 side Power button to boot into StickOS on `COM5`.)*

### 2. Build & Flash M5StickC Plus2 (Companion OS v3.0 — Modular WAMR)
```powershell
pio run -d D:\stickos\companion\sticklink_node_plus2 -t upload --upload-port COM3
```
*(ESP-IDF v5.4.2 + WAMR in 2 MB PSRAM, dual `2176 KB` OTA partitions + `3712 KB` LittleFS `/flash/apps/`.)*

### 3. Launch StickOS Studio v2.3 (Web or Android APK)
- **Hosted Web (Zero Install):** Open **[https://randomsnail.github.io/StickOS/studio/](https://randomsnail.github.io/StickOS/studio/)** directly in Chrome or Edge.
- **Android APK (`android/`):** Sideload `releases/StickOS-Studio-v2.3.0-Android.apk` (or rebuild with `.\android\build_apk.ps1`) for full offline mobile management over USB-C OTG — supports **M5StickS3 (Native USB Bulk)**, **M5StickC Plus2 (`CH9102` Native USB-Serial)**, **Generic ESP32s**, the **`.wasm` Simulator**, and all **63 bundled cartridges**!
- **Or Run Locally:**
```powershell
python -m http.server 8080 --bind 127.0.0.1 --directory studio
```
Open **http://localhost:8080** (or the live link above) in Chrome or Edge:
- Click **Connect StickS3 (WebUSB)** (top-right) to connect your **M5StickS3** (`COM5` / `PID 0x4001`).
- Open the **Plus2 Companion** tab and click **Connect Plus2 (WebSerial)** (`COM3`) to manage your **M5StickC Plus2** simultaneously!

---

## Writing Your Own Mini-Apps

See **[APP_CREATION_GUIDE.md](APP_CREATION_GUIDE.md)** for the full copy-paste developer guide & templates covering **M5StickS3 (`.wasm` in C / Zig / Rust)**, **M5StickC Plus2 (native apps + LittleFS packs)**, and **Generic ESP32 (`StickLink-Node`)** boards.

```powershell
python sdk/cli/stickos_cli.py new c my_gadget
.\my_gadget\build.ps1
python sdk/cli/stickos_cli.py validate my_gadget\build\app.wasm
```

---

## Repository Structure

```text
├── src/                         # StickOS v2.1.1 ESP-IDF micro-kernel & arbiters
│   ├── main.cpp                 # Launcher, 9-item NVS Settings, Diagnostics, Core 0 Kill-Chord
│   ├── bsp/                     # M5StickS3 BSP (M5Unified, M5PM1, BMI270, NVS prefs)
│   ├── kernel/                  # ar_ir, ar_power, ar_audio, ar_logic, ar_usb, ar_net, ar_bench,
│   │                            # ar_bus, ar_exp_drivers, ar_chameleon, ar_sticklink, ar_profile
│   ├── runtime/                 # WAMR PSRAM cartridge manager & stickos_v1 Host ABI (90+ syscalls)
│   └── vfs/                     # Unified /flash (LittleFS) + /sd (MicroSD) overlay
├── assets/                      # Project logo & artwork
├── apps_demo/                   # 15 built-in .wasm cartridges + shared stickos_v1.h header
├── catalog_src/                 # 63 Community Catalog .wasm cartridges + build_catalog.ps1
├── studio/                      # StickOS Studio v2.3 (WebUSB, WebSerial, PC Simulator, Pro Tools)
├── android/                     # StickOS Studio Android APK (Kotlin WebView + native USB-C OTG bridge)
├── companion/
│   ├── sticklink_node_plus2/    # Plus2 Companion OS v3.0 (ESP-IDF v5.4.2 + WAMR .wasm + 12 apps + OTA)
│   └── sticklink_node_generic/  # Generic ESP32 / S2 / S3 / C3 / C6 StickLink-Node Arduino sketch
├── recovery/                    # Standalone 165 KB failsafe rescue firmware (ota_1 @ 0x2E0000)
├── releases/                    # Pre-built merged 8 MB .bin images + FLASHING.md (SHA-256)
├── sdk/                         # C, Zig & Rust no_std templates, Plus2 template & stickos_cli.py
├── APP_CREATION_GUIDE.md        # Unified developer guide for S3, Plus2 & ESP32 mini-apps
```

---

## Troubleshooting

| Symptom | Fix |
| :--- | :--- |
| **StickS3 won't boot after manual `esptool` flash** | Ensure the `0x0000` bootloader is flashed with `--flash_mode dio` (or use `pio run -t upload`). Hold the side Power button ~2 s until the green LED blinks to enter `COM4` ROM download mode. |
| **Plus2 boot-loops after changing partitions** | Verify `board_upload.flash_size = 8MB` is set alongside `default_8MB.csv` in `companion/sticklink_node_plus2/platformio.ini`. |
| **ESP-IDF CMake fails on Windows path spaces** | Build through an NTFS junction without spaces: `mklink /J D:\stickos "<your-folder>"` and run `pio run -d D:\stickos -j 4`. |
| **WebUSB / WebSerial unavailable** | Use Chrome, Edge, Brave, or Opera over `http://localhost:8080` or `https://`. |

---

## License & Notice

**MIT License** — built for **educational, bench diagnostics, embedded development, and authorized testing only**. Do not use wireless or USB-HID tools on networks or devices without explicit authorization.
