param([string]$ZigExe = "zig")
$ErrorActionPreference = "Stop"
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not (Get-Command $ZigExe -ErrorAction SilentlyContinue)) {
    $c = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Filter "zig.exe" -Recurse -ErrorAction SilentlyContinue
    if ($c) { $ZigExe = $c[0].FullName } else { throw "zig.exe not found." }
}
New-Item -ItemType Directory -Force -Path "$dir\build" | Out-Null
& $ZigExe build-exe "$dir\src\main.zig" `
    -target wasm32-freestanding -O ReleaseSmall `
    -fno-entry --export=app_init --export=app_tick `
    --stack 16384 --initial-memory=262144 --max-memory=524288 `
    "-femit-bin=$dir\build\app.wasm"
if ($LASTEXITCODE -ne 0) { throw "Zig build failed" }
Write-Host "Built: $dir\build\app.wasm ($((Get-Item "$dir\build\app.wasm").Length) bytes)"
