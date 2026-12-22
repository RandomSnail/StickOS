# StickOS Cartridge SDK (`stickos-sdk` v2.2)

> **Full Multi-Device Guide:** See **[APP_CREATION_GUIDE.md](../APP_CREATION_GUIDE.md)** for the complete copy-paste developer guide & templates covering **M5StickS3 (`.wasm`)**, **M5StickC Plus2 (modular native apps + LittleFS packs)**, and **Generic ESP32 (`StickLink-Node`)** devices!

Build instant-load, zero-flash **WebAssembly (`.wasm`) cartridges** for the **M5StickS3 (StickOS)** in **C**, **Zig**, or **Rust**—and test them instantly in the built-in **StickOS Studio PC Simulator** before installing over WebUSB.

## Quick Start

1. **Scaffold a new cartridge:**
   ```powershell
   python sdk/cli/stickos_cli.py new c my_gadget
   # or: zig / rust
   ```
2. **Build to `.wasm`:**
   ```powershell
   .\sdk\c\build.ps1        # compiles C template with Zig cc
   .\sdk\zig\build.ps1      # compiles native Zig template
   .\sdk\rust\build.ps1     # compiles Rust wasm32-unknown-unknown template
   ```
3. **Validate ABI compliance:**
   ```powershell
   python sdk/cli/stickos_cli.py validate path/to/app.wasm
   ```
4. **Test in PC Simulator or Install to M5StickS3:**
   Open **StickOS Studio** (`http://localhost:8080`) → drop `app.wasm` into the **PC Simulator** tab to run it instantly in your browser, or install directly to `/flash` or `/sd` over WebUSB!

## Cartridge Contract (`stickos_v1`)

* **Required Exports:**
  * `app_init()` — called once when the cartridge is loaded into PSRAM Slot A/B.
  * `app_tick()` — called continuously while active (~30–60 fps). Must call `gfx_present()` after drawing and `sys_yield()` to cooperate with Core 1.
* **Display:** `240×135` RGB565 little-endian framebuffer inside Wasm linear memory (`gfx_fb_ptr()`).
* **Reserved System Controls:**
  * **Hold `[B]` (600 ms)** — Core 0 exits cleanly back to Launcher. Never bind `INPUT_KEY2_LONG` to critical app logic!
  * **Hold `[A]+[B]` (1.5 s)** — Core 0 Kill-Chord terminates hung cartridges via `wasm_runtime_terminate()`.
  * **Double-tap `[B]` in Launcher** — Instant PSRAM Slot A ↔ Slot B hot-swap (~26 ms).
* **Memory Budget:** `--initial-memory=262144` (256 KB), `--max-memory=524288` (512 KB), `-z stack-size=16384` (16 KB). All cartridge RAM is allocated in 8 MB Octal PSRAM (0 bytes internal SRAM).
