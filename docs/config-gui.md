# Configuration editor

Open `gd-arena-config.exe` beside the INI, or run `gd-arena-config.exe --config "D:\cabinet\game.ini"`. Display Studio uses the installed Microsoft Edge WebView2 Runtime. On a Windows installation without it, install the [Evergreen Runtime](https://developer.microsoft.com/microsoft-edge/webview2/) first. The cabinet models, artwork and editor interface are bundled in the EXE.

Settings opens on the right. Choose DrumMania or GuitarFreaks. Each screen has a clickable label showing **Enabled** or **Disabled** in the current draft. Lines track the screens as you rotate the cabinet. Click a screen or its label to zoom in and open that output's settings. Disabled outputs can be selected too.

Close the output settings or press Escape to return to the overview, destination INI path and Save button. Keyboard focus returns to the output's label. Use Tab and Enter to select another screen. The four labels also work when 3D rendering is unavailable. The language selector supports English, 简体中文 and 繁體中文. Language and cabinet preferences are stored in the editor's local profile.

**Enable plugin** is the master switch. When enabled, the plugin always uses custom monitor assignments. On restart, disabling it bypasses all plugin rendering and timing changes while retaining the saved layout. The switch uses the existing `[outputs] Enabled` key. A missing key or `0` means off. The destination selector includes real monitor identifiers and preserves disconnected selections. **Identify displays** labels connected monitors. Changing the cabinet model switches the preview for the same INI.

Each output has its own enablement, monitor, presentation mode, image fit and geometry. Two zero dimensions mean full monitor. Exclusive fullscreen requires zero offsets and its own monitor. Side screens have independent Live2D switches. Disabled outputs appear grey in the custom layout preview.

New configurations use 120 Hz game rendering with interpolated movement and smooth notes. Switching the plugin on in the editor applies these defaults when the current settings are 60 Hz with original animation timing. Other timing combinations and per-monitor refresh choices are preserved.

Select the center monitor and expand **Game rendering** to set game resolution, refresh, animation timing and note smoothing. Game refresh and exclusive output refresh offer **60, 90, 120, 144, 160, 240 and 360 Hz**. **Use desktop refresh rate** stores `0` for an output. Borderless presentation follows the desktop. An existing non-preset rate is displayed as a read-only current value until replaced. The monitor and game must support the selected mode.

Changes preview immediately. **Save** or Ctrl+S validates the settings and writes the INI. Closing a sheet keeps pending edits. Closing the application or reloading the file prompts before discarding them. Settings also includes Save as, Reload, Open INI in Notepad, diagnostics, missing-monitor policy and Restore game rendering defaults. Restart the game after saving.

The C++ file model preserves comments, unknown fields, missing-key fallbacks and compatible encodings. Changed existing files receive a sibling backup before replacement. Concurrent edits on disk block saving. A missing file is created only on Save. See [Development](development.md) for verification.
