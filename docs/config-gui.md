# Configuration editor

Open `gd-arena.exe` beside `spice64.exe`. The launcher always runs the copy of `spice64.exe` in its own directory and edits `modules/gd-arena-fix.ini` under that directory. To switch installations, open the launcher in the other game directory. Display Studio uses the installed Microsoft Edge WebView2 Runtime. On a Windows installation without it, install the [Evergreen Runtime](https://developer.microsoft.com/microsoft-edge/webview2/) first. The cabinet models, artwork and editor interface are bundled in the EXE.

Settings opens on the right. Choose DrumMania or GuitarFreaks. Each screen has a clickable label showing **Enabled** or **Disabled** in the current draft. Lines track the screens as you rotate the cabinet. Click a screen or its label to zoom in and open that output's settings. Disabled outputs can be selected too.

Use the arrows beside the output name to move between screens. Click **Settings** or press **Esc** to return to the overview. Keyboard focus returns to the output's label. Use **Tab** and **Enter** to select another screen, or focus the cabinet and use the arrow keys to rotate it. The four labels also work when 3D rendering is unavailable. The editor remembers your cabinet and language choices (English, 简体中文 or 繁體中文).

**Start Game** always loads the DLL. Select the outputs you want on the cabinet. Studio automatically chooses the layout and shows the resulting command in **Launch Options**. To play without GD Arena Fix, use a separate script that omits its hook.

**Displays** lists the connected monitors. Click **Identify Displays** to see their names on the physical screens, or **Refresh Displays** after connecting a monitor. Changing the cabinet model switches the preview for the same INI.

Each output has its own enablement, monitor, presentation mode, image fit and geometry. Two zero dimensions mean full monitor. Exclusive fullscreen requires zero offsets and its own monitor. Side screens have independent Live2D switches. Disabled outputs appear grey in the custom layout preview.

New configurations use 120 Hz game rendering with interpolated movement and smooth notes. Studio preserves existing timing choices.

Select the center monitor to see **Game rendering** above the output routing controls. Game refresh offers **60, 90, 120, 144, 160, 240 and 360 Hz**. The **Output refresh rate** list shows the progressive fullscreen rates Direct3D reports for the selected monitor and output size. Changing the game's internal render size has no effect on this list. **Use desktop refresh rate** stores `0` and follows the current desktop rate. Borderless presentation always follows the desktop.

If the saved rate is unsupported, Studio keeps it visible until you choose a replacement. If it cannot read the monitor's modes, Studio shows the preset rates with a warning. Use **Refresh Displays** after changing monitors.

Studio automatically saves valid edits 650 ms after the last change. Typing and dragging keep their focus. **Ctrl+Z** and **Ctrl+Y** undo and redo edits even after autosave. **Save** (**Ctrl+S**) writes immediately. **Reload File** restores the version on disk. Invalid edits stay in the editor. Closing the window attempts to save pending edits and prompts if it cannot save. Restart the game to apply changes.

### Backgrounds

In **Settings → Backgrounds**, browse for a file or paste its full path.
Choose **All charts** for the shared gameplay background. Select a difficulty
in the same dropdown to give it its own file. A dot marks each configured
entry. The curved arrow clears just that entry. Clearing a difficulty restores
the shared file. Clearing **All charts** keeps any difficulty overrides.
For two guitar players sharing one screen, P1 chooses the background. A solo
P2 uses P2's chart. Restart the game after editing.

Studio reads the selected video stream's metadata in the background. For
AV1 and H.264 High 10, High 4:2:2 or High 4:4:4, it suggests converting a
copy to 8-bit H.264 MP4 with 4:2:0 color. Studio uses the codec and
profile to decide whether to show the hint. The hint leaves the file,
saved path and launch controls unchanged. If Windows
cannot identify the stream or profile, the hint stays hidden. A missing
hint does not guarantee playback on a specific machine.

```ini
[backgrounds]
SongSelect=D:\Backgrounds\library.jpg
Gameplay=D:\Backgrounds\stage.mp4
GameplayBasic=
GameplayAdvanced=
GameplayExtreme=D:\Backgrounds\extreme.mp4
GameplayMaster=
GameplayRookieBasic=
GameplayRookieAdvanced=
ScoreResult=D:\Backgrounds\results.png
```

Without an override or shared file the game uses its own artwork. Files stay in place. If a file becomes
unavailable or Windows cannot decode it, the game keeps its own background
and the plugin logs the failure. The game still draws its own notes, lanes,
menus and score graphics. The preview in Characters uses its sample scene.

- **Images** support JPEG, PNG, BMP, TIFF, GIF (first frame) and WebP through
  Windows Imaging Component.
- **Videos** use Windows Media Foundation and require GPU decoding to NV12
  surfaces and D3D11 video processing. MP4, M4V, MOV, WMV, AVI, MKV and WebM
  are containers. Compatibility depends on the codec, installed Windows
  components and GPU. For best compatibility use progressive 8-bit H.264
  with 4:2:0 color in MP4. Videos loop silently from scene entry. If the
  GPU path fails, the game keeps its own artwork. There is no CPU fallback.
- **Framing** uses a centered 16:9 crop at up to 1920 × 1080. For smooth
  playback try a 720p or 1080p H.264 MP4 at 30 fps. The game continues
  processing its own movie while the plugin decodes the replacement.

### Note skins and hit effects

In **Appearance**, select GuitarFreaks or DrumMania and choose **Gameplay**
to preview changes. **Note skins** sets the artwork for individual lanes.
**Hit effect** sets the flash at the judgement line for the selected
instrument. Both guitar players share the GuitarFreaks file.

Choose a static image, animated WebP or GIF. Clear the field to restore
the game's artwork. Restart the game after saving. For an animated effect,
the game controls when the flash starts and ends. The patch samples the
animation according to the current stage of that flash.

The INI keys are `GuitarHitEffect` and `DrumHitEffect` under `[notes]`.
Each accepts a full file path. Both default to empty.

### Start Game

Choose **GuitarFreaks** or **DrumMania** in the toolbar. **Launch Options**
shows whether the game uses **Single screen** or **Custom outputs**. Click the green
**Start Game** button at the upper left. With pending changes, **Save & Start** validates and saves the draft
first. **Save** by itself only writes the configuration. The editor keeps its
window state when Spice starts. Closing the editor leaves the game running.

The launcher expects `contents/modules/gd-arena-fix.ini`, runs
`contents/spice64.exe` directly from `contents`, and checks for the selected
files before starting. All three XML paths are relative to `contents/prop`.

| Cabinet | EA3 (`-e`) | Application (`-a`) | AVS (`-v`) |
| --- | --- | --- | --- |
| GuitarFreaks | ea3-config-gf.xml | app-config-jc.xml | avs-config-jc.xml |
| DrumMania | ea3-config-dm.xml | app-config-jd.xml | avs-config-jd.xml |

| Settings | Output behavior | Flags for a manual launch |
| --- | --- | --- |
| Extra screens, custom Main settings or Main off | GD Arena Fix places the enabled outputs | `-gdalayout 4 -k gd-arena-fix.dll` |
| Only Main, default placement | Single Spice window with touch overlay | `-gdalayout 1 -k gd-arena-fix.dll` |

Default placement means the primary monitor, exclusive mode, desktop refresh, zero size and offsets, and contain fit. The render resolution and game timing are independent. Studio sets the DLL's Enabled and CustomRouting values on save or launch. Older INIs with no output assignments start with Main enabled.

### Display checks before launch

**Start Game** and **Save & Start** scan the connected displays again before starting Spice2x. Studio checks each enabled custom exclusive output using the same Direct3D 9Ex mode list as the DLL. You can save a layout for another computer without launching it.

- An unsupported mode stops the launch. Studio tries to keep the selected resolution, then offers the monitor's desktop mode if needed. **Save changes and launch** applies the listed corrections and checks again. **Edit settings** returns to the affected screen.
- If game timing exceeds the refresh of the output that controls frame pacing, Studio offers to lower it when the rate is at least 60 Hz. A slower secondary screen does not limit Main.
- A disconnected display or an incomplete mode scan triggers a warning. **Launch anyway** accepts warnings for that launch. A layout with no connected active output or a shared exclusive monitor must be corrected first.

Manual batch launches skip these checks. The DLL still verifies exclusive fullscreen at startup and retries Main at the desktop mode if the requested mode fails.

### Launch options

**Launch Options** shows the base command. The launcher passes
`-cmdoverride` so the supplied options take priority over conflicting
SpiceCfg values. SpiceCfg still supplies other settings and can contribute
additional DLL hooks. Remove redundant hooks there. If you use a script
instead, use the same XML flags, layout, hook and priority option.

**Extra flags** appends a single line of arguments, such as
`-k "extra hook.dll"`. Use **Done** to return to Settings. Valid changes save automatically in `[launcher] ExtraFlags`. Leave this blank for a
clean command. Keep credentials out of this field because the INI stores
plain text. Existing batch files are never read or executed.
Shell variables, redirection and command chaining are not expanded. The
launcher rejects duplicate XML, layout, priority and GD Arena Fix hook
options. Spice handles other options.

### Auto-start

Under **Settings → Auto-start**, two independent switches support unattended boot:

- **Start Display Studio with Windows** registers or removes the current `gd-arena.exe` path in `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` (the same per-user startup entry Windows Task Manager shows under Startup Apps). It is machine-local and is not saved in the INI.
- **Automatically start game on launch** (`[launcher] AutoStartGame=1`) opens a 5-second countdown dialog when `gd-arena.exe` starts, then runs the same **Start Game** check and launch sequence for the selected cabinet. Click **Cancel** (or press **Esc**) to stay in the editor, or **Launch Now** to start immediately.

Enable both options to start Display Studio and launch the game automatically after signing in to Windows.

### Patches

Open **Patches** beside **Settings**. All switches default to off.
Changes apply on the next game launch.

- **Fast startup** processes ready resources together, skips separate jacket
  archive preloading and caches font glyphs. On standalone cabinets the
  session wait can overlap device checks and local loading. Turning the
  switch off restores the original startup sequence on the next launch.
  See [how Fast startup works](startup-profile.md).
- **Fast login** skips the waits for card information, successful PIN or
  registration feedback, the player board, first-play and payment notices,
  and the final caution. It also unlocks plan input sooner. Brief flashes
  can occur as the game opens and closes the original panels.
  Card reading, PIN entry, agreements, plan confirmation, service replies
  and error messages still run. Turn it off to read the card information
  or player board during login. Restart the game to apply the change.
- **Enable keyboard navigation** adds single-screen keyboard and instrument controls.
  Customize the shortcuts under **Key Bindings**.
- **Hand Sync (GuitarFreaks)** lets you finish fretting up to 100 ms after a
  pick on guitar or bass. Set the grace window in milliseconds. The game
  grades the note when the frets match, so a late match can show SLOW.
  Open notes keep their original behavior. See [Hand Sync](hand-sync.md)
  for timing, optional INI settings and compatibility.
- **Two-player GuitarFreaks** requires **Enable keyboard navigation**. Scan the first card and press Purple + Pick or Start on the guitar for that side. Scan the second card on the same reader to join on the other side. See [two-player setup](guitar-two-player.md).
- **Keep Live2D on results** keeps the main results character visible when
  the left output is disabled. You can also change this switch in the **Left**
  panel while that output is off. Both controls save `ForceResultLive2D` under
  `[outputs]`. An enabled left output uses **Render Live2D characters** instead.
  Spice2x single-window mode already retains the character.
- **Autoplay** plays all active charts in GuitarFreaks and DrumMania. The launch
  button shows **Start Autoplay** while this option is enabled. Use guests or
  disposable cards on a local server for offline tests. The game can still save
  results. Turn autoplay off and restart before playing with a regular profile.

The INI switch for built-in autoplay is `AutoPlay=1`. If Spice2x already applies
the matching M32 AUTOPLAY patch at startup, leave this switch off. Arena Fix
detects that patch and handles Wailing timing above 60 Hz. Disable the external
patch in Spice2x to return to manual play. The launcher displays the INI setting.
Check `gd-arena-fix.log` for the active autoplay source.

Autoplay was backported from [Skyline's original commit](https://github.com/JamesLewisLiu/gd-arena-fix/commit/2187a8ad7b05e908927e65457f1cded326f351db).

### Key bindings

Open **Key Bindings**. The navigation status button takes you to the switch in **Patches**.
Select a key button and press one key or hold two keys together. Release
to record. Esc cancels, × clears an action, and **Restore default keys**
resets all 10 assignments. The tab uses the same Save and reload controls
as the output settings. Save and restart the game to apply changes.

The editor identifies duplicate bindings and single keys that would also
trigger as part of a chord. Keep the assignments separate from external
Spice and instrument bindings. See the [keyboard guide](keyboard-navigation.md)
for the supported keys and in-game controls.

### Characters (experimental)

In **Characters**, choose **Browse…** or enter the full path for Rio,
Kyoka or Gen. Keep each model's dependencies under its own folder.
Save and restart the game. **Restore** clears one assignment, and leaving
all three blank disables character replacement. The game files stay intact.
The assignments are stored in `[characters]` in the INI.

Select **Rio**, **Kyoka** or **Gen** above the result preview. Drag in the
character area on the left to move the model. Scroll to resize, or hold
Shift while scrolling for 1% steps. Sliders and numeric fields give the
same controls. **Show rank** hides or shows the foreground badge in the
preview only. **Reset placement** restores the selected slot's size and
position without clearing its file.

Size ranges from 25% to 300% of the initial framing. X and Y range from
−100% to 100% of the character viewport. Positive values move right and
down. For example, `RioScale=125`, `RioX=0` and `RioY=-10` enlarge Rio and
move her up by a tenth of the viewport. These adjustments apply after
automatic framing in every scene that draws that replacement.

The editor renders a still pose locally. The sample result, camera and
badge approximate the in-game layout. Actual motion, masks, effects and
camera movement can change the visible bounds. The editor reads the
replacement files only. Empty slots keep the original game model and
show an empty preview. Save and restart to apply changes in the game.

**Auto Fit Live2D replacements** is on by default (`AutoFit=1`). It moves
off-screen models into view and shrinks oversized models proportionally,
leaving a small margin. The fit uses the first visible pose and stays
fixed during animation. Large props can affect framing, and later poses
can still extend beyond the margin. Turn it off for native framing.
Original characters and PMX models are unaffected.

- Live2D takes a Cubism 3 manifest (`.model3.json`), a compatible MOC3,
  PNG textures and optional physics. The game supplies motion cues.
  Animation depends on which parameters the model shares with the game.
- MMD takes a PMX 2.0 or 2.1 mesh and diffuse textures. It shows the
  rest pose with a gentle sway. VMD, bones, physics and MME effects are
  unsupported. Textures require the system D3DX9_43 runtime.

The loader accepts texture dimensions up to 8192 pixels and halves both
dimensions when either exceeds 4096. Each character has a combined budget
of 16,777,216 base texture pixels after scaling (64 MiB in RGBA8).
Mipmaps, rendering surfaces and temporary decoding buffers cost extra.
If validation fails, the game keeps the original character. Check
`Characters` entries in `gd-arena-fix.log` for details.

For a memory trace, run the following from the source tree during a session.
It records one sample per second for up to five minutes, stopping when the
process exits. It leaves the game and graphics settings unchanged.

```powershell
powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File .\tools\watch-gpu.ps1 -ProcessId (Get-Process spice64).Id
```

Compare repeated visits to the same scene with and without replacements.
The CSV records Windows adapter and process counters separately in bytes.
Shared allocations can appear under multiple processes. A blank process
counter means Windows supplied no sample for that adapter.

### Gameplay performance

To investigate stutter, go to **Settings → Gameplay performance** and click **Record Next Song**. Launch the game and play for at least 20 seconds. Click **View Report** beside the latest recording. Use **Worst** to inspect the longest interval, then expand **Compare phase times** to see where the render thread spent extra time. The launcher analyzes the CSV locally. **Show in Folder** selects the file for sharing or [offline analysis](frame-profiling.md).

### Display diagnostics

After playing, open **Settings → Display diagnostics**. The report shows the latest logged presentation interval, the saved INI, the configured destination and mode for each enabled output, current Windows display modes, and the NVIDIA frame limit and vertical sync policy for `spice64.exe`. It uses the active global NVIDIA profile if the driver has no application profile. Missing readings appear as unavailable.

The editor reads `gd-arena-fix.log` beside the plugin INI. Save a copy before restarting the game. The first log entry of each launch replaces the previous session. It finds the newest `log.txt`, `spice2x.log`, or `spice.log` there or in the parent game directory when the INI is under `modules`. **Choose spice2x log** opens a log from another location. The report distinguishes the launcher’s requested refresh and D3D9 display mode from the plugin’s callback rate and frames ready. A missing, incomplete, or older plugin log can still yield a timing sample if spice2x captured one for that launch. A sample taken during startup or pause can be slower than gameplay. The estimated ready-frame rate is the callback rate multiplied by the fraction of callbacks with output ready. With multiple routed screens, a callback counts once if any output presented. Individual monitors’ delivered FPS and input latency are outside this measurement. The report compares the sample with the refresh requested during that run when available, and labels comparisons against the saved configuration when the log omits the request.

The spice2x section lists recognized display and plugin options from the last launch. When the command line and SpiceCfg specify different values, it shows the winner recorded by the launcher. Findings cover Arena layout, exclusive output, refresh, buffering, and flags that disable the F12 overlay. A missing launch header is reported as unavailable.

**Copy report** copies the displayed findings, including the local log paths, for a support request. Unrelated arguments, server addresses, and hook DLL paths are omitted. The check reads logs and driver settings locally and does not change them.

The editor preserves comments, unknown settings and compatible encodings. Save and autosave replace the INI atomically without creating backup files. External edits block saving until you reload. See [Development](development.md) for verification.
