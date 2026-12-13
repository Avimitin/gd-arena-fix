# GITADORA Arena Fix

[简体中文](README.zh-CN.md)

A GITADORA Delta display and frame-rate mod loaded through spice2x.

## Features

- The game's own 4K (3840×2160) main rendering by default, plus 720p, 1080p and
  1440p reduced-render options for weaker GPUs.
- The packaged configuration uses 120 Hz with animation interpolation and smooth
  notes. The game's original timing is 60 Hz.
- Elapsed-time menu countdowns and an audio-based song clock above 60 Hz.
- Optional animation-speed correction and smoother native animation at higher
  frame rates (`AnimationTiming`).
- Optional smoother GuitarFreaks and DrumMania note motion when audio position
  updates arrive in steps (`NoteSmoothing`).
- Correct cursor reach across the full screen.
- Rendering stays independent of presentation: a routed destination rectangle
  scales the rendered image, so the render size is your choice.
- Per-side Live2D character switches for routed outputs. The packaged setup keeps
  the main screen on the primary display with the left, right and touch outputs
  off until you enable them; a side output that is off skips its optional
  characters and side compositing copies automatically.
- Interactive Windows configuration editor (`gd-arena-config.exe`) with selectable
  3D cabinet screens and English, Simplified Chinese and Traditional Chinese interfaces.
  The editor uses the Microsoft Edge WebView2 Runtime.
- Physical output routing on by default: main, left, right and touch can each
  use a borderless window or exclusive fullscreen on a chosen monitor. Enable
  any subset for one-, two-, three- or four-monitor layouts; exclusive outputs
  each need a separate monitor. Switch `[outputs] Enabled=0` to disable the plugin;
  see [docs/output-routing.md](docs/output-routing.md).

The mod changes memory only; the original game DLL stays intact.

Edited copies of the supported GITADORA Delta build can use the same address
profile when the linked image layout and the code needed by the plugin remain
compatible. Check `gd-arena-fix.log` for the selected profile or the first
conflict if initialization stops.

## Download and install

