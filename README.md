# LiteWall

[![build](https://github.com/axoleov/LiteWall/actions/workflows/build.yml/badge.svg)](https://github.com/axoleov/LiteWall/actions/workflows/build.yml)
[![license: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![platform: Windows 10/11](https://img.shields.io/badge/platform-Windows%2010%2F11-lightgrey)

An ultra-light live wallpaper for Windows. One ~30 KB executable. No installer, no runtime, no background services.

Pick a video, it plays behind your desktop icons. That's it.

## Download

Get `LiteWall.exe` from the [latest release](https://github.com/axoleov/LiteWall/releases/latest). Run it. A tray icon appears.

## Features

- Any video as desktop wallpaper
- Scaling modes: Fill, Fit, Stretch
- Volume control and mute
- **Auto-mute** when another app is playing sound, auto-unmute when it stops
- **Power saving**: pause on fullscreen app, maximized window, battery, battery saver
- **Performance guard**: removes the wallpaper automatically when CPU, RAM or system responsiveness degrades (Low / Medium / High sensitivity)
- Start with Windows
- Remembers settings in `%APPDATA%\LiteWall\settings.ini`

## Usage

1. Run `LiteWall.exe`.
2. Right-click the tray icon, then **Choose video...** (or double-click the icon).
3. Adjust options from the tray menu.

If the performance guard removes the wallpaper, use tray > **Start wallpaper** to resume.

## Supported videos

Anything Windows can decode natively: **MP4 (H.264)**, WMV, AVI, MOV, MPG.
WebM, MKV, VP9, AV1 and HEVC depend on codecs installed on your PC and may fail.

## How it stays small

Pure Win32 C. Video playback uses the Windows Media Foundation player (MFPlay) already on your system, so no codecs or libraries are bundled. The video window is attached behind the desktop icons using the standard `Progman`/`WorkerW` technique.

## Build

Linux / CI (MinGW-w64):

```sh
sudo apt-get install mingw-w64
make
```

Windows (MinGW-w64 `gcc` in PATH):

```bat
build.bat
```

GitHub Actions builds `LiteWall.exe` on every push. Pushing a tag like `v1.0.0` publishes a release with the exe and a SHA-256 checksum.

## Known limitations

- Primary monitor only.
- Performance guard measures system CPU, RAM and stalls. It does not read game FPS or GPU load.
- The exe is unsigned, so Windows SmartScreen or antivirus may warn. Verify the SHA-256 checksum on the release page, or build it yourself.
- Not compatible with Windows N editions without the Media Feature Pack.
- Do not commit copyrighted videos to this repository.

## Roadmap

- Multi-monitor support
- Playlist / shuffle
- Installer with uninstall
- Scaling improvements
- GPU load in performance guard

## License

[MIT](LICENSE) (c) 2026 Vishwas Saini
