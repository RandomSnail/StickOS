# Compiles all StickOS Community Catalog cartridges into studio/catalog/apps/*.wasm
param([string]$ZigExe = "zig")
$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$rootDir   = Split-Path -Parent $scriptDir
$outDir    = Join-Path $rootDir "studio\catalog\apps"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

if (-not (Get-Command $ZigExe -ErrorAction SilentlyContinue)) {
    $c = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Filter "zig.exe" -Recurse -ErrorAction SilentlyContinue
    if ($c) { $ZigExe = $c[0].FullName } else { throw "zig.exe not found." }
}

$apps = @(
    "pomodoro_timer",
    "dice_rng",
    "tally_stopwatch",
    "hex_calc",
    "snake_arcade",
    "marble_maze",
    "db_spl_meter",
    "metronome",
    "dtmf_morse",
    "chiptune_seq",
    "ir_tvbgone",
    "vib_logger",
    "resistor_ref",
    "qr_wallet",
    "desk_pet",
    "pixel_badge",
    "tetris_arcade",
    "pong_arcade",
    "flappy_stick",
    "game_2048",
    "minesweeper",
    "space_invaders",
    "wifi_survey",
    "ble_finder",
    "ble_remote",
    "totp_vault",
    "smart_remote",
    "espnow_chat",
    "lan_scanner",
    "pocket_scope",
    "pwm_servo",
    "freq_counter",
    "volt_probe",
    "neopixel_test",
    "uart_term",
    "eeprom_dumper",
    "ina226_power",
    "tof_measure",
    "air_quality",
    "nrf24_scanner",
    "can_obd2",
    "modbus_rs485",
    "chip8_emu",
    "md_viewer",
    "wifi_share_ap",
    "subghz_weather",
    "usb_vault",
    "desk_dash",
    "ble_midi",
    "voice_memo",
    "macro_engine",
    "bt_usb_bridge",
    "wifi_pcap",
    "tilt_compass",
    "wardrive_gps",
    "chameleon_vault",
    "ble_gatt_exp",
    "esp_flasher",
    "ir_universal",
    "motion_scope",
    "coin_toss"
)

foreach ($app in $apps) {
    $src = Join-Path $scriptDir "$app.c"
    $dst = Join-Path $outDir "$app.wasm"
    Write-Host "Compiling catalog/$app.c -> $dst ..."
    & $ZigExe cc `
        "--target=wasm32-freestanding" "-O2" "-nostdlib" `
        "-Wl,--no-entry" "-Wl,--export=app_init" "-Wl,--export=app_tick" `
        "-Wl,-z,stack-size=16384" "-Wl,--initial-memory=262144" "-Wl,--max-memory=524288" `
        "-o" $dst $src
    if ($LASTEXITCODE -ne 0) { throw "Failed compiling $app.c" }
    Write-Host "  OK ($((Get-Item $dst).Length) bytes)"
}

# Also copy SDK C & Zig templates into studio/catalog/apps/ if built
$sdkC   = Join-Path $rootDir "sdk\c\build\app.wasm"
$sdkZig = Join-Path $rootDir "sdk\zig\build\app.wasm"
if (Test-Path $sdkC)   { Copy-Item $sdkC   (Join-Path $outDir "hello_c.wasm")   -Force }
if (Test-Path $sdkZig) { Copy-Item $sdkZig (Join-Path $outDir "hello_zig.wasm") -Force }
