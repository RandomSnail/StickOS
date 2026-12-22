# StickOS v2.0 — Expansion Plan & Master Cartridge Tracker

> **Baseline:** StickOS v1.0 (`PLAN.md` Phases 0–7) is **100% complete** on real M5StickS3 hardware (`v0.6.2-polish`, `RAM 21.6%`, `Flash 67.4%`, 15 built-in cartridges, 8 Community Catalog cartridges, `stickos-sdk` C/Zig/Rust + CLI, Browser Wasm Simulator, and StickOS Studio v1.0).
> **Goal of v2.0:** Close every remaining kernel/Studio feature mentioned in `PLAN.md` Sections 3–7, and systematically build out the entire **60+ App Catalog** from `PLAN.md` Section 8 as instant-load `.wasm` cartridges inside StickOS Studio's Community Catalog.

---

## 1. Status Audit — StickOS v1.0 → v2.0

| Area | Status in v2.0 | Delivered in StickOS v2.0 |
| :--- | :---: | :--- |
| **Core Micro-Kernel, WAMR PSRAM, VFS/SD, USB, Arbiters** | ✅ Complete | Zero-flash hot-swap (`26.3 ms`), Core 0 Kill-Chord, 3-tier M5PM1 sleep |
| **Companion Interop (ChameleonUltra BLE, StickLink ESP-NOW/Grove, Plus2)** | ✅ Complete | ChameleonUltra BLE NUS, ESP-NOW Hub, Plus2 tethered node |
| **Expansion Bus (`ar_bus`) & Drivers (CC1101, PN532, LoRa/GPS, MLX90640, I2C/SPI raw xfer)** | ✅ Complete | Added `bus_i2c_xfer` & `bus_spi_xfer` powering INA226, VL53L1X, SCD41/BME688, nRF24, MCP2515 CAN, RS-485 |
| **General Wireless, SoftAP & Crypto Syscalls (`net_*`, `ble_hid_*`, `crypto_*`)** | ✅ Complete | Wi-Fi Scan/STA/HTTP/WoL/TCP Probe, SoftAP HTTP File Share (`192.168.4.1`), BLE Beacon/AirTag, BLE-HID `StickOS-Remote`, RFC 6238 TOTP & TRNG |
| **Hardware Bench Syscalls (`hw_*`)** | ✅ Complete | Hat2 `ADC1` scope/mV, `LEDC` PWM/Servo, Freq/Duty counter, RMT WS2812 NeoPixel, `UART2`, `25xx` SPI Flash |
| **Studio v2.0 Pro Tools (`PLAN.md` §7.2)** | ✅ Complete | Browser Wasm Simulator, WebUSB Manager, 8-ch UART/I2C/SPI Logic Protocol Decoder, Flipper `.ir` Importer |
| **Failsafe `recovery` Partition (`512 KB`)** | ✅ Complete | Standalone `recovery/` ESP-IDF rescue image (`165 KB`, fits `512 KB` slot with 347 KB margin) |
| **App Catalog (`PLAN.md` §8)** | ✅ 65 Cartridges Built | **15 Built-in** + **50 Community Catalog** `.wasm` cartridges (100% ABI-validated & Studio-live!) |

---

## 2. StickOS v2.0 Phased Roadmap (Phases 8–11)

| Status | Phase | Milestone | Key Deliverables |
| :---: | :---: | :--- | :--- |
| `[x]` | **Phase 8** | **Pure `[Base]` Community Mega-Pack (Zero Firmware Changes)** | ✅ Completed & Validated (24/24 Catalog `.wasm` live on Studio): Shipped **16 new `.wasm` cartridges** (*dB SPL Meter, Metronome, DTMF & Morse, Chiptune Synth, IR TV-B-Gone, Vibration Logger, Resistor Calc & Pinout, Reed-Solomon QR Wallet, Ambient Desk Pet, Animated Pixel Badge, Pocket Tetris, Tilt Pong, Flappy Stick, 2048 Pocket, Minesweeper, Space Invaders*) — all 100% ABI-validated and 1-click runnable in PC Simulator or installable to M5StickS3! |
| `[x]` | **Phase 9** | **Wireless, BLE-HID & Security Kernel Pack (`net_*` + `crypto_*`)** | ✅ Completed & Compiled (`RAM 22.4%`, `Flash 72.9%`, 31/31 Catalog `.wasm` live): Added `ar_net` (`wifi_scan`, `wifi_connect`, `http_req`, `wol`, `tcp_probe`, NimBLE Beacon/AirTag Scanner, NimBLE HOGP BLE-HID `StickOS-Remote`, hardware RFC 6238 TOTP & TRNG) + 7 flagship cartridges (`wifi_survey`, `ble_finder`, `ble_remote`, `totp_vault`, `smart_remote`, `espnow_chat`, `lan_scanner`). |
| `[x]` | **Phase 10** | **Hardware Bench Kernel Pack (`hw_*`) & Studio Pro Decoders** | ✅ Completed & Compiled (`RAM 22.4%`, `Flash 73.0%`, 38/38 Catalog `.wasm` live): Added `ar_bench` (`hw_adc_mv`, `hw_adc_burst`, `hw_pwm_set`, `hw_freq_measure`, `hw_ws2812_send`, `hw_uart_*`, `hw_spiflash_read`), 7 bench cartridges (`pocket_scope`, `pwm_servo`, `freq_counter`, `volt_probe`, `neopixel_test`, `uart_term`, `eeprom_dumper`), and **StickOS Studio Pro Tools** (UART/I2C/SPI Logic Protocol Decoder + Flipper `.ir` Importer). |
| `[x]` | **Phase 11** | **Pro Expansions, SD Power-Apps & Failsafe Recovery** | ✅ Completed & Flashed (`RAM 22.4%`, `Flash 73.6%`, **50/50 Catalog `.wasm` live** + `165 KB` `recovery/` image built): Added `bus_i2c_xfer`, `bus_spi_xfer`, and Wi-Fi SoftAP HTTP File Share (`192.168.4.1`) + 12 flagship cartridges (`ina226_power`, `tof_measure`, `air_quality`, `nrf24_scanner`, `can_obd2`, `modbus_rs485`, `subghz_weather`, `chip8_emu`, `md_viewer`, `wifi_share_ap`, `usb_vault`, `desk_dash`) + standalone `<512 KB` failsafe recovery firmware (`recovery/`). |

