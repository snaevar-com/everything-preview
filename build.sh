#!/usr/bin/env bash
# Builds EverythingPreview.dll and Setup.exe with the portable Zig toolchain.
set -e
cd "$(dirname "$0")"
# Run get-tools.ps1 once to download Zig + the WebView2 SDK into .tools. The path stays relative
# on purpose: the compiler is a Windows program, and an absolute path from bash ($PWD) reaches it
# as /mnt/c/... under WSL's bash, or mangled when the folder name has non-ASCII letters.
T="${EP_TOOLS:-.tools}"
Z="$(ls -d "$T"/zig/zig-x86_64-windows-*/zig.exe | head -1)"
WV="$T/wv2/build/native"
OUT=build/out
mkdir -p $OUT/viewer
CXX=("$Z" c++ -target x86_64-windows-gnu -O2 -std=c++17 -fms-extensions -Wno-dll-attribute-on-redeclaration -Isrc -Isrc/shim -I"$WV/include")
LIBS=(-lole32 -loleaut32 -luuid -lshlwapi -lshell32 -lwindowscodecs -luser32 -lgdi32 -ladvapi32 -lversion -lpropsys)

echo "== DLL"
"${CXX[@]}" -shared src/handler.cpp src/content.cpp src/folder.cpp src/exports.def -o $OUT/EverythingPreview.dll "${LIBS[@]}"
cp "$WV/x64/WebView2Loader.dll" $OUT/
cp viewer/index.html viewer/app.js viewer/app.css viewer/vendor.js viewer/folder.js viewer/LICENSES.txt $OUT/viewer/

echo "== Companion"
"${CXX[@]}" -municode -Wl,--subsystem,windows companion/companion.cpp -o $OUT/EverythingPreviewCompanion.exe -lole32 -luuid -lshlwapi -lshell32 -luser32 -lgdi32 -ladvapi32

if [ "$1" != "dll" ]; then
  echo "== Setup"
  "${CXX[@]}" -municode -Wl,--subsystem,windows setup/setup.cpp setup/setup.rc -o build/EverythingPreviewSetup.exe "${LIBS[@]}" -lcomctl32
fi
rm -f $OUT/*.lib $OUT/*.pdb build/*.lib build/*.pdb
ls -la $OUT build
