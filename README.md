# Everything Preview

A native preview handler for **Everything 1.4.1** (it also works in File Explorer's preview pane). It shows fast, good-looking previews for about 300 file types.

## Install

Run `build/EverythingPreviewSetup.exe`. That's it.

- It installs for your user only and needs no admin rights. Files go to `%LOCALAPPDATA%\Programs\EverythingPreview`.
- It can turn on `show_preview_handlers_in_preview_pane` in Everything (this restarts Everything).
- Open the preview pane in Everything with **Alt+P**.
- Uninstall from **Settings → Apps**, or run the setup again. Uninstalling restores the handlers you had before (PowerToys, Adobe, Windows Media Player and so on).
- Silent options: `EverythingPreviewSetup.exe /S` and `EverythingPreviewSetup.exe /uninstall /S`.

## What it previews

| Type | Details |
|---|---|
| Code (190+ languages) | Syntax highlighting, line numbers, word wrap, encoding and line-ending detection |
| Text and logs | Colour-coded ERROR, WARN and INFO levels; the first 3 MB of huge files |
| Markdown | GitHub-style rendering with highlighted code blocks; toggle between Preview and Source |
| JSON | Pretty-printed and highlighted; toggle between Formatted and Raw |
| CSV / TSV | Table with sticky header, delimiter auto-detection and right-aligned numbers |
| HTML / SVG | Rendered in a sandbox (scripts never run); a Source view is also available |
| Images | PNG, JPG, GIF, WebP, AVIF, BMP and ICO, plus TIFF, HEIC, RAW, PSD and DDS through native WIC decoding. Zoom with the mouse wheel, drag to pan, double-click for 100% |
| Video | MP4, WebM, MOV, MKV and more. Custom player: play/pause, ±10 s skip, seek bar with hover time, volume, speed (0.25–2×), loop, open in default player. Keys: Space/K, ←/→ 5 s, J/L 10 s, ↑/↓ volume, M mute, < > speed, 0–9 jump |
| Audio | Album art, tags and a player; MP3, FLAC, WAV, OGG, M4A and Opus |
| PDF | Edge's built-in PDF viewer |
| Fonts | Real family name, size ladder, glyph grid; you can type your own sample text |
| Archives | Browsable tree for ZIP, JAR, APK, NuGet, VSIX, EPUB, MSIX and TAR |
| EXE / DLL | Icon, version info, architecture, .NET and signature flags, hex dump |
| Other binaries | Shell thumbnail (when one exists) and a hex dump |
| Folders & drives | Everything-style browser: instant filter, recursive search through Everything's index, sortable columns, icons, breadcrumbs, back/up, double-click a folder to drill in, click a file to preview it in place (Back, Backspace or Alt+← returns to the folder; Ctrl+click opens the file instead), the real Windows right-click menu, folder sizes (when Everything indexes them) |

The theme follows the host's colours. The ◐ button switches between auto, light and dark.

## Folders in Everything 1.4

Everything 1.4 picks a preview handler using only the file extension, so it never asks one to preview a folder (or an extensionless file such as `Makefile`). To cover those items:

- The installer sets Everything's `statusbar_selected_item_format` to `Size: $s | Date Modified: $m | $f`, so the status bar ends with the selected item's full path. Your previous values are backed up and restored on uninstall.
- `EverythingPreviewCompanion.exe` starts when you sign in. It reads that status bar text and, when a folder, drive or extensionless file is selected, places the same preview handler in Everything's preview pane. When a normal file is selected, it removes itself and Everything's usual preview shows.

## Self-healing

Other software can undo the installation: PowerToys registers its own previewers over these file types when it updates, and startup cleaners remove the companion's sign-in entry. Everything Preview repairs both on its own:

- The companion checks every five minutes (and when it starts) that every file type still points at Everything Preview and that its sign-in entry exists, and puts back whatever is missing.
- The preview handler starts the companion if it is not running, so one preview of any file brings folder previews back.
- Each repair, and the reason the companion stops, is written to `%USERPROFILE%\AppData\LocalLow\EverythingPreview\preview.log` (lines starting with `selfheal:` or `companion`).

To keep another program's previewer for some types, turn that off: set the DWORD `NoSelfHeal` to `1` under `HKCU\Software\EverythingPreview`.

## How it works

- `src/handler.cpp` is a COM `IPreviewHandler` (C++). It keeps **one WebView2 instance pooled and reuses it** for every preview, so previews after the first one appear almost instantly.
- `src/content.cpp` handles the native extraction work: text decoding, WIC images, ZIP and TAR listings, PE metadata, shell thumbnails and media tags.
- `src/fileserver.h` streams files to the viewer with HTTP Range support, so media seeking and PDFs work.
- `viewer/` is the UI (HTML, CSS and JS) plus highlight.js and marked.
- `companion/` contains the background program that follows Everything's selection (see above).
- `src/selfheal.h` holds the registration and repair code shared by the handler, the companion and the installer.
- `setup/` is the single-file installer with a native TaskDialog UI.

## Build

Requires Windows 10/11 x64 and Git Bash.

```powershell
.\get-tools.ps1
```

This downloads a portable Zig toolchain (SHA-256 verified) and the WebView2 SDK into `.tools/`. Then build:

```powershell
bash ./build.sh
```

The output is `build/EverythingPreviewSetup.exe`, a single-file installer that also contains the DLL, the companion and the viewer. `bash ./build.sh dll` builds only the DLL and the companion. `tests/run.ps1` renders every file in `tests/samples` through the real handler and saves screenshots to `tests/shots/`.
