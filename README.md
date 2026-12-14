# GITADORA Arena Fix

[简体中文](README.zh-CN.md)

Run **GuitarFreaks** or **DrumMania** on one monitor or route the cabinet screens to separate displays. Arena Fix adds smoother note movement and corrects animation speed above 60 Hz.

Tested on GITADORA Delta `M32-007-2025122301` with spice2x on Windows x64.

Source builds add a [Patches tab](docs/config-gui.md#patches) with optional autoplay for offline testing and [local two-player GuitarFreaks](docs/guitar-two-player.md). Both default to off. The downloads below predate these features.

## Download

| Version | Features |
| --- | --- |
| [GuitarFreaks + DrumMania beta · v0.1.21-beta.2](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.21-beta.2) | Drum controls, smoother notes, hardware video decoding and frame profiling. |
| [Stable · v0.1.20](https://github.com/Avimitin/gd-arena-fix/releases/tag/v0.1.20) | Uses `gd-arena-config.exe` and your existing launch script. Follow the [stable setup guide](https://github.com/Avimitin/gd-arena-fix/blob/v0.1.20/README.md#download-and-install). |

## Start the beta

1. Download [the Windows x64 ZIP](https://github.com/Avimitin/gd-arena-fix/releases/download/v0.1.21-beta.2/gd-arena-fix-0.1.21-beta.2-binary.zip) and extract it beside `spice64.exe` (usually in `contents`). Merge the `modules` folder. **Keep your existing `modules/gd-arena-fix.ini` when upgrading.**
2. Open **`gd-arena.exe`** and choose your game. For a single display, leave only **Center monitor** enabled.
3. Click **Center monitor** and match **Game refresh rate** to your display. The default is **4K at 120 Hz**. Try 1080p if the frame rate drops.
4. For single-monitor login and PIN entry, turn on **Enable keyboard navigation** under **Key Bindings** in beta.2 or **Patches** in a current source build. Click **Start Game** or **Save & Start**.

Settings save automatically and take effect on the next launch. If your batch file uses extra flags, add them under [Launch Options](docs/config-gui.md#start-game). Keep passwords in SpiceCfg.

| GuitarFreaks | DrumMania |
| --- | --- |
| ![GuitarFreaks with the touch screen disabled](docs/images/guitarfreaks.png) | ![DrumMania with all four screens enabled](docs/images/drummania.png) |

## Help

- **Launch problems?** Save a copy of `modules/gd-arena-fix.log` before restarting. Each launch starts a fresh log. The launcher requires [WebView2](https://developer.microsoft.com/microsoft-edge/webview2/).
- **Low FPS?** Play a song, then open [Settings → Display Diagnostics](docs/config-gui.md#display-diagnostics).

[Controls](docs/keyboard-navigation.md) · [Displays](docs/output-routing.md) · [Backgrounds](docs/config-gui.md#backgrounds) · [Characters](docs/config-gui.md#characters-experimental) · [INI settings](gd-arena-fix.ini) · [Build and test](docs/development.md#build)
