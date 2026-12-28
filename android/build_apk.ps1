# Build StickOS Studio Android APK (bundles latest ../studio/ + 63 .wasm cartridges)
$ErrorActionPreference = "Stop"

if (-not $env:JAVA_HOME) {
    $jbr = "C:\Program Files\Android\Android Studio\jbr"
    if (Test-Path $jbr) { $env:JAVA_HOME = $jbr }
}
if (-not $env:ANDROID_HOME) {
    $sdk = "$env:LOCALAPPDATA\Android\Sdk"
    if (Test-Path $sdk) { $env:ANDROID_HOME = $sdk }
}

$gradle = Get-ChildItem "$env:USERPROFILE\.gradle\wrapper\dists\gradle-9.*" -Recurse -Filter "gradle.bat" -ErrorAction SilentlyContinue |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $gradle) { $gradle = "gradle" }

Write-Host "Building StickOS Studio APK with $gradle ..." -ForegroundColor Cyan
& $gradle -p "$PSScriptRoot" assembleRelease --no-daemon
if ($LASTEXITCODE -ne 0) { throw "Gradle build failed with exit code $LASTEXITCODE" }

$apk = Join-Path $PSScriptRoot "app\build\outputs\apk\release\app-release.apk"
$dst = Join-Path (Split-Path $PSScriptRoot -Parent) "releases\StickOS-Studio-v2.3.0-Android.apk"
Copy-Item $apk $dst -Force
$hash = (Get-FileHash $dst -Algorithm SHA256).Hash
Write-Host "Built: $dst ($((Get-Item $dst).Length) bytes)" -ForegroundColor Green
Write-Host "SHA-256: $hash" -ForegroundColor Yellow
