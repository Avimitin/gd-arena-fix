# Physical output routing

The mod can present the game's four logical outputs independently, using either
borderless windows or exclusive fullscreen on selected monitors:

| Role | Native logical content | Notes |
| --- | --- | --- |
| `main` | CENTER, main render resolution from `[display]` | Existing main rendering, timing and diagnostics are unchanged |
| `left` | LEFT, 1080x1920 portrait | Side content and characters; characters can be turned off for this side only |
| `right` | RIGHT, 1080x1920 portrait | Same as left, controlled independently |
| `touch` | SMALL, 800x1280 portrait | The only routed window that accepts selection mouse/touch input |

Routing is **restart-applied**. The packaged configuration and the editor's
new-configuration seed start from a *main-only* Spice2x layout: `[outputs]
Enabled=1`, `[output.main]` on `primary` in exclusive fullscreen at the monitor's
current size and refresh, with `Fit=contain`. All four routes are seeded with
`Mode=exclusive`; left, right and touch start off. Choose a separate monitor
before enabling an additional output. The `[display]`
block uses the plugin rendering defaults (3840x2160, 120 Hz,
`AnimationTiming=2`, `NoteSmoothing=1`, `Diagnostics=0`, both legacy side
disables `0`).

That layout is machine specific and is not part of the game defaults. The
main render size is
independent of where a route presents, so the default main output on the primary
display scales the 4K image to that monitor. Lower `[display]` resolutions stay
available to reduce GPU work.

Display Studio always enables the plugin and derives its routing mode. For manual launches the master plugin switch is `[outputs] Enabled`. If it is absent or zero, the
DLL restores its bootstrap imports and skips display, rendering and timing changes.
With the plugin enabled, `CustomRouting=1` uses saved assignments and `CustomRouting=0` lets Spice2x manage output while retaining game rendering and timing settings. Use `-gdalayout 1` for the Spice2x single-monitor touch overlay. Older configurations default to custom routing. Restart the game after saving.

### Exclusive fullscreen with spice2x

Use `-gdalayout 4 -k gd-arena-fix.dll` in the existing launch command. Leave
spice2x's Windowed Mode (`-w`) and Force Single Adapter options off. In the
editor, choose **Exclusive fullscreen** and a distinct monitor for each enabled
output. For three monitors, one example is Main, Left and Right with Touch off.
The four-window setting gives the game all four logical sources independently
of which monitors the DLL uses. Check the effective layout in spice2x's log for
`arena model: four-window mode`. [Upstream layout selection](https://github.com/spice2x/spice2x.github.io/blob/c371a45b91a6163567a9c313778965c0d1b9173a/src/spice2x/games/gitadora/gitadora.cpp#L319-L373)

#### How many monitors do I need?

Each enabled exclusive fullscreen output needs its own monitor. You can choose
any combination of Main, Left, Right and Touch. The table assumes each chosen
monitor supports the requested display mode.

| Connected monitors | 1 output enabled | 2 outputs enabled | 3 outputs enabled | 4 outputs enabled |
| --- | --- | --- | --- | --- |
| 1 | 1 shown | Need 1 more monitor | Need 2 more monitors | Need 3 more monitors |
| 2 | 1 shown, 1 monitor free | 2 shown | Need 1 more monitor | Need 2 more monitors |
| 3 | 1 shown, 2 monitors free | 2 shown, 1 monitor free | 3 shown | Need 1 more monitor |
| 4 | 1 shown, 3 monitors free | 2 shown, 2 monitors free | 3 shown, 1 monitor free | 4 shown |

“Need more” means the full selection cannot display simultaneously in exclusive
fullscreen. The editor rejects assigning two outputs to the same monitor when
either requests exclusive fullscreen. If a manual configuration creates that
conflict, all outputs assigned to the contested monitor stay off. Outputs with
their own valid assignments can still display. With the default missing-monitor
policy, an output assigned to a disconnected monitor stays off.

To show multiple outputs on one monitor, set every output sharing that monitor
to **Borderless window** and give each its own rectangle. Outputs on other
monitors can still use exclusive fullscreen.

For a latency comparison, start with only Main enabled on a physical 120 Hz
monitor. Set Main to exclusive fullscreen at 120 Hz and set the game refresh
to 120 Hz. The router presents Main through its own fullscreen device on the
game's CENTER window when available. In `gd-arena-fix.log`, match the Main monitor to the
`Exclusive output` line and check for `@ 120 Hz Windowed=0 transfer=shared GPU texture`.
The CPU readback/upload fallback adds a copy through system memory. Even the
shared-texture path copies and synchronizes each frame, so measure input-to-display
latency in play. Repeat the same scene after adding Left and Right to measure
the additional output cost. Check for one verified exclusive output per enabled
monitor.

## How it works (verified seams)

The game already contains a native `-WINDOW` option that rebuilds its display
records from four presets instead of from the attached monitors. In routed mode
the mod answers that one option query from the two verified call sites only (the
topology branch and the window-style branch), using a narrowly guarded import
shim; all other queries and callers are forwarded untouched. Roles are then read
from the game's own role table (`role -> device slot`, stride-56 presentation
records, render-target wrapper + native surface), never from window titles,
dimensions or monitor counts, because spice2x can supply fake swapchains even in
windowed mode.

