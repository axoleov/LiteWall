# Changelog

## 1.4.0
- Fix: a true seamless infinite loop. Instead of rewinding one player (which always hitches), a second player is pre-rolled about 2.5 s before the end in a window behind the first, started a few milliseconds before the end and raised over it. The finished player is then closed. Clips shorter than 3 s still use a simple restart.
- Fix: the wallpaper windows clip each other (WS_CLIPSIBLINGS) so the standby window can never paint over the visible one.
- Docs: new "Antivirus warnings" section (what the app does, how to verify the download, how to report a false positive).

## 1.3.0
- Fix: Rotate did not work. Rewritten: LiteWall now rotates frames itself with a small built-in Media Foundation filter (90 clockwise, 180, 90 counter-clockwise). If rotation cannot be applied it turns itself off and shows the error code.
- New: "Remove LiteWall (delete all data)..." removes all settings, saved data and the startup entry, then closes. The exe is left in place.
- Fix: the Volume 0% and 25% menu items were wired to "Next video" and "Shuffle" (menu id clash since 1.1.0).

## 1.2.0
- Fix: flicker when the video loops. The video now restarts just before its end instead of stopping, and the wallpaper window no longer repaints black over a playing video.
- New: live status (Running / Paused / Removed + cause) at the top of the tray menu and in the tray tooltip.
- New: Rotate 90 / 180 / 270 (experimental, Video Processor MFT effect).
- New: smooth fade transition when the playlist changes video (off / 0.3 s / 0.6 s / 1 s).
- New settings keys: `rotate`, `transitionMs`.
- Menu shows the current video name and position in the playlist.

## 1.1.0
- Playlist / folder wallpaper with shuffle; change on video end or every 5 / 15 / 30 / 60 min; "Next video".
- Pause on lock screen, display off and remote session.
- Pause while chosen apps are running (pick from running apps in the tray menu).
- Schedule: run only during set hours (3 presets + custom hours in settings.ini).
- Playback speed 0.25x to 2x.
- Embedded icon, version info and manifest (DPI aware, Common Controls v6).
- Tray balloon notifications instead of popups for schedule / guard events.

## 1.0.0
- First public release.
- Video wallpaper via Media Foundation (MFPlay).
- Tray menu: choose video, pause, mute, volume, scaling, autostart.
- Power saving: fullscreen, maximized, battery, battery saver.
- Auto-mute when other apps play sound.
- Performance guard: removes wallpaper on high CPU / RAM / system stall.
