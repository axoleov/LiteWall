CC = x86_64-w64-mingw32-gcc
LiteWall.exe: litewall.c
	$(CC) -Os -s -Wall -mwindows -ffunction-sections -fdata-sections -Wl,--gc-sections -static litewall.c -o $@ -lmfplay -lmfplat -lmfuuid -luuid -lole32 -lcomdlg32 -lshell32 -luser32 -lgdi32 -ladvapi32
