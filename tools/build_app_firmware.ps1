# Build ESP32-S3 firmware and copy images into app/firmware.
# Does not vendor esptool.exe. CI and local pack call tools/fetch_esptool.ps1 separately.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root "app\firmware"
New-Item -ItemType Directory -Force -Path $dest | Out-Null

python -m platformio run -d (Join-Path $root "firmware") -e esp32s3
if ($LASTEXITCODE -ne 0) { throw "PlatformIO build failed" }

$pio = Join-Path $env:USERPROFILE ".platformio"
$build = Join-Path $pio "workspaces\om7_bridge\build\esp32s3"
Copy-Item (Join-Path $build "bootloader.bin") (Join-Path $dest "bootloader.bin") -Force
Copy-Item (Join-Path $build "partitions.bin") (Join-Path $dest "partitions.bin") -Force
Copy-Item (Join-Path $build "firmware.bin") (Join-Path $dest "firmware.bin") -Force

$bootApp0 = Get-ChildItem (Join-Path $pio "packages") -Recurse -Filter "boot_app0.bin" |
  Where-Object { $_.FullName -match "partitions" } |
  Select-Object -First 1
if (-not $bootApp0) { throw "boot_app0.bin not found under PlatformIO packages" }
Copy-Item $bootApp0.FullName (Join-Path $dest "boot_app0.bin") -Force

Get-ChildItem $dest -File | Format-Table Name, Length
Write-Host "Copied firmware images to $dest"
