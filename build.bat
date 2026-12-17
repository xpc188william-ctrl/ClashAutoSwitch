@echo off
setlocal
cd /d "%~dp0"

set "GCC=gcc"
set "WINDRES=windres"
where gcc >nul 2>nul
if errorlevel 1 (
  if exist "C:\msys64\mingw64\bin\gcc.exe" (
    set "PATH=C:\msys64\mingw64\bin;%PATH%"
    set "GCC=C:\msys64\mingw64\bin\gcc.exe"
    set "WINDRES=C:\msys64\mingw64\bin\windres.exe"
  ) else (
    echo MinGW-w64 gcc not found. Install MSYS2 and add C:\msys64\mingw64\bin to PATH.
    exit /b 1
  )
)

if not exist build mkdir build
"%WINDRES%" -I src --codepage=65001 -i src\resource.rc -o build\resource.o
if errorlevel 1 exit /b 1

"%GCC%" -O2 -Wall -Wextra -std=c11 ^
  -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DUNICODE -D_UNICODE ^
  -finput-charset=UTF-8 -mwindows -municode -static -static-libgcc -I src ^
  src\main.c src\util.c src\json.c src\config.c src\clash.c src\speedtest.c src\engine.c ^
  build\resource.o ^
  -lws2_32 -lwinhttp -lcomctl32 -lgdi32 -luser32 -lshell32 -lshlwapi -lole32 -luxtheme ^
  -o build\ClashAutoSwitch.exe
if errorlevel 1 exit /b 1

echo Build OK: build\ClashAutoSwitch.exe
endlocal
