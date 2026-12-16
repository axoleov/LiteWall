CC = x86_64-w64-mingw32-gcc
RC = x86_64-w64-mingw32-windres
LIBS = -lmfplay -lmfplat -lmfuuid -luuid -lole32 -lcomdlg32 -lshell32 -luser32 -lgdi32 -ladvapi32 -lwtsapi32

LiteWall.exe: litewall.c rotmft.h rotmath.h res.o
	$(CC) -Os -s -Wall -mwindows -ffunction-sections -fdata-sections -Wl,--gc-sections -static litewall.c res.o -o $@ $(LIBS)

res.o: litewall.rc icon.ico litewall.manifest
	$(RC) -O coff litewall.rc $@

clean:
	rm -f LiteWall.exe res.o LiteWall.exe.sha256
