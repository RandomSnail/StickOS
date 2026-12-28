# StickOS Ecosystem — Pre-Built Flash Images (`releases/`)

Ready-to-flash single-file `.bin` images compatible with **`esptool`**, **M5Burner**, **ESP Launchpad**, and **ESP Web Tools** (flash merged full images at offset **`0x0`**).

---

## 1. M5StickS3 (`ESP32-S3-PICO-1-N8R8`)
- **File:** `StickOS-v2.1.1-M5StickS3-Full-8MB.bin` (`3,109.2 KB`)
- **SHA-256:** `3DADE935AE0DD4F072989953E44FA4E62CF585A5CC3E1413CCF2A6ED5897FD79`
- **Contains:** Bootloader (`0x0`, `dio`), 8 MB Partition Table (`0x8000`), `otadata` (`0xF000`), StickOS v2.1.1 Kernel + 15 built-in `.wasm` apps (`0x20000`), and 165 KB Bootable Failsafe Recovery (`0x2E0000`).

**Flash Command (hold StickS3 side Power button ~2 s until green LED blinks):**
```bash
esptool --chip esp32s3 --port COM4 --baud 460800 write_flash -z --flash_mode dio --flash_size 8MB 0x0 StickOS-v2.1.1-M5StickS3-Full-8MB.bin
```
*(After flashing, single-tap the side Power button to boot into StickOS.)*

---

## 2. M5StickC Plus2 (`ESP32-PICO-V3-02`) — **Plus2 Companion OS v3.0 (Modular WAMR)**
- **Full USB Image:** `Plus2-Companion-OS-v3.0-M5StickCPlus2-Full-8MB.bin` (`1,630.5 KB`)
  - **SHA-256:** `F3624D4EF5B4A0BD6D6364C1131B1CCBE9B6F684D83B2496A05D572C7A70BD7D`
  - **Contains:** ESP-IDF v5.4.2 8 MB Bootloader (`0x1000`, `dio`), 8 MB Partition Table (`0x8000`: dual `2176 KB` OTA slots + `3712 KB` LittleFS), `ota_data_initial` (`0xF000`), and Plus2 Companion OS v3.0 (`0x20000` — WAMR Fast Interpreter in 2 MB PSRAM + 2 starter `.wasm` cartridges + 12 built-in companion apps + StickLink v2 + WebSerial Studio API + Wi-Fi OTA portal).
- **Wi-Fi Web OTA Image:** `Plus2-Companion-OS-v3.0-OTA-AppOnly.bin` (`1,502.5 KB`)
  - **SHA-256:** `21FB03365517920961793E5335C3FFD28705940CAA991362D76BF90A9047E01A`
  - Upload directly via `Plus2-Setup` (`http://192.168.4.1`) → **Flash Firmware OTA** *(requires v3.0 partition table; for first-time upgrade from v2.2 Arduino, flash the Full USB Image below once)*.

**Full USB Flash Command (first-time install or upgrade from v2.2):**
```bash
esptool --chip esp32 --port COM3 --baud 1500000 write_flash -z --flash_mode dio --flash_size 8MB 0x0 Plus2-Companion-OS-v3.0-M5StickCPlus2-Full-8MB.bin
```

### Legacy v2.2 (Arduino) Archive
- `Plus2-Companion-OS-v2.2-M5StickCPlus2-Full-8MB.bin` (`1,195.7 KB`, SHA-256 `8E9358EA78B35DF0C43977D8205E4939233BC2FFA2F6CCD21B91F01AFD522E21`)
- `Plus2-Companion-OS-v2.2-OTA-AppOnly.bin` (`1,131.7 KB`, SHA-256 `C29628BAB5579ABC8C731D57CF0C93ED983879B230F9DBE73650F9CF30307979`)

---

## 3. StickOS Studio Android Companion App (`.apk`)
- **File:** `StickOS-Studio-v2.3.0-Android.apk` (`2.91 MB`, Android 8.0+ / API 26+)
- **SHA-256:** `E7898D8AA7E1FB95F354F6E9FEFA3AB8896831B03360384123DCDEF195C04F41`
- **Features:** Offline-bundled StickOS Studio v2.3 + all **63 `.wasm` catalog cartridges** (**37 upgraded `v2.0.0`**) + native Kotlin USB-C OTG bridge (`UsbManager` Bulk for **M5StickS3 `0x303A:0x4001`** and `usb-serial-for-android` for **M5StickC Plus2 `CH9102`** & **Generic ESP32s**).

**Install via ADB (or sideload `.apk` directly on your phone):**
```bash
adb install -r releases/StickOS-Studio-v2.3.0-Android.apk
```