---

## 3. Master Add-On App Catalog Checklist (`PLAN.md` §8)

### A. Bench, Electronics & Hardware Diagnostics
- `[x]` **Hat2 Logic Probe** (`logic_probe` — built-in)
- `[x]` **I2C Bus Scanner & Register Peek** (`bus_explorer` — built-in)
- `[x]` **Thermal PCB Inspector** (`thermal_mlx` — built-in)
- `[x]` **Pocket Oscilloscope** (`pocket_scope` — Catalog)
- `[x]` **Pocket UART Serial Terminal** (`uart_term` — Catalog)
- `[x]` **PWM, Servo & Fan Exerciser** (`pwm_servo` — Catalog)
- `[x]` **Frequency Counter & Pulse Meter** (`freq_counter` — Catalog)
- `[x]` **Continuity & Voltage Probe** (`volt_probe` — Catalog)
- `[x]` **SPI Flash / EEPROM Dumper** (`eeprom_dumper` — Catalog)
- `[x]` **WS2812 / NeoPixel Tester** (`neopixel_test` — Catalog)
- `[x]` **Component Reference & Resistor Color-Code Calc** (`resistor_ref` — Catalog)
- `[x]` **USB/DC Power Meter & Logger (`INA226`)** (`ina226_power` — Catalog)

### B. Audio, Music, Acoustics & Offline Voice
- `[x]` **60 fps FFT Spectrum Analyzer** (`fft_tuner` Mode 0 — built-in)
- `[x]` **Chromatic Guitar & Instrument Tuner** (`fft_tuner` Mode 1 — built-in)
- `[x]` **Acoustic Tone Generator** (`fft_tuner` Mode 2 — built-in)
- `[x]` **Offline Voice Command Launcher** (`voice_cmd` — built-in)
- `[x]` **Pocket dB SPL Meter & Noise Logger** (`db_spl_meter` — Catalog)
- `[x]` **Haptic / Visual / Audio Metronome** (`metronome` — Catalog)
- `[x]` **DTMF & Morse (CW) Encoder** (`dtmf_morse` — Catalog)
- `[x]` **Mini Chiptune / 8-Step Synth Sequencer** (`chiptune_seq` — Catalog)
- `[x]` **BLE MIDI Gesture Controller** (`ble_midi` — Catalog)
- `[x]` **Pocket Voice Memo WAV Recorder (`[SD]`)** (`voice_memo` — Catalog)

### C. IR, Smart Home & Gesture Automation
- `[x]` **Universal IR Clone & Macro (NEC + RAW Replay)** (`ir_cloner` — built-in)
- `[x]` **IR TV-B-Gone / Universal Power Sweeper** (`ir_tvbgone` — Catalog)
- `[x]` **Automatic Desk-Stand Clock & Dashboard** (`desk_dash` — Catalog)
- `[x]` **Air-Gesture Presentation Wand & BLE Shutter** (`ble_remote` — Catalog)
- `[x]` **Home Assistant / WLED / MQTT Pocket Remote** (`smart_remote` — Catalog)
- `[x]` **Wake-on-LAN (WoL) Trigger** (`smart_remote` — Catalog)
- `[x]` **Visual Macro & Rule Engine (Studio + Device)** (`macro_engine` — Catalog + Studio)

