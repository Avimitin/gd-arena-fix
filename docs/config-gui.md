# Configuration editor

Double-click `gd-arena-config.exe`. This standalone C++ / Win32 application
edits `gd-arena-fix.ini` beside the executable. It needs Windows 10 or later;
PowerShell and a separate runtime installation are not required.

To edit a different file:

```powershell
.\gd-arena-config.exe --config "D:\path with spaces\gd-arena-fix.ini"
```

The native editor is the only configuration frontend. The binary ZIP ships
only the DLL, default INI and native editor executable.

## Setup

**Monitor management** stays above the tabs. **Custom layout** assigns the
four logical game outputs to any connected monitors. Multiple outputs can use
the same monitor. **Game controlled** uses the game's original windows and
keeps saved custom assignments inactive. Neither mode assumes a physical
monitor count. **Refresh displays** updates the inventory; **Identify** labels
connected displays for three seconds (Esc dismisses the labels).

| Tab | Settings |
| --- | --- |
| Main | Render resolution, game refresh/timing rate, animation timing, note smoothing, and main output placement |
| Left / Right | Output enablement, independent Live2D character preference, monitor and placement |
| Touch | Touch-selection output enablement, monitor and placement |
| General | Missing-monitor policy, diagnostics, restore game rendering defaults; legacy side-render switches in Game controlled mode |

Each output has a monitor selector, full-monitor or custom rectangle placement,
monitor-relative X/Y, width/height, and keep-aspect or stretch scaling.
Coordinates use physical pixels. Full-monitor placement stores zero width and
height; custom dimensions are 1–16384, and X/Y accept −65536 through 65536.
Saved disconnected monitor selections remain visible and are never silently
reassigned. Newly selected monitors use a stable Windows interface path when
available. The missing-monitor policy can keep the output off or use the
primary display. All-off, main-off and touch-only layouts are allowed.

Main rendering settings stay editable in either mode, including when the main
output is off. Render resolution and destination rectangle size are independent.
The Main refresh setting controls game timing. Each output has a Presentation
choice: **Borderless window** follows desktop refresh; **Exclusive fullscreen**
claims the selected monitor and uses its per-output Display refresh (`0` uses
the desktop rate). Output size selects a display mode in exclusive fullscreen;
the monitor must support that size and refresh. Position is disabled and reset
to zero when switching to exclusive mode. Each exclusive output needs its own
monitor. Enable any subset of Main, Left, Right and Touch, then save and restart.

The Left and Right Live2D checkboxes remain editable in Custom layout while
their outputs are off. Saving this preference does not turn on either output.
An off side skips its optional character drawing and side compositing copies;
shared animation updates and other native canvas work continue. Turning off
Live2D on an enabled side skips its optional characters while keeping the rest
of that output. In Game controlled mode these per-output preferences are
inactive; General shows the original global side-render switches instead.

The interface keeps short labels and uses tooltips for explanations. There is
no desktop preview. Pages scroll in smaller windows; Save stays visible.
Ctrl+S saves, and keyboard focus scrolls the selected control into view.

## Defaults

New configurations use the game's rendering defaults: 3840×2160, 60 Hz timing,
original animation timing, note smoothing off, diagnostics off, legacy side
disables off, and per-side Live2D on. Resolution and animation choices mark
their game defaults; other controls explain defaults in their tooltips.
60 Hz is the original timing baseline, not a measurement of cabinet panel refresh.

The initial machine layout enables Main in exclusive fullscreen on the primary
monitor at its current size and refresh, with Left, Right and Touch off. All four
routes start with Exclusive fullscreen selected; choose a different monitor for
each additional output. Existing files keep their saved modes (absent `Mode`
means borderless for compatibility). This layout is separate from game rendering defaults.
**Restore game rendering defaults** updates rendering preferences in memory
and preserves monitor management mode, output enablement and all placements.
Click Save to write them.

Existing configurations retain their settings and absent-key behavior,
including the older 1920×1080 fallback. Loading an existing file never migrates
it or changes its mode. Opening a missing file does not create it until Save.

## Saving

- Save and Save As validate settings before writing. Invalid active settings
  focus the relevant tab/control. Unchanged invalid values in disabled outputs
  are preserved with warnings; newly entered invalid values block Save.
- Comments, unknown settings, Unicode text and existing newline style are
  preserved. Compatible encodings remain intact. UTF-8 and UTF-16 BE files
  receive a conversion notice and are saved as UTF-16 LE for the game's
  Windows profile API.
- The first matching section and key determine the editable value. On Save,
  ignored duplicates in managed sections become comments, preventing routing
  parser rejection or accidental activation of ignored settings. Unknown
  sections are not consolidated.
- Changed existing files use a unique sibling `.bak-...` backup and a flushed
  temporary file followed by Windows atomic replacement. Backups are retained.
- Content is checked before writing and again before replacement. External
  edits, including a file created after opening a missing target, refuse the
  save. Reload or Save As resolves the conflict.
- Reload and closing prompt for unsaved edits. Open INI opens the saved file
  in Notepad. Active `GDMOD_*` overrides are indicated in the status line and
  listed under Help → About; the editor does not change them.

The editor does not launch the game or change Windows display settings.
Restart the game to apply saved changes.

## Development and verification

The normal CMake build produces `gd-arena-config.exe`. Its configuration model
is independent of the UI. CTest's `config-editor` test exercises defaults,
Win32 profile readback, duplicates, Unicode, inactive values, backups,
external-edit conflicts, Save As and monitor matching.

Run the actual-control UI checks separately in an interactive Windows session:

```powershell
.\dist\gd-arena-config.exe --test-ui .\build\native-ui-check
```

This creates unique test INIs and screenshots in the supplied directory, checks
editing/saving/reloading, side-off Live2D preferences, mode changes, restore,
validation navigation, external conflicts, narrow layout, keyboard scrolling
and Identify cleanup, then exits. `ui-results.txt` records timing and actual
window DPI; failures produce `FAILED.txt` and exit code 1. The test does not
use your normal INI. Use a fresh artifact directory for each run.

Also run the desktop paint regression in an unlocked Windows session with
Pillow installed in the test Python environment:

```powershell
python tests\config_editor_paint_test.py dist\gd-arena-config.exe build\paint-check
```

It briefly keeps its own test window on top, captures actual screen pixels
without moving the mouse, and checks first launch, menu visibility, tab and
group background repaints, tab changes, minimize/restore and resizing. It
uses a missing temporary INI and never saves it. The first capture does not
force a redraw. This matters because the built-in UI screenshots deliberately
use `PrintWindow` and a complete redraw, which can mask live painting defects.
`paint-results.txt` records the checks; a blank control fails the test.

Typing updates its field and schedules validation after 180 ms; it does not
rebuild the layout or re-enumerate monitors. Layout runs on resize, tab changes
and DPI changes. The manifest opts into Per-Monitor V2 DPI awareness. The UI
has been checked at actual 200% scaling and a narrow window; physical mixed-DPI
multi-monitor transitions and a four-screen cabinet have not been verified.
