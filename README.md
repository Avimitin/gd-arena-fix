# GITADORA Arena Fix

[简体中文](README.zh-CN.md)

Run **GuitarFreaks** or **DrumMania** on one monitor or route the cabinet screens to separate displays. Arena Fix adds smoother note movement and corrects animation speed above 60 Hz.

Tested on GITADORA Delta `M32-007-2025122301` with spice2x on Windows x64.

The [Patches tab](docs/config-gui.md#patches) includes experimental [local two-player GuitarFreaks](docs/guitar-two-player.md), autoplay for offline testing and an option to keep Live2D on results with the left screen off. All three default to off.

## Download

| Version | Features |
| --- | --- |
| [Experimental · v0.1.25-beta.1](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.25-beta.1) | [Download the Windows x64 beta](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.25-beta.1/gd-arena-fix-0.1.25-beta.1-binary.zip) for updated [two-player GuitarFreaks](docs/guitar-two-player.md), [custom hit effects](docs/config-gui.md#note-skins-and-hit-effects) and changes to Fast startup. |
| [Stable · v0.1.24](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.24) | GuitarFreaks and DrumMania launcher, auto-start, drum controls, smoother notes, hardware video decoding, Appearance tab with live preview, static Live2D images, custom animated notes, image/video shutters and frame profiling. |
| [Previous · v0.1.20](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.20) | Uses `gd-arena-config.exe` and your existing launch script. Follow the [v0.1.20 setup guide](https://github.com/Avimitin/gd-arena-fix/blob/v0.1.20/README.md#download-and-install). |

## Download and install

1. Download [the stable Windows x64 ZIP](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.24/gd-arena-fix-0.1.24-binary.zip) or the beta above. Extract it beside `spice64.exe` (usually in `contents`). Merge the `modules` folder. **Keep your existing `modules/gd-arena-fix.ini` when upgrading.**
2. Open **`gd-arena.exe`** and choose your game. For a single display, leave only **Center monitor** enabled.
3. Click **Center monitor** and match **Game refresh rate** to your display. The default is **4K at 120 Hz**. Try 1080p if the frame rate drops.
4. For single-monitor login and PIN entry, turn on **Enable keyboard navigation** under **Patches**. Click **Start Game** or **Save & Start**.

Settings save automatically and take effect on the next launch. If your batch file uses extra flags, add them under [Launch Options](docs/config-gui.md#start-game). Keep passwords in SpiceCfg.

| GuitarFreaks | DrumMania |
| --- | --- |
| ![GuitarFreaks with the touch screen disabled](docs/images/guitarfreaks.png) | ![DrumMania with all four screens enabled](docs/images/drummania.png) |

## Help

- **Launch problems?** Save a copy of `modules/gd-arena-fix.log` before restarting. Each launch starts a fresh log. The launcher requires [WebView2](https://developer.microsoft.com/microsoft-edge/webview2/).
- **Low FPS?** Play a song, then open [Settings → Display Diagnostics](docs/config-gui.md#display-diagnostics).

[Controls](docs/keyboard-navigation.md) · [Displays](docs/output-routing.md) · [Backgrounds](docs/config-gui.md#backgrounds) · [Characters](docs/config-gui.md#characters-experimental) · [INI settings](gd-arena-fix.ini) · [Build and test](docs/development.md#build)
