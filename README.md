# GITADORA Arena Fix

[简体中文](README.zh-CN.md)

A Windows launcher and plugin for playing **GITADORA Delta** with spice2x. Configure and launch **GuitarFreaks** or **DrumMania** from one app.

## Features

- Play solo without a touchscreen using [keyboard and numpad controls](docs/keyboard-navigation.md). Mix and match the four cabinet screens across your monitors.
- Unlock frame rates above 60 FPS, including 360 FPS on supported hardware.
- Choose a render resolution from 720p to 4K independently of your display. Lower resolutions reduce GPU load.
- Customize Live2D characters, background videos and note skins.
- Allow up to 100 ms to finish fretting after a pick with optional [Hand Sync](docs/hand-sync.md) for guitar and bass.
- Investigate stutters with the launcher's [gameplay performance report](docs/frame-profiling.md), including frame timing and CPU, GPU and memory charts.
- Bring back [two-guitar sessions](docs/guitar-two-player.md) in Delta with local split-screen play (experimental).

## Launcher

### GuitarFreaks

![GuitarFreaks with the touchscreen disabled](docs/images/guitarfreaks.png)

### DrumMania

![DrumMania with all four screens enabled](docs/images/drummania.png)

### Live2D

![Live2D character settings and result preview](docs/images/live2d.png)

## Install

Tested on Windows x64 with spice2x and GITADORA Delta `M32-007-2025122301`. The launcher requires the [WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/).

1. Download the [stable ZIP](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.24/gd-arena-fix-0.1.24-binary.zip) or [beta ZIP](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.25-beta.2/gd-arena-fix-0.1.25-beta.2-binary.zip).
2. Extract the archive into the folder containing `spice64.exe` (usually `contents`). Merge the `modules` folders. **When upgrading, keep your existing `modules/gd-arena-fix.ini`.**

## Launch

1. Open `gd-arena.exe` and select **GuitarFreaks** or **DrumMania**.
2. Enable the screens you use. For a single monitor, enable only **Center monitor**.
3. Select **Center monitor** and set **Game refresh rate** to match your display.
4. For login without a touchscreen, turn on **Patches → Enable keyboard navigation**.
5. Click **Start Game** or **Save & Start**.