1. Open the [latest release](https://github.com/Avimitin/gd-arena-fix/releases/latest)
   and download the asset ending in **`-binary.zip`**.
2. Extract the archive contents into your game's
   `contents\modules` directory, keeping the files together:
   `gd-arena-fix.dll`, `gd-arena-fix.ini` and `gd-arena-config.exe`.
   The release provides these three files together in one ZIP.
   Keep your existing INI when upgrading unless you want to restore defaults.
3. Open `gd-arena-config.exe` and select **GuitarFreaks** or **DrumMania**.
   For one window with a touch overlay, turn off **Custom output routing**.
   To assign individual screens to monitors, turn it on. For exclusive
   outputs leave Windowed Mode and Force Single Adapter off in SpiceCfg.
4. Click **Start Game** or **Save & Start**. The editor selects the cabinet
   XMLs and layout automatically. **Launch options** shows the base command
   and accepts extra flags. Existing scripts are never imported.
   See [launch settings](docs/config-gui.md#start-game) for the exact flags
   and manual launch instructions.

Choose a resolution and refresh rate your display supports. Match any existing
`-graphics-force-refresh` argument to that rate. In windowed mode, match the
Windows desktop refresh rate too. Higher-rate modes still need gameplay testing.

For audio setup, see the [spice2x Arena audio guide](https://github.com/spice2x/spice2x.github.io/wiki/GITADORA-Arena-Model#audio).
With ASIO, try **128 samples or lower** in your audio driver's control panel.
Choose the smallest supported buffer that plays without crackling or dropouts,
then restart the game after changing it. With WASAPI, start with the device
defaults. High-refresh rendering does not require a particular audio buffer size.

Our test environment:

| Component | Configuration |
| --- | --- |
| CPU | Intel Core i5-12490F |
| Audio interface | TOPPING E4x4 Pre, using the TOPPING Pro USB Audio Device ASIO driver |
| ASIO buffer | **8 samples** |

If the mod does not activate, check `gd-arena-fix.log` beside the DLL for
unsupported settings, an unsupported game build, or a conflicting patch.
Remove this DLL's `-k` argument to stop loading the mod.

To investigate refresh rate or output FPS, play a song and open **Settings → Display diagnostics**. Compare the game's sampled ready-frame rate with the requested refresh, each enabled output's mode, spice2x launch settings and NVIDIA driver limits. Use **Copy report** to share the readings. [Reading the report](docs/config-gui.md#display-diagnostics)

## Configuration GUI (optional)

Click a screen on the cabinet or its **Enabled / Disabled** label to zoom in
and edit that output. The line from each label points to its screen, including
outputs that are currently off. Use the arrows beside the output name to
switch screens or press **Esc** to return to Settings. You can **Save** from
any pane. Restart the game to apply changes.

| DrumMania · all four outputs enabled | GuitarFreaks · Touch disabled |
| --- | --- |
| ![DrumMania cabinet with four enabled output labels](docs/images/drummania.png) | ![GuitarFreaks cabinet with the touch panel grey and its label marked Disabled](docs/images/guitarfreaks.png) |

Double-click `gd-arena-config.exe` beside the DLL, or run:

```powershell
.\gd-arena-config.exe
```

Use `--config <path>` to edit another INI. The native Windows editor
preserves comments and unknown settings and backs up existing files when
saving changes. **Save** alone leaves the game closed. See
[docs/config-gui.md](docs/config-gui.md) for the controls and limitations.

### Custom backgrounds

Under **Settings → Backgrounds**, choose a local image or video independently
for song selection, gameplay and score results. Use **All charts** for the
gameplay default. Each difficulty can override it, including both Rookie
charts. Save and restart to apply. Use PNG, JPEG or H.264 MP4 for
the widest compatibility. See [formats and framing](docs/config-gui.md#backgrounds).

### Single-monitor keyboard preview

In **Key bindings**, enable keyboard navigation, choose keys or two-key
combinations, save and restart. On Guitar P1, tap Purple (P) to confirm
login and PIN digits, or hold it for 1.25 seconds to confirm a plan.
Double-tap pink at song selection for native
settings. Use blue and yellow to change tabs. See the
[keyboard guide](docs/keyboard-navigation.md) for setup, controls and
tested scenes. This feature is disabled by default.

### Character replacements (experimental)

Open **Characters** to assign a local Live2D `.model3.json` or MMD `.pmx`
to Rio, Kyoka or Gen. Drag the model in the result preview and scroll
to resize it. Save and restart the game. Blank entries keep the original
models. See the [model requirements](docs/config-gui.md#characters-experimental).

## INI settings

The packaged `gd-arena-fix.ini` beside the DLL has a `[display]` section for
game-wide rendering and timing, and an active routing block for the four logical
outputs. The files must have matching names: `gd-arena-fix.dll` reads
`gd-arena-fix.ini`. The plugin defaults to
3840×2160 at 120 Hz with interpolated animation, smooth note movement, diagnostics off
and both legacy side disables off, with the optional side Live2D characters on.
Routing is on with the main output on the primary display and the side/touch
outputs off. Restart the game after changing a setting.

The editor's *Restore Rendering Defaults* action restores stock 60 Hz timing and preserves your output layout. The main render resolution is also
independent of the destination: the default main output scales the 4K image to
the primary monitor it presents on, and choosing 1080p or 1440p is an
intentional reduction of GPU work, not a requirement for a smaller screen.

```ini
[display]
Width=3840
Height=2160
Refresh=120
DisableLive2D=0
DisableSideCompositing=0
AnimationTiming=2
NoteSmoothing=1
Diagnostics=0
```

| Field | Default | Meaning |
| --- | --- | --- |
| `Width` | `3840` | Game default: the main-screen render width. Use one of the resolution pairs below. In routed mode this is the main source resolution; destination rectangles scale that image separately. `1920`/`2560`/`1280` reduce GPU work. |
| `Height` | `2160` | Game default: the main-screen render height. Use one of the resolution pairs below. |
| `Refresh` | `120` | Game timing rate in Hz, at least `60`. Above `60`, enables high-refresh timing fixes. Borderless scanout follows the desktop; exclusive routes have their own `Refresh` setting and require a supported display mode. Match game timing to the cadence output's refresh. Actual FPS depends on hardware and spice2x settings. |
| `DisableLive2D` | `0` | Compatibility key for older DLLs. Use each side output's `RenderLive2D` setting in this version. |
| `DisableSideCompositing` | `0` | Compatibility key for older DLLs. Disabling a side output skips that side's compositing. |
| `AnimationTiming` | `2` | Above 60 Hz: `0` leaves the game's original animation speed unchanged; `1` corrects supported animation and sprite-effect speed; `2` also smooths supported movement and fades. Sprite artwork retains its original frame count. |
| `NoteSmoothing` | `1` | `0` draws directly from the reported song position. `1` smooths GuitarFreaks and DrumMania note movement above 60 Hz while following song time. Audio playback and hit judgment are unchanged. |
| `FastStartup` | `0` | Advance ready startup tasks together, prepare cached glyphs during device setup and overlap the session countdown with loading on standalone machines. See [startup timings and scope](docs/startup-profile.md). |
| `FastLogin` | `0` | Skip card information, the player board, payment notices and login animation waits. PIN entry, agreements, plan selection and server checks still run. |
| `Diagnostics` | `0` | `1` enables extra note/selection logging and **Ctrl+Shift+F8** screenshots while the game is focused. Captures are saved beside the DLL and may briefly pause rendering. Leave at `0` for normal play. |

Keys absent from an existing file keep the runtime fallbacks: 1920×1080,
60 Hz, `AnimationTiming=0`, note smoothing on, both legacy disables on and
routing off. Those fallbacks exist so older files keep behaving as before; they
are not the game defaults. Opening an existing file preserves its settings. Switching the plugin on in the editor upgrades stock 60 Hz and original animation timing to the plugin preset. Click **Save** to write the change.

### Physical output routing (on by default)

The packaged INI presents Main in exclusive fullscreen on the primary display,
using that monitor's current size and refresh, and keeps Left, Right and Touch
off. All four routes default to exclusive fullscreen in new configurations;
choose a separate monitor before enabling another output. Existing saved modes
are preserved, and older files without `Mode` retain borderless presentation.
The editor opens with Settings on the right. Its **Enable plugin** switch writes
`[outputs] Enabled`. Zero or an absent key disables the entire plugin after restart.
The independent **Custom output routing** switch writes `[outputs] CustomRouting` (default `1`). Settings shows whether GD Arena Fix or Spice2x manages output. With custom routing enabled, the DLL keeps the game's source windows hidden and presents each enabled output
on its assigned monitor. Geometry rules, environment
overrides and known limits are documented in
[docs/output-routing.md](docs/output-routing.md).

Press **F12** to show or hide the spice2x FPS counter on the routed Main screen
with the default overlay bindings.

```ini
[outputs]
Enabled=1
MissingMonitor=disable

[output.main]
Enabled=1
Monitor=primary
Mode=exclusive
Refresh=0
X=0
Y=0
Width=0
Height=0
Fit=contain
```

`RenderLive2D` exists only in `[output.left]` and `[output.right]`. It is a
strict `0`/`1` value and defaults to `1` when absent:

| Value | Meaning |
| --- | --- |
| `1` | Draw the optional cabinet characters on that side output when the game asks for them. |
| `0` | Skip only the optional characters on that side; side compositing copies and the rest of the canvas continue. |

While a side output is off, its optional character work and side compositing
copies are skipped automatically. Shared animation updates, cleanup and other
native canvas rendering continue, and the opposite side, main and touch are
unaffected. A malformed value on an enabled, routed side is reported as a
validation error and blocks **Save**; a value on a disabled route is preserved
and ignored.

Supported `Width` / `Height` pairs:

| Output | Width | Height |
| --- | --- | --- |
| 720p | `1280` | `720` |
| 1080p | `1920` | `1080` |
| 1440p | `2560` | `1440` |
| 4K | `3840` | `2160` |

The 4K row is the game default. The smaller pairs render less; each one is a
valid intentional choice on any monitor, because presentation scales the image.

## Building locally

Run `build.cmd` to build the Windows release. To package it, run
`cmake --build --preset windows-release --target dist-zip`. The DLL, editor,
default INI, release ZIP and SHA-256 checksum are in `build/release/dist/`.
See the [development guide](docs/development.md) for prerequisites and tests.
