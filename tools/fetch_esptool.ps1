# Download a pinned Windows esptool release, verify SHA256, copy esptool.exe into app/firmware.
$ErrorActionPreference = "Stop"
$Version = "v5.4.0"
$ZipName = "esptool-v5.4.0-windows-amd64.zip"
$Url = "https://github.com/espressif/esptool/releases/download/$Version/$ZipName"
$Expected = "b7f6b9dd301a210b31f4829118c909c84aae23107f9ca1fdc14ccf4d7384be2e"

$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root "app\firmware"
New-Item -ItemType Directory -Force -Path $dest | Out-Null
$zip = Join-Path $dest $ZipName
Write-Host "Downloading $Url"
Invoke-WebRequest -Uri $Url -OutFile $zip -UseBasicParsing
$hash = (Get-FileHash -Algorithm SHA256 $zip).Hash.ToLower()
if ($hash -ne $Expected) {
  throw "esptool zip SHA256 mismatch: got $hash expected $Expected"
}
$extract = Join-Path $dest "esptool-windows-amd64"
if (Test-Path $extract) { Remove-Item -Recurse -Force $extract }
Expand-Archive -Path $zip -DestinationPath $dest -Force
$exe = Get-ChildItem $dest -Recurse -Filter "esptool.exe" | Select-Object -First 1
if (-not $exe) { throw "esptool.exe not found inside $ZipName" }
Copy-Item $exe.FullName (Join-Path $dest "esptool.exe") -Force
Remove-Item $zip -Force
if (Test-Path $extract) { Remove-Item -Recurse -Force $extract }
Get-ChildItem $dest -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "esptool*" } | ForEach-Object { Remove-Item -Recurse -Force $_.FullName }
Write-Host "Installed esptool.exe ($Version) in app/firmware"
