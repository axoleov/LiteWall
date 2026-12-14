@echo off
REM Needs MinGW-w64 gcc in PATH
gcc -Os -s -mwindows -ffunction-sections -fdata-sections -Wl,--gc-sections -static litewall.c -o LiteWall.exe -lmfplay -lmfplat -lmfuuid -luuid -lole32 -lcomdlg32 -lshell32 -luser32 -lgdi32 -ladvapi32
