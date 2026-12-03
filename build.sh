#!/bin/sh
# Build Diesel Launcher with MinGW-w64 (Linux cross compiler, or MSYS2 MinGW64 shell on Windows).
set -e
cd "$(dirname "$0")"
CXX=${CXX:-x86_64-w64-mingw32-g++}
WINDRES=${WINDRES:-x86_64-w64-mingw32-windres}
STRIP=${STRIP:-x86_64-w64-mingw32-strip}
command -v "$CXX" >/dev/null 2>&1 || { CXX=g++; WINDRES=windres; STRIP=strip; }   # MSYS2 MinGW64
mkdir -p build
"$WINDRES" -I res res/res.rc -O coff -o build/res.o
"$CXX" -O2 -std=c++17 -municode -mwindows -static -ffunction-sections -fdata-sections -Wl,--gc-sections \
  -Wl,-Map=build/DieselLauncher.map src/DieselLauncher.cpp build/res.o -o build/DieselLauncher_full.exe \
  -lgdiplus -lwinhttp -lwinmm -ldwmapi -lcomctl32 -lcomdlg32 -lole32 -luuid -lwindowscodecs -luxtheme \
  -lshlwapi -lxinput -lversion -lshell32 -ldbghelp -lmsimg32
"$STRIP" -o build/DieselLauncher.exe build/DieselLauncher_full.exe
echo "Built build/DieselLauncher.exe"
