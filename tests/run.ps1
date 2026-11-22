param([string]$Theme = "light", [int]$W = 760, [int]$H = 560, [string[]]$Only)
$root = Split-Path $PSScriptRoot
$shots = Join-Path $PSScriptRoot "shots\$Theme"
New-Item -ItemType Directory -Force $shots | Out-Null
$files = Get-ChildItem (Join-Path $PSScriptRoot "samples") -File | Sort-Object Name
if ($Only) { $files = $files | Where-Object { $Only -contains $_.Name } }
& (Join-Path $root "build\testhost.exe") (Join-Path $root "build\out\EverythingPreview.dll") $shots $W $H $Theme ($files.FullName)
