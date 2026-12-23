# StickLink Plus2 Companion OS — Feature Roadmap (`PLAN_PLUS2.md`)

> **Target Hardware:** **M5StickC Plus2 (`K016-P2`)** — `ESP32-PICO-V3-02` (Dual-core 240 MHz, 8 MB Flash, 2 MB PSRAM), `ST7789v2` `135×240` LCD, `BM8563` Hardware RTC, `MPU6886` 6-axis IMU, `SPM1423` PDM Mic, Passive Buzzer (`G2`), IR TX (`G19`), 3 Buttons (`BtnA=G37`, `BtnB=G39`, `BtnC/PWR=G35`), Power Hold (`G4`), Grove Port.A (`G32/G33`), and Hat Header (`G0`, `G25 DAC1`, `G26 DAC2`, `G36 ADC`).
> **Firmware Location:** `companion/sticklink_node_plus2/`
> **Goal:** Upgrade the M5StickC Plus2 from a single-screen StickLink listener into a modular **Plus2 Companion OS** — serving both as a wireless/wired wingman to **StickOS v2.0 (M5StickS3)** and as a standalone pocket multitool.

---

## 1. Hardware Synergy Matrix (What Plus2 Uniquely Adds to StickS3)

| Plus2 Hardware | Unique Advantage Over StickS3 | Killer Use Case |
| :--- | :--- | :--- |
| **`BM8563` Battery-Backed RTC** (`0x51`) | StickS3 has no dedicated hardware RTC | **Offline RTC Time Beacon** — keeps StickS3's air-gapped `totp_vault` & `desk_dash` time-accurate over ESP-NOW with zero Wi-Fi |
| **True 8-bit Hardware DACs** (`G25`, `G26`) | ESP32-S3 lacks internal DACs | **True Analog Function Generator** (Sine / Triangle / Sawtooth / Precision DC 0–3.3 V) locally or remotely via StickS3 |
| **Dedicated 3rd Button (`BtnC` / `G35`)** | Easy Back / Sleep / Quick-Trigger button | Crisp 3-button UI (`[A]` Select, `[B]` Next, `[C]` Back / Hold to Power Off) |
| **Independent Physical Placement** | Can sit across a room, on a door, or on a bench | **IR Repeater**, **Motion/Sound Tripwire Sentry**, **Wireless Second HUD**, **RF Range Tester** |
| **`SPM1423` PDM Mic + `MPU6886` + `G2` Buzzer** | Self-contained acoustic & seismic sensor pod | Remote noise/vibration telemetry + audible locator beacon |
| **Grove (`G32/G33`) + Hat (`G0/G25/G26/G36`)** | Native StickC/Plus2 HAT compatibility | Remote I2C/ADC/GPIO bridge extending StickS3's reach (`EXT_5V` always OFF on Grove-to-Grove links!) |

---

## 2. Architecture & Backward-Compatible StickLink v2 Protocol

### Modular Plus2 Firmware Structure (`companion/sticklink_node_plus2/src/`)
- **Always-On Background StickLink Service:** Runs underneath every Plus2 app (ESP-NOW Ch1 + Grove UART `G33/G32` at 115200 baud, `EXT_5V=OFF`), so StickS3 can ping, trigger IR, query sensors, or push HUD alerts at any time.
- **Unified 3-Button Launcher & NVS Settings (`Preferences`):** Persists rotation, brightness, buzzer volume, node name, ESP-NOW channel, sleep timeout, and favorite IR codes.
- **Clean Power Management:** Screen auto-dim, deep sleep with `BtnA` / `BM8563` RTC wake, and safe power-off via `GPIO 4` hold release.

### StickLink v2 Wire Opcodes (Preserves `SL_MAGIC = 0x534C`, 60-byte `sl_packet_t`)
- `0x01`–`0x06`: Existing v1 commands (`BEACON`, `PING`, `PONG`, `BEEP`, `IR_NEC`, `TEXT`) — 100% backward compatible.
- `0x07 SL_CMD_TIME_SYNC`: Push/request Unix epoch from Plus2's `BM8563` RTC (`arg1 = unix_ts`).
- `0x08 SL_CMD_TELEMETRY`: Stream Plus2 `MPU6886` tilt/accel, `SPM1423` dB, battery mV, and Grove I2C sensor readings.
- `0x09 SL_CMD_ALERT`: Instant Sentry / Tripwire event (motion shock, sound spike, panic trigger) pushed to StickS3.
- `0x0A SL_CMD_HUD_PUSH`: "StickCast" remote status card (title, metric, progress bar) pushed from StickS3 onto Plus2's screen.
- `0x0B SL_CMD_DAC_SET`: Remote control of Plus2 `G25`/`G26` hardware DAC waveform (DC mV, Sine, Triangle, Sawtooth + Hz).
- `0x0C SL_CMD_IR_RAW_TX`: Multi-protocol / raw-carrier IR relay via Plus2 `GPIO 19`.
- `0x0D SL_CMD_GPIO_BRIDGE`: Remote Hat/Grove pin read/write (`G25/G26/G32/G33/G36`) and remote I2C scan.

