# Configuration editor

Open `gd-arena-config.exe` beside the INI, or run `gd-arena-config.exe --config "D:\cabinet\game.ini"`. Display Studio uses the installed Microsoft Edge WebView2 Runtime. On a Windows installation without it, install the [Evergreen Runtime](https://developer.microsoft.com/microsoft-edge/webview2/) first. The cabinet models, artwork and editor interface are bundled in the EXE.

Settings opens on the right. Choose DrumMania or GuitarFreaks. Each screen has a clickable label showing **Enabled** or **Disabled** in the current draft. Lines track the screens as you rotate the cabinet. Click a screen or its label to zoom in and open that output's settings. Disabled outputs can be selected too.

Close the output settings or press Escape to return to the overview, destination INI path and Save button. Keyboard focus returns to the output's label. Use Tab and Enter to select another screen. The four labels also work when 3D rendering is unavailable. The language selector supports English, 简体中文 and 繁體中文. Language and cabinet preferences are stored in the editor's local profile.

**Enable plugin** controls the DLL. **Custom output routing** chooses who manages the screens. With both enabled, GD Arena Fix uses the saved assignments with `-gdalayout 4`. Turn off custom routing to let Spice2x manage output while the plugin applies game rendering and timing settings. Use `-gdalayout 1` for the single-monitor touch overlay. Settings shows the selected owner immediately. Save and restart the game to apply it. Switching owners preserves the saved layout.

**Identify displays** labels connected monitors. Changing the cabinet model switches the preview for the same INI.

Each output has its own enablement, monitor, presentation mode, image fit and geometry. Two zero dimensions mean full monitor. Exclusive fullscreen requires zero offsets and its own monitor. Side screens have independent Live2D switches. Disabled outputs appear grey in the custom layout preview.

New configurations use 120 Hz game rendering with interpolated movement and smooth notes. Switching the plugin on in the editor applies these defaults when the current settings are 60 Hz with original animation timing. Other timing combinations and per-monitor refresh choices are preserved.

Select the center monitor to see **Game rendering** at the top of the panel. Game resolution, refresh, animation timing and note smoothing are always visible above the output routing controls. Game refresh and exclusive output refresh offer **60, 90, 120, 144, 160, 240 and 360 Hz**. **Use desktop refresh rate** stores `0` for an output. Borderless presentation follows the desktop. An existing non-preset rate is displayed as a read-only current value until replaced. The monitor and game must support the selected mode.

Changes preview immediately. **Save** or Ctrl+S validates the settings and writes the INI. Closing a sheet keeps pending edits. Closing the application or reloading the file prompts before discarding them. Settings also includes Save as, Reload, Open INI in Notepad, diagnostics, missing-monitor policy and Restore game rendering defaults. Restart the game after saving.

### Fast startup and Fast login

In **Settings**, choose either or both options, save and restart the game.
Both default to off and work independently of keyboard navigation.

- **Fast startup** processes ready resources together and prepares the
  font cache in `%LOCALAPPDATA%\gd-arena-fix\glyphs-v1.bin` during device
  setup. On standalone machines a three-second timer runs alongside reader checks, requests
  and resource loading. The first launch builds the cache. Clearing the
  switch disables cache use and restores native startup on the next launch.
  See the [startup profile](startup-profile.md).
- **Fast login** shortens the four-second caution after entry for guest
  and card play. Payment, interactive notices and loading still run.

### Key bindings

Open **Key bindings** next to **Settings**. Enable keyboard navigation,
select a key button and press one key or hold two keys together. Release
to record. Esc cancels, × clears an action, and **Restore default keys**
resets all 10 assignments. The tab uses the same Save and reload controls
as the output settings. Save and restart the game to apply changes.

The editor identifies duplicate bindings and single keys that would also
trigger as part of a chord. Keep the assignments separate from external
Spice and instrument bindings. See the [keyboard guide](keyboard-navigation.md)
for the supported keys and in-game controls.

### Display diagnostics

After playing, open **Settings → Display diagnostics**. The report shows the latest logged presentation interval, the saved INI, the configured destination and mode for each enabled output, current Windows display modes, and the NVIDIA frame limit and vertical sync policy for `spice64.exe`. It uses the active global NVIDIA profile if the driver has no application profile. Missing readings appear as unavailable.

The editor reads `gd-arena-fix.log` beside the INI. It finds the newest `log.txt`, `spice2x.log`, or `spice.log` there or in the parent game directory when the INI is under `modules`. **Choose spice2x log** opens a log from another location. The report distinguishes the launcher’s requested refresh and D3D9 display mode from the plugin’s callback rate and frames ready. A missing, incomplete, or older plugin log can still yield a timing sample if spice2x captured one for that launch. A sample taken during startup or pause can be slower than gameplay. The estimated ready-frame rate is the callback rate multiplied by the fraction of callbacks with output ready. With multiple routed screens, a callback counts once if any output presented. Individual monitors’ delivered FPS and input latency are outside this measurement. The report compares the sample with the refresh requested during that run when available, and labels comparisons against the saved configuration when the log omits the request.

The spice2x section lists recognized display and plugin options from the last launch. When the command line and SpiceCfg specify different values, it shows the winner recorded by the launcher. Findings cover Arena layout, exclusive output, refresh, buffering, and flags that disable the F12 overlay. A missing launch header is reported as unavailable.

**Copy report** copies the displayed findings, including the local log paths, for a support request. Unrelated arguments, server addresses, and hook DLL paths are omitted. The check reads logs and driver settings locally and does not change them.

The C++ file model preserves comments, unknown fields, missing-key fallbacks and compatible encodings. Changed existing files receive a sibling backup before replacement. Concurrent edits on disk block saving. A missing file is created only on Save. See [Development](development.md) for verification.
