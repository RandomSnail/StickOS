$ErrorActionPreference = "Stop"
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
Push-Location $dir
try {
    cargo build --release
    if ($LASTEXITCODE -ne 0) { throw "Cargo build failed (ensure rustup target add wasm32-unknown-unknown)" }
    New-Item -ItemType Directory -Force -Path "$dir\build" | Out-Null
    Copy-Item "$dir\target\wasm32-unknown-unknown\release\stickos_hello_rust.wasm" "$dir\build\app.wasm" -Force
    Write-Host "Built: $dir\build\app.wasm ($((Get-Item "$dir\build\app.wasm").Length) bytes)"
} finally {
    Pop-Location
}