---

## 3. Phased Implementation Roadmap (Phases P1–P5)

| Status | Phase | Milestone | Key Deliverables |
| :---: | :---: | :--- | :--- |
| `[x]` | **Phase P1** | **Plus2 Companion OS Shell, Power Manager & RTC Time Beacon** | ✅ Flashed to `COM3` (`15.9% RAM`, `83.7% Flash`): Modular 10-app Launcher UI (`M5Canvas` 240×135, `BM8563` clock/battery/link bar), 3-button nav (`[A]`/`[B]`/`[C]`), NVS Settings, clean `BtnC` hold-to-power-off, Stopwatch, and `SL_CMD_TIME_SYNC` offline RTC time beacon. |
| `[x]` | **Phase P2** | **Tactical Wingman Modes (Sentry, IR Relay, Range Test & Chat)** | ✅ Flashed to `COM3`: Background `MPU6886` Motion Tripwire Sentry (`SL_CMD_ALERT`), Multi-protocol IR Repeater (NEC/Samsung/Sony/TV-B-Gone on `G19`), ESP-NOW Range/Loss/RSSI Walk Tester with Geiger tone, and two-way `espnow_chat` Pager. |
| `[x]` | **Phase P3** | **Bench & Sensor Pod (True Hardware DAC + Telemetry Streamer)** | ✅ Flashed to `COM3`: True 8-bit Analog DAC Generator (`G25`/`G26`: DC/Sine/Triangle/Sawtooth/Square, local + remote via `SL_CMD_DAC_SET`), 1 Hz `SL_CMD_TELEMETRY` streamer, Grove `G32/G33` I2C Bus Scanner, Hat `G36` ADC Voltmeter, Spirit Level & `SPM1423` dB SPL Meter. |
| `[x]` | **Phase P4** | **"StickCast" Wireless Second Screen & Remote Trigger Fob** | ✅ Flashed to `COM3`: Wireless Second HUD (`SL_CMD_HUD_PUSH`) rendering StickS3 status cards on Plus2 + `[A]`/`[B]` Remote Trigger Fob. |
| `[x]` | **Phase P5** | **Web Config Portal, Wi-Fi OTA & StickS3 Hub v2 Upgrade** | ✅ Flashed to BOTH sticks: `Plus2-Setup` SoftAP (`http://192.168.4.1/`) for 1-click browser `BM8563` RTC sync, node config & cable-free `.bin` Wi-Fi OTA; StickS3 `ar_sticklink.cpp` + `sticklink_hub.c` upgraded with StickLink v2 (`TIME_SYNC`, `ALERT`, `HUD_PUSH`, `DAC_SET`). |
| `[x]` | **Phase P6** | **Modular Plus2 OS v3.0 (ESP-IDF v5.4.2 + WAMR `.wasm` in 2 MB PSRAM)** | ✅ Built cleanly (`16.3% RAM`, `69.3% Flash`, `3.62 MB` LittleFS + dual `2.1 MB` OTA): Full WAMR Fast Interpreter in Plus2's 2 MB Quad PSRAM, complete `stickos_v1` Host ABI + `p2_dac_set`/`p2_rtc_epoch` extensions, Core 0 `[C]` exit & `[A]+[B]` Kill-Chord, 2 starter `.wasm` cartridges (`snake_arcade`, `pomodoro_timer`), chunked WebSerial `@WASM_*` installer, Wi-Fi `.wasm` uploader, and 1-click **Install Plus2** in StickOS Studio v2.3 Community Catalog! |

---

## 4. Planned Plus2 App Checklist

- `[x]` **StickLink Dashboard** (enhanced live peer view + signal quality + quick actions)
- `[x]` **BM8563 Clock, Alarm, Stopwatch & Offline RTC Beacon**
- `[x]` **Motion & Sound Tripwire Sentry** (`MPU6886` + `SPM1423` -> ESP-NOW alert)
- `[x]` **Multi-Protocol IR Repeater & Mini TV-B-Gone** (`GPIO 19`)
- `[x]` **ESP-NOW Pager Chat & RF Range Walk-Tester**
- `[x]` **True Analog DAC Function Generator** (`G25` / `G26` Sine/Tri/Saw/DC)
- `[x]` **Remote Telemetry Pod & Grove/Hat I2C + ADC Inspector**
- `[x]` **Standalone Spirit Level & dB SPL Meter**
- `[x]` **StickCast Wireless Second HUD & Remote Trigger Fob**
- `[x]` **Settings, Power Manager & Wi-Fi SoftAP Config / OTA Portal**
- `[x]` **Modular WAMR `.wasm` Cartridge Runtime** (2 MB PSRAM + `3.62 MB` LittleFS `/flash/apps/`, shared `stickos_v1` ABI with StickS3!)
