# Installs Everything Preview next to a real Everything 1.4.1 and takes screenshots of Everything's
# window with the preview pane showing each sample. Meant for a throwaway machine (CI): it installs
# for the current user and changes Everything's settings. Output: tests\shots\app\*.png and a log.
param([string]$EverythingZip = "https://www.voidtools.com/Everything-1.4.1.1026.x64.zip")
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"
$root = Split-Path $PSScriptRoot
$shots = Join-Path $PSScriptRoot "shots\app"
New-Item -ItemType Directory -Force $shots | Out-Null
$samples = Join-Path $PSScriptRoot "samples"

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public static class W {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h, int x, int y, int w, int ht, bool r);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public static IntPtr Find(string prefix) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => { var s = new StringBuilder(128); GetClassName(h, s, 128);
      if (IsWindowVisible(h) && (s.ToString() == prefix || s.ToString().StartsWith(prefix + "_("))) { found = h; return false; } return true; }, IntPtr.Zero);
    return found;
  }
}
"@
[W]::SetProcessDPIAware() | Out-Null
try { Set-DisplayResolution -Width 1600 -Height 1200 -Force | Out-Null } catch { "Set-DisplayResolution: $_" }
"Screen: $([System.Windows.Forms.SystemInformation]::VirtualScreen)"

function Shot([string]$name, [IntPtr]$hwnd) {
  $r = if ($hwnd -ne [IntPtr]::Zero) { [Drawing.Rectangle]::new(0, 0, 1280, 760) } else { [System.Windows.Forms.SystemInformation]::VirtualScreen }
  $bmp = New-Object Drawing.Bitmap $r.Width, $r.Height
  $g = [Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.Location, [Drawing.Point]::Empty, $r.Size)
  $bmp.Save((Join-Path $shots "$name.png")); $g.Dispose(); $bmp.Dispose()
  "saved $name.png"
}

# Start-Process -Wait also waits for every program the started one launches (the installer starts
# the companion, which never exits), so wait for the process itself, with a limit.
function Run([string]$exe, [string]$arguments, [int]$seconds = 60) {
  $p = Start-Process $exe $arguments -PassThru
  if (-not $p.WaitForExit($seconds * 1000)) { "still running after ${seconds}s: $exe $arguments" }
  return $p
}

# --- Everything 1.4.1, portable
$evDir = "C:\EverythingPortable"
New-Item -ItemType Directory -Force $evDir | Out-Null
Invoke-WebRequest $EverythingZip -OutFile "$evDir\ev.zip"
Expand-Archive "$evDir\ev.zip" $evDir -Force
$ev = "$evDir\Everything.exe"
"Everything: $((Get-Item $ev).VersionInfo.FileVersion)"
# First run writes Everything.ini when it exits; the installer needs that file to exist.
Start-Process $ev "-startup"; Start-Sleep 20
Run $ev "-exit" 30 | Out-Null; Start-Sleep 5
"ini after first run: $(Test-Path "$evDir\Everything.ini")"
Start-Process $ev "-startup"; Start-Sleep 5

# --- Everything Preview, with its diagnostic log on
New-Item -Force HKCU:\Software\EverythingPreview | Out-Null
Set-ItemProperty HKCU:\Software\EverythingPreview Log 1 -Type DWord
$p = Run (Join-Path $root "build\EverythingPreviewSetup.exe") "/S" 90
"setup exit code: $(($p | Select-Object -Last 1).ExitCode)"
Start-Sleep 20   # Everything was restarted by the installer and is indexing
"--- preview/statusbar settings in Everything.ini"
Get-Content "$evDir\Everything.ini" | Select-String "preview|statusbar_sel|show_selected" | ForEach-Object { $_.Line }
"--- processes"; Get-Process Everything*, msedgewebview2 -ErrorAction SilentlyContinue | Select-Object Name, Id | Format-Table | Out-String

# --- one screenshot per sample: search the folder, select the item, wait for the preview
$targets = @(
  @{ name = "code";     search = "`"$samples\`"";  select = "$samples\sample.py" },
  @{ name = "markdown"; search = "`"$samples\`"";  select = "$samples\README.md" },
  @{ name = "csv";      search = "`"$samples\`"";  select = "$samples\cities.csv" },
  @{ name = "json";     search = "`"$samples\`"";  select = "$samples\package.json" },
  @{ name = "log";      search = "`"$samples\`"";  select = "$samples\server.log" },
  @{ name = "archive";  search = "`"$samples\`"";  select = "$samples\bundle.zip" },
  @{ name = "image";    search = "`"$samples\`"";  select = "$samples\logo.svg" },
  @{ name = "html";     search = "`"$samples\`"";  select = "$samples\page.html" },
  @{ name = "folder";   search = "parent:$PSScriptRoot";  select = $samples }
)
function Open($t, [int]$wait, [int]$w = 1280, [int]$ht = 760) {
  Start-Process $ev @("-search", $t.search, "-select", "`"$($t.select)`"")
  Start-Sleep $wait
  $h = [W]::Find("EVERYTHING")
  if ($h -ne [IntPtr]::Zero) {
    [W]::ShowWindow($h, 1) | Out-Null; [W]::MoveWindow($h, 0, 0, $w, $ht, $true) | Out-Null; [W]::SetForegroundWindow($h) | Out-Null
    Start-Sleep 4
  } else { "no Everything window found for $($t.name)" }
  return $h
}
function Close { Run $ev "-close" 15 | Out-Null; Start-Sleep 1 }

# Warm-up: the first window opens at Everything's default size; size it once so that the size is
# remembered and every screenshot starts with the pane already laid out.
# The window grows while a preview is showing here, so this shot also checks that the preview
# follows the pane.
$h = Open $targets[0] 15 | Select-Object -Last 1
Shot "warmup" $h
Close
foreach ($t in $targets) {
  $h = Open $t 6 | Select-Object -Last 1
  Shot $t.name $h
  Close
}

# Resize check: open small, then grow the window while a preview is showing. The preview has to
# follow the pane (the log shows whether the host sent SetRect).
$h = Open $targets[0] 6 900 600 | Select-Object -Last 1
[W]::MoveWindow($h, 0, 0, 1280, 760, $true) | Out-Null; Start-Sleep 5
Shot "resize" $h
Close

"--- preview.log"
$log = "$env:USERPROFILE\AppData\LocalLow\EverythingPreview\preview.log"
if (Test-Path $log) { Get-Content $log -Tail 60; Copy-Item $log $shots } else { "no preview.log" }
