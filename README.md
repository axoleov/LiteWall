# LiteWall

[![build](https://github.com/axoleov/LiteWall/actions/workflows/build.yml/badge.svg)](https://github.com/axoleov/LiteWall/actions/workflows/build.yml)
[![license: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![platform: Windows 10/11](https://img.shields.io/badge/platform-Windows%2010%2F11-lightgrey)

An ultra-light live wallpaper for Windows. One small executable (about 70 KB). No installer, no runtime, no background services.

Pick a video, it plays behind your desktop icons. That's it.

## Download

Get `LiteWall.exe` from the [latest release](https://github.com/axoleov/LiteWall/releases/latest). Run it. A tray icon appears.

## Features

- Any video as desktop wallpaper, with a **seamless infinite loop**: a second copy of the video is pre-rolled in the background and takes over a few milliseconds before the end, so the picture never stops (no black flash, no restart hitch)
- **Live status** in the right-click menu and tray tooltip: Running, Paused or Removed, with the cause (fullscreen app, `game.exe` running, on battery, locked PC, outside schedule, high CPU, low RAM, ...)
- **Playlist / folder**: pick a folder, shuffle or play in order, switch when a video ends or every 5 / 15 / 30 / 60 minutes, with a **smooth fade transition** (off / 0.3 s / 0.6 s / 1 s)
- **Playback speed**: 0.25x, 0.5x, 0.75x, 1x, 1.5x, 2x
- Scaling modes: Fill, Fit, Stretch
- **Rotate** the video 90° clockwise, 180° or 90° counter-clockwise (software rotation, see limitations)
- Volume control and mute
- **Auto-mute** when another app is playing sound, auto-unmute when it stops
- **Power saving**: pause on fullscreen app, maximized window, battery, battery saver
- **Pause on lock screen, display off, or remote session**
- **Pause while chosen apps run** (games, editors, recorders): pick from running apps in the tray menu
- **Schedule**: run only during set hours (presets in the menu, custom hours in settings.ini)
- **Performance guard**: removes the wallpaper automatically when CPU, RAM or system responsiveness degrades (Low / Medium / High sensitivity)
- Start with Windows
- **Remove LiteWall**: one menu item deletes every setting and the startup entry (see below)
- Remembers settings in `%APPDATA%\LiteWall\settings.ini`

## Usage

1. Run `LiteWall.exe`.
2. Right-click the tray icon, then **Choose video...** (or double-click the icon).
3. Adjust options from the tray menu.

If the performance guard removes the wallpaper, use tray > **Start wallpaper** to resume.

### Settings file

`%APPDATA%\LiteWall\settings.ini` holds every option. A few are only editable there:

| Key | Meaning |
|---|---|
| `scheduleStartHour`, `scheduleEndHour` | Custom schedule, 0-23. Used when `schedule=1`. Overnight ranges work (22 to 6). |
| `blockApps` | Semicolon-separated exe names, e.g. `game.exe;obs64.exe` |
| `speedPercent` | Playback speed in percent, 10 to 400 |
| `rotate` | 0, 90 (clockwise), 180 or 270 (counter-clockwise) |
| `transitionMs` | Playlist fade length in milliseconds, 0 to 3000 (0 = off) |

### Remove LiteWall (uninstall data)

Tray menu > **Remove LiteWall (delete all data)...** asks for confirmation, then:

- removes the Windows startup entry (`HKCU\...\Run\LiteWall` and its `StartupApproved` flag),
- deletes `%APPDATA%\LiteWall` (settings.ini and anything else in that folder) and `HKCU\Software\LiteWall`,
- closes LiteWall, which will not write any settings again.

`LiteWall.exe` itself is **not** deleted: delete it by hand afterwards. LiteWall keeps nothing anywhere else. Windows' own activity records (for example the Recent files list or the tray icon history) are part of Windows and are not touched.

### Status

Right-click the tray icon: the first line shows the state, for example `Status: Paused - fullscreen app` or `Status: Removed - CPU usage stayed very high`. Hovering the tray icon shows the same text.

Outside the schedule the wallpaper is **stopped** (your normal wallpaper shows), not paused.

Audio pitch at non-1x speed depends on what Media Foundation supports for the file.

## Supported videos

Anything Windows can decode natively: **MP4 (H.264)**, WMV, AVI, MOV, MPG.
WebM, MKV, VP9, AV1 and HEVC depend on codecs installed on your PC and may fail.

## How it stays small

Pure Win32 C. Icon, version info and manifest are embedded resources. Video playback uses the Windows Media Foundation player (MFPlay) already on your system, so no codecs or libraries are bundled. The video window is attached behind the desktop icons using the standard `Progman`/`WorkerW` technique.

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

- **Rotate is done in software** (a small filter inside LiteWall rotates every frame), so it uses extra CPU, roughly like decoding the video a second time; use it on 1080p or smaller videos. If rotation cannot be applied, LiteWall turns it off and shows a notification with the error code.
- Transition is a fade through black, not a cross-dissolve between two videos.
- Seamless loop: about 2.5 s before each loop ends, LiteWall briefly opens a second copy of the video, so CPU and RAM rise for a moment around the loop point. Clips shorter than 3 s use a simple restart instead, which can still show a tiny hitch. A very small audio click at the loop point is possible if the file's audio does not loop cleanly. Videos whose last frame matches the first frame look best.
- Primary monitor only.
- Playlist scans the chosen folder only (no subfolders) when you pick it or start the app.
- "Pause while apps run" checks whether the process is running, not whether its window is focused.
- Performance guard measures system CPU, RAM and stalls. It does not read game FPS or GPU load.
- The exe is unsigned, so Windows SmartScreen or antivirus may warn. Verify the SHA-256 checksum on the release page, or build it yourself.
- Not compatible with Windows N editions without the Media Feature Pack.
- Do not commit copyrighted videos to this repository.

## Antivirus warnings

LiteWall is a small, unsigned, rarely seen program, and it does things that generic scanners (Avast `IDP.Generic`, Windows SmartScreen, ...) look at suspiciously: it attaches a window behind the desktop icons (the `Progman`/`WorkerW` technique every live-wallpaper app uses), can add a Windows startup entry when you tick "Start with Windows", reads the process list for "Pause when apps run", and "Remove LiteWall" deletes its own settings and registry values. Heuristic and behaviour-based detections are often false positives for such programs.

What you can check yourself:

- The exe has no networking code: it imports no `ws2_32`, `wininet` or `winhttp` DLLs, and contains no URLs.
- It only writes to `%APPDATA%\LiteWall\settings.ini` and, if you enable it, `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.
- Verify the download: in PowerShell run `Get-FileHash .\LiteWall.exe -Algorithm SHA256` and compare it with `LiteWall.exe.sha256` on the release page.
- Or build it yourself from this source (see Build) and run your own exe.

If your antivirus still blocks it, you can send the file to the vendor as a false positive (Avast: https://www.avast.com/false-positive-file-form.php) or add an exclusion for the exe. Only do this if the SHA-256 matches the release, or you built it yourself. Code signing would remove most of these warnings but needs a paid certificate.

## Roadmap

- Multi-monitor support
- True cross-dissolve transition and GPU-side rotation (needs a Media Engine based renderer)
- Installer with uninstall
- Scaling improvements
- GPU load in performance guard

## License

[MIT](LICENSE) (c) 2026 Vishwas Saini
