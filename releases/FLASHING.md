# StickOS Ecosystem — Pre-Built Flash Images (`releases/`)

Ready-to-flash single-file `.bin` images compatible with **`esptool`**, **M5Burner**, **ESP Launchpad**, and **ESP Web Tools** (flash merged full images at offset **`0x0`**).

---

## 1. M5StickS3 (`ESP32-S3-PICO-1-N8R8`)
- **File:** `StickOS-v2.1.1-M5StickS3-Full-8MB.bin` (`3,109.2 KB`)
- **SHA-256:** `DE99EAA7EA9096C6CC73B9B1A50D3B192403FBBC5818FE019C3581BA0E7BCB62`
- **Contains:** Bootloader (`0x0`, `dio`), 8 MB Partition Table (`0x8000`), `otadata` (`0xF000`), StickOS v2.1.1 Kernel + 15 built-in `.wasm` apps (`0x20000`), and 165 KB Bootable Failsafe Recovery (`0x2E0000`).

**Flash Command (hold StickS3 side Power button ~2 s until green LED blinks):**
```bash
esptool --chip esp32s3 --port COM4 --baud 460800 write_flash 0x0 StickOS-v2.1.1-M5StickS3-Full-8MB.bin
```
*(After flashing, single-tap the side Power button to boot into StickOS.)*

---

## 2. M5StickC Plus2 (`ESP32-PICO-V3-02`)
- **Full USB Image:** `Plus2-Companion-OS-v2.2-M5StickCPlus2-Full-8MB.bin` (`1,195.7 KB`)
  - **SHA-256:** `8E9358EA78B35DF0C43977D8205E4939233BC2FFA2F6CCD21B91F01AFD522E21`
  - **Contains:** 8 MB Bootloader (`0x1000`, `dio`), `default_8MB.csv` Partition Table (`0x8000`), `boot_app0` (`0xE000`), and Plus2 Companion OS v2.2 (`0x10000`, 12 modular apps + WebSerial API + 1.5 MB LittleFS).
- **Wi-Fi Web OTA Image:** `Plus2-Companion-OS-v2.2-OTA-AppOnly.bin` (`1,131.7 KB`)
  - **SHA-256:** `C29628BAB5579ABC8C731D57CF0C93ED983879B230F9DBE73650F9CF30307979`
  - Upload directly via `Plus2-Setup` (`http://192.168.4.1`) → **Flash Firmware OTA**.

**Full USB Flash Command:**
```bash
esptool --chip esp32 --port COM3 --baud 1500000 write_flash 0x0 Plus2-Companion-OS-v2.2-M5StickCPlus2-Full-8MB.bin
```