### D. USB-C OTG, Security, Auditing & Networking
- `[x]` **BadUSB / DuckyScript Runner + Keep-Awake Jiggler** (`badusb_pad` — built-in)
- `[x]` **Wi-Fi Spectrum & Channel Visualizer** (`wifi_survey` — Catalog)
- `[x]` **BLE Scanner, Beacon Tracker & AirTag Hot/Cold Finder** (`ble_finder` — Catalog)
- `[x]` **Wireless BT-to-USB HID Bridge** (`bt_usb_bridge` — Catalog)
- `[x]` **Air-Gapped TOTP / 2FA Vault** (`totp_vault` — Catalog)
- `[x]` **USB Hardware Password / Snippet Typer** (`usb_vault` — Catalog)
- `[x]` **ESP-NOW Mesh Pager / Chat** (`espnow_chat` — Catalog)
- `[x]` **LAN Ping, Port & mDNS Discovery Tool** (`lan_scanner` — Catalog)
- `[x]` **Wi-Fi Packet / Beacon Monitor & PCAP Logger (`[SD]`)** (`wifi_pcap` — Catalog)
- `[x]` **Captive Portal / Local File Share AP (`[SD]`)** (`wifi_share_ap` — Catalog)

### E. Expansion-Powered: Sub-GHz RF, LoRa, NFC & Automotive
- `[x]` **Sub-GHz Frequency Analyzer, Waterfall & OOK Capture (`CC1101`)** (`subghz_cc1101` — built-in)
- `[x]` **NFC / RFID Reader & Classifier (`PN532`)** (`nfc_pn532` — built-in)
- `[x]` **Off-Grid LoRa Text Beacon & GPS Tracker (`SX1262` + GPS)** (`lora_gps` — built-in)
- `[x]` **433 MHz Weather / TPMS / Sensor Decoder (`CC1101`)** (`subghz_weather` — Catalog)
- `[x]` **2.4 GHz Scanner & nRF24 Inspector (`nRF24`)** (`nrf24_scanner` — Catalog)
- `[x]` **OBD-II / CAN-Bus Live Gauge & Fault Scanner (`CAN`)** (`can_obd2` — Catalog)
- `[x]` **RS-485 / Modbus Field Debugger (`RS485`)** (`modbus_rs485` — Catalog)

### F. Motion, Field, GPS & Environmental Utilities
- `[x]` **Digital Spirit Level & Clinometer** (`spirit_level` — built-in)
- `[x]` **Vibration & Bearing Diagnostic Logger** (`vib_logger` — Catalog)
- `[x]` **Laser Tape Measure & Area Calculator (`VL53L1X`)** (`tof_measure` — Catalog)
- `[x]` **Pocket Air Quality & CO₂ Monitor (`BME688`/`SCD41`)** (`air_quality` — Catalog)
- `[x]` **Tilt-Compensated Compass (`Mag`)** (`tilt_compass` — Catalog)
- `[x]` **Wardriving Wi-Fi/BLE Geo-Mapper (`GPS` + `SD`)** (`wardrive_gps` — Catalog)

### G. Everyday Pocket Utilities & Productivity
- `[x]` **Flip-to-Pause Pomodoro & Focus Timer** (`pomodoro_timer` — Catalog)
- `[x]` **Ultra-Low-Power Tally Counter & Lap Stopwatch** (`tally_stopwatch` — Catalog)
- `[x]` **Pocket Dice / RNG (`d4`–`d100`)** (`dice_rng` — Catalog)
- `[x]` **Hex / Dec / Bin Bit Calculator** (`hex_calc` — Catalog)
- `[x]` **QR Code Wallet (Wi-Fi / URL / Custom VFS)** (`qr_wallet` — Catalog)
- `[x]` **BLE Camera Shutter & Teleprompter Remote** (`ble_remote` — Catalog)
- `[x]` **Markdown Note & Cheat-Sheet Viewer (`[SD]`)** (`md_viewer` — Catalog)

### H. Creative, Badges & Instant-Load Micro-Games
- `[x]` **Bouncing Ball Physics** (`bouncing_ball` — built-in)
- `[x]` **Retro Snake Arcade** (`snake_arcade` — Catalog)
- `[x]` **Tilt-Controlled Marble Maze** (`marble_maze` — Catalog)
- `[x]` **Animated Name Badge & Sound-Reactive Equalizer** (`pixel_badge` — Catalog)
- `[x]` **Ambient Desk Pet / Status Orb** (`desk_pet` — Catalog)
- `[x]` **Classic Pocket Arcades Pack:** `tetris_arcade`, `pong_arcade`, `flappy_stick`, `game_2048`, `minesweeper`, `space_invaders` (Catalog)
- `[x]` **Chip-8 Bytecode Emulator (`[SD]`)** (`chip8_emu` — Catalog)

### I. Multi-Device & Companion Control
- `[x]` **ChameleonUltra Pocket Controller & Vault** (`chameleon_ctrl` — built-in)
- `[x]` **StickLink ESP-NOW Hub & M5StickC Plus2 Tethered Companion** (`sticklink_hub` + `companion/sticklink_node_plus2` — built-in)
- `[x]` **Chameleon Dump Vault & MFKey32 Helper** (`chameleon_vault` — Catalog)
- `[x]` **Universal BLE UART / GATT Explorer** (`ble_gatt_exp` — Catalog)
- `[x]` **ESP32 Fleet Control (WLED / ESPHome / REST)** (`smart_remote` — Catalog)
- `[x]` **Pocket ESP32 Serial Monitor & Field Flasher (`[SD]`)** (`esp_flasher` — Catalog)
