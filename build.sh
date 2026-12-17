#!/usr/bin/env bash
# Build ClashAutoSwitch with MinGW-w64 GCC (static, no extra runtime DLLs).
set -euo pipefail
cd "$(dirname "$0")"

# Make sure MinGW DLLs are discoverable by cc1/ld when invoked from Git Bash.
if [ -d "/c/msys64/mingw64/bin" ]; then
  export PATH="/c/msys64/mingw64/bin:$PATH"
fi
GCC="${GCC:-gcc}"
WINDRES="${WINDRES:-windres}"

mkdir -p build
"$WINDRES" -I src --codepage=65001 -i src/resource.rc -o build/resource.o

"$GCC" -O2 -Wall -Wextra -std=c11 \
  -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DUNICODE -D_UNICODE \
  -finput-charset=UTF-8 -mwindows -municode -static -static-libgcc -I src \
  src/main.c src/util.c src/json.c src/config.c src/clash.c src/speedtest.c src/engine.c \
  build/resource.o \
  -lws2_32 -lwinhttp -lcomctl32 -lgdi32 -luser32 -lshell32 -lshlwapi -lole32 -luxtheme \
  -o build/ClashAutoSwitch.exe

echo "Build OK: build/ClashAutoSwitch.exe"