The router looks up each window by role and device slot. It reuses the game's
window if it can position the client area exactly on the rendering thread.
The game keeps its message loop and window lifetime. The router restores
window styles and placement after releasing the display devices. Disabled
roles stay hidden. If a window is missing, shared, incompatible or rejected
by Direct3D, the router tries a dedicated window with the same display mode.
Check `First routed main present` in the DLL log for `owner=game` or
`owner=plugin` and the actual presentation mode.

Borderless presentation uses additional swapchains on the **native** D3D9Ex
device obtained from a source surface. Exclusive presentation creates a separate
native D3D9Ex device for each selected monitor, using its implicit fullscreen
swapchain. It does not use an adapter group or reserve disabled outputs. The
game's rendering device stays windowed so all four logical sources remain available.
Routed mode never calls the game's present-all, and the legacy main `compose()`
step is skipped.

Exclusive devices share the same native factory and focus window. Images are
scaled into shared GPU textures with producer/consumer event fences. If the
destination cannot share an allocation (for example, another GPU), a CPU
readback/upload path is used and logged; this can substantially reduce frame
rate. An exclusive request is verified with `GetPresentParameters` and never
silently falls back to borderless.

## Configuration

The packaged file (and the editor's new-configuration seed) is main-only:

```ini
[display]
Width=3840
Height=2160
Refresh=120
AnimationTiming=2
Diagnostics=0
NoteSmoothing=1
; Legacy presentation only: ignored while output routing is on.
DisableLive2D=0
DisableSideCompositing=0

[outputs]
Enabled=1
CustomRouting=0
; disable | primary
MissingMonitor=disable

[output.main]
Enabled=1
Monitor=primary
Mode=exclusive
Refresh=0
X=0
Y=0
; Width=0 with Height=0 means the whole monitor extent.
Width=0
Height=0
Fit=contain

; Choose separate monitors before enabling the three routes below.
[output.left]
Enabled=0
Monitor=primary
Mode=exclusive
Refresh=0
X=0
Y=0
Width=0
Height=0
Fit=contain
RenderLive2D=1

[output.right]
Enabled=0
Monitor=primary
Mode=exclusive
Refresh=0
X=0
Y=0
Width=0
Height=0
Fit=contain
RenderLive2D=1

[output.touch]
Enabled=0
Monitor=primary
Mode=exclusive
Refresh=0
X=0
Y=0
Width=0
Height=0
Fit=contain
```

A pre-routing INI is not migrated: if the file has no `[outputs]` section,
routing stays off and the game keeps presenting through its own windows exactly
as before. `Enabled=0` written by hand has the same effect. The four route
sections are independent, so main-off, touch-only, one side only and all-off
are all valid configurations.

The same route keys (`Enabled`, `Monitor`, `Mode`, `Refresh`, `X`, `Y`, `Width`, `Height`, `Fit`)
exist in `[output.left]`, `[output.right]` and `[output.touch]`; the two side
sections additionally accept `RenderLive2D`. Comments must be on their own line:
the Windows profile API keeps anything after a value, so an inline `; comment`
would become part of the value and be rejected.

### Configuration GUI

Open `gd-arena.exe` beside `spice64.exe`. Select screens on the cabinet to set
their monitors, modes and geometry. Studio saves valid edits automatically.
**Launch Options** shows the selected layout. See [Configuration editor](config-gui.md).

| Key | Meaning |
| --- | --- |
| `outputs.Enabled` | Strict `0`/`1`. The packaged file ships `1` (main output only). A file with no `[outputs]` section, or `0`, disables the entire plugin. |
| `outputs.CustomRouting` | `1` (legacy fallback) assigns outputs through GD Arena Fix. `0` uses Spice2x presentation and ignores saved route settings. |
| `outputs.ForceResultLive2D` | `1` keeps the main results character when the left output is disabled. Defaults to `0`. Applies to custom routing only. |
| `outputs.MissingMonitor` | `disable` (default) keeps a route off when its monitor is missing; `primary` resolves it to the primary display and logs that fallback. |
| `Enabled` | Strict `0`/`1`. While `0` the rest of the section is inert. |
| `Mode` | `exclusive` in packaged and new configurations, or `borderless`. Existing files without this key retain borderless presentation. Exclusive creates a fullscreen device on the selected monitor only. |
| `Refresh` | Exclusive display refresh, `0..1000` Hz. `0` or absent uses the current desktop rate. The exact size/rate must be supported. Inert for borderless. Independent of `[display] Refresh`, which controls game timing. |
| `Monitor` | `primary`, an exact Windows device name (`\\.\DISPLAY2`), or a display interface path (`\\?\DISPLAY#...`). Required for an enabled route. |
| `X`, `Y` | Signed monitor-relative physical pixels. Negative values are allowed. |
| `Width`, `Height` | Destination size in physical pixels, or both `0` for the full monitor extent. A half-zero pair is rejected. |
| `Fit` | `contain` (default, preserves aspect and adds black bars) or `stretch`. |
| `RenderLive2D` | `[output.left]`/`[output.right]` only. Strict `0`/`1`, absent means `1`. `0` skips that side's Live2D character draw while the route keeps presenting everything else. Inert while the route is `Enabled=0`. |

`[display] Width/Height` keep their meaning as the **main source render
resolution**, and `[display] Refresh` keeps its timing meaning. Borderless routes
follow the desktop refresh. Exclusive routes select a supported progressive
display mode: route `Width/Height` choose its resolution (both `0` use the current
monitor size), and route `Refresh` chooses its physical refresh rate. `Fit` still
scales the logical image inside that fullscreen backbuffer. `X/Y` must be `0`
for exclusive routes.

### One, two, three or four exclusive outputs

Choose **Exclusive fullscreen** under Presentation in each output's settings,
select a different monitor for each enabled output, save, and restart the game.
Any subset is valid, including touch-only, main-off and all-off. Unselected
monitors are not claimed. For example, main plus touch:

```ini
[outputs]
Enabled=1
MissingMonitor=disable

[output.main]
Enabled=1
Monitor=\\.\DISPLAY1
Mode=exclusive
X=0
Y=0
Width=0
Height=0
Refresh=0
Fit=contain

[output.touch]
Enabled=1
Monitor=\\.\DISPLAY2
Mode=exclusive
X=0
Y=0
Width=0
Height=0
Refresh=0
Fit=contain

[output.left]
Enabled=0

[output.right]
Enabled=0
```

These monitor names are examples; use the editor to choose the actual displays.
To add a third or fourth output, enable a side and assign another monitor with
`Mode=exclusive`. The mapping is independent of connector type and enumeration
order. No HDMI/DP role convention is required.

An exclusive route cannot share its monitor with any other enabled route,
including a borderless route. The editor rejects such conflicts. If aliases,
cloning or a missing-monitor primary fallback create a conflict at runtime, all
conflicting routes stay off and the log explains why. If a custom Main mode
fails, the router retries exclusive fullscreen at that monitor's desktop size
and refresh rate. This leaves the INI and game timing unchanged. Other failed
routes stay off. If every resolved output fails to initialize, a dialog offers
to retry. Missing monitors and deliberate all-off layouts keep waiting for
display changes. Normal shutdown restores the previous desktop modes.

### Environment overrides

Overrides take precedence per key and use `GDMOD_<Section>_<Key>`:

```
GDMOD_Outputs_Enabled=1
GDMOD_Outputs_MissingMonitor=primary
GDMOD_Outputs_ForceResultLive2D=1
GDMOD_OutputMain_Enabled=1
GDMOD_OutputMain_Monitor=\\.\DISPLAY2
GDMOD_OutputMain_X=-100
GDMOD_OutputMain_Width=1280
GDMOD_OutputTouch_Fit=stretch
GDMOD_OutputLeft_RenderLive2D=0
```

Sections map to `Outputs`, `OutputMain`, `OutputLeft`, `OutputRight` and
`OutputTouch`.

### Validation policy

The parser rejects, with an explicit log line and a disabled mod (never a
working-looking default):

- missing or empty values for enabled routes, empty `MissingMonitor` or `Fit`;
- anything other than `0`/`1` for an enabled flag;
- truncated (`Disabled`-style) or unknown monitor selectors, malformed numbers,
  values outside `0..16384` for sizes or `-65536..65536` for offsets;
- half-zero size pairs and unrepresentable destination rectangles;
- duplicate keys in a section.

Unknown keys are ignored. With the plugin off (`outputs.Enabled=0`, or no `[outputs]`
section at all) no new-mode key is interpreted, so an old INI cannot break
because of a stale routing section.

The Windows profile API is case-insensitive and returns the **first** matching
section and the first occurrence of a key. The editor consolidates managed
duplicates to that runtime-effective value and keeps later duplicate sections as
comments, so a value the runtime ignored cannot become active after a save.

## Monitor identity and geometry

The inventory is enumerated at runtime (`EnumDisplayDevices` +
`EnumDisplaySettingsEx`): device name, display interface path, desktop
rectangle in physical pixels and the primary flag. `\\.\DISPLAYn` is stable
against enumeration-order changes but not against Windows renumbering; the
display interface path is the more durable identity when it is available.

- 1, 2, 3, 4 and 6 monitor inventories are supported; the number of monitors
  never decides how many outputs exist.
- Several borderless routes may share one monitor with independent rectangles.
- Cloned monitors share one desktop surface; the mod logs a warning rather than
  pretending two independent images exist.
- A missing monitor disables only that route unless `MissingMonitor=primary`.
- The whole route can be off: main-off, touch-only, asymmetric sides and
  deliberate all-off are valid configurations. All-off still hides the native
  output windows and keeps the frame paced.

## Presentation and pacing

- Exactly one route per frame is elected cadence master (preference main,
  touch, left, right) and is created/known as the only one interval-one chain;
  the others present immediately so one route's vsync cannot stall the rest.
- When no cadence present actually displayed a frame (all off, all missing, a
  failing destination, or `S_PRESENT_OCCLUDED`/`S_PRESENT_MODE_CHANGED`), the
  mod performs an explicit bounded wait above 60 Hz, because the engine's own
  frame sleep is patched out there. At 60 Hz the native wait is retained.
- The first frame with a published role table and source surfaces initializes
  the visible destinations. The router releases them before re-acquisition and
  `ResetEx`, and prepares them again when the sources become available.
- In routed mode the auxiliary `GetSwapChain(i)` answer is denied **only** for
  the verified acquisition caller, forcing the game's own
  `CreateAdditionalSwapChain` fallback per role. Unrelated callers are
  forwarded unchanged.

## Input

Only the routed `touch` window accepts selection input. Client points are
mapped through the same contain/stretch transform as presentation; points in the
letterbox bars are rejected, and a drag or release outside the content is
clamped instead of teleporting. The mapped logical point is injected through the
game's own verified input handler using a hidden fixed-size 800x1280 bridge
window, so the handler's client-fraction normalisation is exact for every
destination size.

- One contact drives the game at a time (the native handler keeps a single
  pointer state); a second contact can neither move nor release the first.
- The game's own input handler is gated while routing is active: selection
  messages (mouse, double-click, touch) are only accepted from the fixed-extent
  bridge. The router translates selection input on the visible Touch window
  into bridge coordinates and ignores it on other outputs. Keyboard,
  activation, close and lifecycle messages still pass through, and a rejected
  `WM_TOUCH` handle is closed exactly once.
- Touch-promoted mouse messages are dropped per message using the documented
  promotion signature *and* its touch bit, so a real mouse gesture after a touch
  is never swallowed and pen promotion is not mistaken for touch.
- Capture loss, focus loss, `WM_CANCELMODE`, window destruction and route
  teardown all release a held contact.
- `WM_TOUCH` handles are closed exactly once, including rejected messages.
- Game windows retain their keyboard and close handlers. Dedicated windows
  forward these messages to the game. The cadence output takes focus.
- Display changes mark the routing geometry dirty and re-resolve on the device
  thread; a periodic inventory scan (every two seconds) also notices a
  reconnection when routing started with no destination window at all. A route
  whose monitor disappeared is dropped rather than migrated silently.
  Configuration changes still require a restart.

## Side content and characters

The current DLL uses the side route's `Enabled` and `RenderLive2D` settings.
The INI retains `DisableLive2D` and `DisableSideCompositing` for older DLLs.

- A disabled side skips its edge blit, its 645x1126 tile and, by default,
  its character draw. The main results screen shares the left character.
  Enable **Patches → Keep Live2D on results** to retain that draw with the
  left output off. The left draw callback stays available throughout the game,
  so it can add rendering work. Both side outputs can stay disabled.
- `RenderLive2D=0` on an enabled side skips only that side's Live2D character
  draw. On the left this also hides the main results character, even if
  `ForceResultLive2D=1`. The saved override takes effect again when the
  left output is disabled.

The character gate is a real per-side draw gate, not a relabelled global switch.
The game's character-to-screen assignment is static data in `gdxg.dll`:
`saved_characters[0]` builds placements 1 and 3, which the shipped table assigns
to render group 1, and `saved_characters[1]` builds placements 2 and 5, which it
assigns to render group 2. The group index is the native screen index (0 main
3840x2160, 1 left 1080x1920, 2 right 1080x1920, 3 touch 800x1280, 4/5 the two
compose canvases), so group 1 is the left screen's Live2D draw and group 2 the
right one. Each group is drawn by exactly one callback, and the mod only makes
that callback return without drawing:

- model creation, the shared Cubism update, motion-completion callbacks and
  model cleanup keep running for both sides;
- the main screen (group 0), the touch panel (group 3) and the compose canvases
  (groups 4/5) are never gated;
- the mapping constants and the untouched callbacks are byte-verified at
  installation time, so a different game build fails closed instead of gating
  the wrong screen.

The game's own character preferences still choose *which* character is shown;
`RenderLive2D` decides whether that side draws one.

## Overlays and screenshots

On the routed Main screen, F12 toggles the spice2x FPS counter and F2 toggles
its operator panel with the default bindings. The same shortcuts work in
exclusive and borderless mode. Custom bindings follow the spice2x configuration.

The router runs the main wrapped swapchain's overlay pass on a fresh copy of
the game canvas before scaling it to the visible destination. It skips the
source swapchain's physical flip, so the selected destination still sets the
cadence. The DLL's own Ctrl+Shift+F8 capture saves the game canvas beside the
DLL when `Diagnostics=1` and the game has focus.

## DPI and physical pixels

Monitor rectangles, destination geometry and offsets are physical pixels. Owned
windows are created, measured, dispatched and destroyed inside a scoped
per-monitor-v2 thread DPI context (the previous context is restored
immediately), and the hidden 800x1280 input bridge is created and driven inside
that same context so the native handler's `GetClientRect` normalisation is exact
rather than virtualised. `WM_DPICHANGED` re-resolves the routed geometry instead
of accepting a scaled rectangle. The mod never changes the game's process-wide
awareness; a system without `SetThreadDpiAwarenessContext` falls back to the
process default. Mixed DPI hardware has not been validated.

## Known limits and pending validation

- The packaged file uses Spice2x for Main alone. For manual testing of the
  router on one screen use `CustomRouting=1` and `-gdalayout 4`. Setting
  `[outputs] Enabled=0` in `gd-arena-fix.ini`
  disables the entire plugin after restart.
- The game's rendering device remains windowed. Visible exclusive routes have their
  own native fullscreen devices. Configuration changes require a restart.
- Four logical outputs require the game itself to expose four native output
  records: the published role table must contain all four roles as unique
  in-range slots. The first present after startup or an output rebuild checks
  this mapping. An incomplete mapping suspends presentation until the game
  publishes valid records.
- Borderless chains use the source device and depend on driver cross-adapter
  windowed presentation when assigned to another GPU. Exclusive routes use GPU
  sharing when available and a slower CPU transfer otherwise. Failures are
  logged per route and never count as displayed.
- Overlapping borderless rectangles are honoured as configured. Exclusive routes
  require a separate monitor each.
- Exclusive hardware validation on this development host: one RTX 2070 SUPER
  output at 3840x2160/120 Hz, each of the four roles individually, actual
  `Windowed=FALSE`, pixel readback, synchronized subsequent frames, forced CPU
  transfer, factory-hook bypass, cadence/focus takeover after main failure,
  unsupported-mode rejection, all-off, source reset and desktop
  geometry restoration. Run `gd-routing-test --test-exclusive-d3d` explicitly to
  exercise 1 through the available number of physical displays (up to four).
  This test temporarily takes fullscreen ownership and is not in normal CTest.
- A real GuitarFreaks Delta boot using spice2x 2026-09-01, `-gdalayout 4` and
  windowed mode off presented Main, Left, Right and Touch in separate runs on
  one physical 3840x2160/120 Hz monitor. The log confirmed exclusive mode,
  shared GPU transfer, the selected source slot, and frames presented for each.
- **Exclusive validation still required:** simultaneous two/three/four physical
  monitors, physical cross-GPU transfer, Alt+Tab/reconnection on other drivers,
  and gameplay under spice2x. Synthetic tests cover all 16 enabled-role subsets
  and conflicts; they do not establish hardware compatibility or performance.
- **Not yet validated on hardware:** four physical displays, a real touch panel,
  mixed refresh/DPI, cross-GPU output and in-game menus/gameplay/Live2D with
  routing enabled. Synthetic inventories, real D3D readback and the binary
  fixtures cannot establish those. The per-side Live2D gate itself is proven
  statically (static character table, screen table and one draw callback per
  screen) and byte-verified against the supported image, but the visual result
  of one side drawing a character while the other does not has not been
  observed on hardware.
