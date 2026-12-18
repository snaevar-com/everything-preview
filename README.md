# Everything Preview

A native preview handler for **[Everything 1.4.1](https://www.voidtools.com/downloads/)** (it also works in File Explorer's preview pane). It shows fast, good-looking previews for about 300 file types.

![Everything with a Markdown file rendered in its preview pane](docs/screenshots/markdown.png)

| | |
|---|---|
| ![Python source with syntax highlighting](docs/screenshots/code.png) | ![CSV shown as a table](docs/screenshots/csv.png) |
| ![Log file with colour-coded levels](docs/screenshots/log.png) | ![Formatted JSON](docs/screenshots/json.png) |
| ![Browsable ZIP archive](docs/screenshots/archive.png) | ![SVG image](docs/screenshots/image.png) |
| ![HTML page rendered in a sandbox](docs/screenshots/html.png) | ![Folder contents shown for a selected folder](docs/screenshots/folder.png) |

<sub>Screenshots of Everything 1.4.1 with Everything Preview installed, showing the files in `tests/samples`. They are taken on a clean Windows machine by `tests/app-screenshots.ps1` (the "Windows build and screenshots" workflow).</sub>

This is an independent project. It is not affiliated with, endorsed by or supported by voidtools, the makers of Everything.

## Supported versions

| | Status |
|---|---|
| [Everything 1.4.1](https://www.voidtools.com/downloads/) | Supported. This is the version Everything Preview is written for and tested with. |
| [Everything 1.5 beta](https://www.voidtools.com/everything-1.5a/) (1.5b) | Expected to work, not yet tested. It uses the same program, window and settings-file names as 1.4. |
| Everything 1.5 alpha (1.5a), and any version started with `-instance <name>` | Expected to work, not yet tested. The installer, the companion and the folder search look for Everything under instance names too: `Everything64.exe`, `Everything-1.5a.ini`, and window classes ending in `_(1.5a)`. |
| Portable copies of Everything | Supported. The installer also sets up an `Everything.ini` kept next to the program, if Everything is running when you install or it is in its default folder. The automated Windows run installs into a portable Everything 1.4.1. |
| File Explorer on Windows 10 and 11 | Supported. Everything does not have to be installed: without it you still get previews in Explorer's preview pane. |
| Everything older than 1.4.1 | Not supported: these versions have no preview pane. |

If you install Everything after Everything Preview, run the setup again so it can apply Everything's settings. If something does not work with a 1.5 build, please open an issue and say which build it is.

## Install

**[Download EverythingPreviewSetup.exe](https://github.com/snaevar-com/everything-preview/raw/main/dist/EverythingPreviewSetup.exe)** and run it. It needs Windows 10 or 11 (x64) and the [WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/), which Windows 11 and current Windows 10 already include.

Two things to know before you run it:

- **The installer is not code-signed.** Windows SmartScreen will show "Windows protected your PC"; choose **More info → Run anyway**. You can check the download against [`dist/SHA256SUMS`](dist/SHA256SUMS) with `Get-FileHash EverythingPreviewSetup.exe`, or build it yourself (see [Build](#build)).
- **It becomes the preview handler for about 300 file extensions, folders and drives**, replacing the ones you have now (PowerToys, Adobe, Windows Media Player and so on) for your user account. The previous handlers are backed up and put back when you uninstall. The full list is in [`src/filetypes.h`](src/filetypes.h).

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
| HTML / SVG | Rendered in a sandbox: scripts never run and nothing is fetched from the network, only files from the page's own folder. A Source view is also available |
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

## Folders in Everything

Everything 1.4 picks a preview handler using only the file extension, so it never asks one to preview a folder (or an extensionless file such as `Makefile`). To cover those items:

- The installer sets Everything's `statusbar_selected_item_format` to `Size: $s | Date Modified: $m | $f`, so the status bar ends with the selected item's full path. Your previous values are backed up and restored on uninstall.
- `EverythingPreviewCompanion.exe` starts when you sign in. It reads that status bar text and, when a folder, drive or extensionless file is selected, places the same preview handler in Everything's preview pane. When a normal file is selected, it removes itself and Everything's usual preview shows.

## Privacy and safety

- Previews never touch the network. Markdown and HTML can show images, styles and fonts from the previewed file's own folder (and its subfolders) and nothing else; remote content is blocked and scripts in previewed files never run.
- The files you preview are not logged. `%USERPROFILE%\AppData\LocalLow\EverythingPreview\preview.log` (capped at 256 KB) only holds self-healing and companion events (see below). For troubleshooting, set the DWORD `Log` to `1` under `HKEY_CURRENT_USER\Software\EverythingPreview` and restart Everything or Explorer; the log then also records the path of each previewed file. Delete the value to turn that off.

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
- `src/everything.h` knows the names Everything uses for its windows, programs and settings files across versions and instances.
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

The output is `build/EverythingPreviewSetup.exe`, a single-file installer that also contains the DLL, the companion and the viewer. `bash ./build.sh dll` builds only the DLL and the companion. The installer in `dist/` is a copy of that file.

The build also cross-compiles from Linux or macOS: put Zig and the unpacked WebView2 SDK package in a folder laid out like `.tools/`, then run `EP_TOOLS=<folder> EP_ZIG=<path to zig> bash ./build.sh`.

## Tests

```powershell
bash ./build.sh tests
```

This builds the test programs into `build/`:

- `tests/app-screenshots.ps1` downloads a portable Everything 1.4.1, runs the installer and takes a screenshot of Everything's window for each sample, into `tests/shots/app/`. It installs for the current user and changes Everything's settings, so it is meant for a throwaway machine; the workflow in `.github/workflows/windows.yml` runs it on every push.
- `tests/run.ps1` renders every file in `tests/samples` through the real handler (`testhost.exe`) and saves screenshots to `tests/shots/`.
- `parsertest.exe` runs the native archive and executable parsers without a window. `python tests/make_crafted.py` writes malformed inputs to `tests/crafted/`; run `build\parsertest.exe (Get-ChildItem tests\crafted).FullName` and check that every file gets a line of output.
- `selfheal_test.exe` checks the self-healing registration against the real registry. It changes the current user's registration, so run it only in a throwaway profile.
- `lowrun.exe` starts a program at low integrity, the way File Explorer hosts preview handlers.

## Licence

Everything Preview is released under the [MIT licence](LICENSE).

## Third-party software

The installer includes [highlight.js](https://highlightjs.org) (BSD-3-Clause), [marked](https://marked.js.org) (MIT) and Microsoft's WebView2 loader (BSD-style licence). Their licence texts are in [`viewer/LICENSES.txt`](viewer/LICENSES.txt), which is installed with the program. The Everything IPC constants in `src/folder.cpp` follow the Everything SDK.
