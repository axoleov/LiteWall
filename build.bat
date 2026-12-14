@echo off
REM Needs MinGW-w64 (gcc + windres) in PATH
windres -O coff litewall.rc res.o
gcc -Os -s -mwindows -ffunction-sections -fdata-sections -Wl,--gc-sections -static litewall.c res.o -o LiteWall.exe -lmfplay -lmfplat -lmfuuid -luuid -lole32 -lcomdlg32 -lshell32 -luser32 -lgdi32 -ladvapi32 -lwtsapi32
