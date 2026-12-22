# StickOS v2.0 Failsafe Recovery Image (`512 KB`)

Minimal standalone ESP-IDF rescue firmware sized strictly under `512 KB` for the M5StickS3 `recovery` slot (`0x2E0000` in `partitions.csv`).

## Capabilities
- **`[A]` or `'b'`:** Validates the `kernel` (`ota_0`) ESP32-S3 app header and reboots cleanly into StickOS.
- **`[B]` or `'d'`:** Forces `RTC_CNTL_FORCE_DOWNLOAD_BOOT` to drop straight into ROM USB Download Mode for flashing via `esptool` or StickOS Studio.
- **`'w'`:** Wipes the first 64 KB superblocks of `/flash` (`storage` LittleFS) so StickOS automatically reformats and re-seeds its built-in cartridges on next boot.
- **`'i'`:** Prints the full 8 MB partition table and `kernel` metadata over USB-Serial/JTAG (115200 baud).

## Build
```powershell
pio run -d D:\stickos\recovery -j 4
```
