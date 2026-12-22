param([string]$ZigExe = "zig")
$ErrorActionPreference = "Stop"
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not (Get-Command $ZigExe -ErrorAction SilentlyContinue)) {
    $c = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Filter "zig.exe" -Recurse -ErrorAction SilentlyContinue
    if ($c) { $ZigExe = $c[0].FullName } else { throw "zig.exe not found." }
}
New-Item -ItemType Directory -Force -Path "$dir\build" | Out-Null
& $ZigExe cc "--target=wasm32-freestanding" "-O2" "-nostdlib" `
    "-Wl,--no-entry" "-Wl,--export=app_init" "-Wl,--export=app_tick" `
    "-Wl,-z,stack-size=16384" "-Wl,--initial-memory=262144" "-Wl,--max-memory=524288" `
    "-o" "$dir\build\app.wasm" "$dir\src\app.c"
if ($LASTEXITCODE -ne 0) { throw "Build failed" }
Write-Host "Built: $dir\build\app.wasm ($((Get-Item "$dir\build\app.wasm").Length) bytes)"
