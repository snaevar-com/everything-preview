# Downloads the build toolchain into .tools\ : a portable Zig compiler (SHA-256 verified
# against ziglang.org's index) and the Microsoft.Web.WebView2 SDK from nuget.org.
param([string]$ZigVersion = "0.17.1", [string]$WebView2Version = "1.0.4370.26")
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"
$tools = Join-Path $PSScriptRoot ".tools"
New-Item -ItemType Directory -Force $tools | Out-Null

$zigDir = Join-Path $tools "zig"
if (-not (Get-ChildItem $zigDir -Filter "zig-x86_64-windows-*" -ErrorAction SilentlyContinue)) {
    $index = Invoke-RestMethod "https://ziglang.org/download/index.json"
    $z = $index.$ZigVersion."x86_64-windows"
    if (-not $z) { throw "Zig $ZigVersion not found in the download index" }
    $zip = Join-Path $tools "zig.zip"
    Write-Host "Downloading Zig $ZigVersion..."
    Invoke-WebRequest $z.tarball -OutFile $zip
    if ((Get-FileHash $zip -Algorithm SHA256).Hash.ToLower() -ne $z.shasum) { Remove-Item $zip; throw "Zig checksum mismatch" }
    Expand-Archive $zip $zigDir -Force
    Remove-Item $zip
}

$wv = Join-Path $tools "wv2"
if (-not (Test-Path (Join-Path $wv "build\native\include\WebView2.h"))) {
    $pkg = Join-Path $tools "wv2.zip"
    Write-Host "Downloading WebView2 SDK $WebView2Version..."
    Invoke-WebRequest "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/$WebView2Version" -OutFile $pkg
    Expand-Archive $pkg $wv -Force
    Remove-Item $pkg
}
Write-Host "Tools ready in $tools"
