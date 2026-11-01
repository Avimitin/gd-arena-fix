# Physical output routing

The mod can present the game's four logical outputs as independent windows:

| Role | Native logical content | Notes |
| --- | --- | --- |
| `main` | CENTER, main render resolution from `[display]` | Existing main rendering, timing and diagnostics are unchanged |
| `left` | LEFT, 1080x1920 portrait | Side content and characters; characters can be turned off for this side only |
| `right` | RIGHT, 1080x1920 portrait | Same as left, controlled independently |
| `touch` | SMALL, 800x1280 portrait | The only routed window that accepts selection mouse/touch input |

Routing is **restart-applied**. The packaged configuration and the editor's
new-configuration seed start from a *main-only* routed layout: `[outputs]
Enabled=1`, `[output.main]` on `primary` with the full monitor extent and
`Fit=contain`, and `[output.left]`, `[output.right]`, `[output.touch]` off (their
rectangles are already seeded so enabling one works immediately). The `[display]`
block keeps the game's own rendering values (3840x2160, 60 Hz,
`AnimationTiming=0`, `NoteSmoothing=0`, `Diagnostics=0`, both legacy side
disables `0`).

That layout is machine specific and is not part of the game defaults. The
game's own values are the rendering ones above; the main render size is
independent of where a route presents, so the default main output on the primary
display scales the 4K image to that monitor. Lower `[display]` resolutions stay
available to reduce GPU work.

Legacy presentation remains the runtime fallback for existing files: an INI with
no `[outputs]` section at all is never migrated, and absent `outputs.Enabled`
still means the game presents through its own windows with every `[display]`
setting unchanged. Writing `[outputs] Enabled=0` in a new file does the same and
is the documented escape if a machine cannot present routed outputs.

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

Presentation uses dedicated borderless windows owned by the mod and real
additional swapchains created on the **native** D3D9Ex device obtained from a
native source surface. Sources are copied with the same-device `StretchRect` and
the destination is flipped once per enabled route. The native source windows are
hidden; routed mode never calls the game's present-all, and the legacy main
`compose()` step is skipped.

## Configuration

The packaged file (and the editor's new-configuration seed) is main-only:

```ini
[display]
Width=3840
Height=2160
Refresh=60
AnimationTiming=0
Diagnostics=0
NoteSmoothing=0
; Legacy presentation only: ignored while output routing is on.
DisableLive2D=0
DisableSideCompositing=0

[outputs]
Enabled=1
; disable | primary
MissingMonitor=disable

[output.main]
Enabled=1
Monitor=primary
X=0
Y=0
; Width=0 with Height=0 means the whole monitor extent.
Width=0
Height=0
Fit=contain

; The three routes below are seeded but off: set Enabled=1 to use one.
[output.left]
Enabled=0
Monitor=primary
X=0
Y=0
Width=0
Height=0
Fit=contain
RenderLive2D=1

[output.right]
Enabled=0
Monitor=primary
X=0
Y=0
Width=0
Height=0
Fit=contain
RenderLive2D=1

[output.touch]
Enabled=0
Monitor=primary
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

The same seven keys (`Enabled`, `Monitor`, `X`, `Y`, `Width`, `Height`, `Fit`)
exist in `[output.left]`, `[output.right]` and `[output.touch]`; the two side
sections additionally accept `RenderLive2D`. Comments must be on their own line:
the Windows profile API keeps anything after a value, so an inline `; comment`
would become part of the value and be rejected.

### Configuration GUI

`gd-arena-config.exe` provides a native Windows editor for these sections,
monitor selection, identify overlays and rendering settings, using separate
Main, Left, Right, Touch and General tabs. It preserves comments and
unknown settings, backs up changed files, validates strictly and never
starts the game. Creating a new configuration seeds the main-only layout above;
opening an existing file never adds or migrates keys. See
[config-gui.md](config-gui.md).

| Key | Meaning |
| --- | --- |
| `outputs.Enabled` | Strict `0`/`1`. The packaged file ships `1` (main output only). A file with no `[outputs]` section, or `0`, keeps legacy presentation. |
| `outputs.MissingMonitor` | `disable` (default) keeps a route off when its monitor is missing; `primary` resolves it to the primary display and logs that fallback. |
| `Enabled` | Strict `0`/`1`. While `0` the rest of the section is inert. |
| `Monitor` | `primary`, an exact Windows device name (`\\.\DISPLAY2`), or a display interface path (`\\?\DISPLAY#...`). Required for an enabled route. |
| `X`, `Y` | Signed monitor-relative physical pixels. Negative values are allowed. |
| `Width`, `Height` | Destination size in physical pixels, or both `0` for the full monitor extent. A half-zero pair is rejected. |
| `Fit` | `contain` (default, preserves aspect and adds black bars) or `stretch`. |
| `RenderLive2D` | `[output.left]`/`[output.right]` only. Strict `0`/`1`, absent means `1`. `0` skips that side's Live2D character draw while the route keeps presenting everything else. Inert while the route is `Enabled=0`. |

Routing applies the *destination* geometry only. `[display] Width/Height` keep
their meaning as the **main source render resolution**, and `Refresh` keeps its
timing meaning. The desktop refresh rate governs scanout because routed mode
uses windowed presentation.

### Environment overrides

Overrides take precedence per key and use `GDMOD_<Section>_<Key>`:

```
GDMOD_Outputs_Enabled=1
GDMOD_Outputs_MissingMonitor=primary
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

Unknown keys are ignored. In legacy mode (`outputs.Enabled=0`, or no `[outputs]`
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
- Several routes may share one monitor with independent rectangles.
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
- Destination creation happens only after the game's source-acquisition
  function returns; destinations are released before any re-acquisition and
  before `ResetEx`. A failed reset leaves routing suspended and it rebuilds on
  the next successful acquisition.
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
  bridge, so the hidden native output windows (and any synthetic input spice2x
  forwards to them) can no longer write the shared selection state. Keyboard,
  activation, close and lifecycle messages still pass through, and a rejected
  `WM_TOUCH` handle is closed exactly once.
- Touch-promoted mouse messages are dropped per message using the documented
  promotion signature *and* its touch bit, so a real mouse gesture after a touch
  is never swallowed and pen promotion is not mistaken for touch.
- Capture loss, focus loss, `WM_CANCELMODE`, window destruction and route
  teardown all release a held contact.
- `WM_TOUCH` handles are closed exactly once, including rejected messages.
- Keyboard, Alt+F4 and close requests are forwarded to the game window; the
  cadence output window is focusable and the others never activate.
- Display changes mark the routing geometry dirty and re-resolve on the device
  thread; a periodic inventory scan (every two seconds) also notices a
  reconnection when routing started with no destination window at all. A route
  whose monitor disappeared is dropped rather than migrated silently.
  Configuration changes still require a restart.

## Side content and characters

`DisableLive2D` and `DisableSideCompositing` from `[display]` are **legacy-mode
only**. In routed mode they are ignored (the log says so) and two per-route keys
decide instead: the side route itself `Enabled=0`, and `RenderLive2D=0` on an
enabled side route.

- A side that is configured off skips its own compositing copies (its edge
  blit and its 645x1126 tile) and its own Live2D character draw. The other side,
  the centre screen and the touch panel keep their original behaviour.
- `RenderLive2D=0` on an enabled side skips only that side's Live2D character
  draw; its compositing, the other side, the main screen and the touch panel are
  untouched.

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
`RenderLive2D` only decides whether that side draws one at all. Legacy mode keeps
both `[display]` settings exactly as before.

## Overlays and screenshots

spice2x's own overlay/screenshot path is tied to its wrapped swapchains. Routed
destination chains are created on the native device and presented directly, so
spice2x does not see them: routed frames may be missing from spice2x capture or
overlay composition. The mod's own `Diagnostics=1` capture (Ctrl+Shift+F8, which
requires the game process to be focused) still saves the main canvas beside the
DLL.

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

- The packaged file ships routing **on** (main output only). If routed
  presentation cannot start on a machine (unsupported device or windowed path,
  or role-table validation failing), the mod fails closed: it keeps the source
  windows hidden, logs the reason and presents nothing instead of silently
  reverting to native windows. Setting `[outputs] Enabled=0` in `gd-arena-fix.ini`
  returns to the game's own presentation with every `[display]` setting
  unchanged.
- Routed mode requires a windowed game device; the mod forces windowed
  presentation at device creation/reset when routing is enabled. Exclusive
  fullscreen is not used.
- Four logical outputs require the game itself to expose four native output
  records: the published role table must contain all four roles as unique
  in-range slots. It is validated after every acquisition and after every
  output-initialisation rebuild; if a role is missing or duplicated the mod keeps
  the source windows hidden, logs the reason, paces the frame and presents
  nothing, instead of showing a wrong-role image or silently reverting to native
  windows.
- Destination chains are created on the device that owns the source surfaces.
  Presenting to another GPU relies on the D3D9 driver's windowed
  cross-adapter behaviour and may fail per route; failures are logged with the
  role and HRESULT and never count as displayed.
- Several routes on one monitor are separate windows; overlapping rectangles are
  honoured as configured.
- **Not yet validated on hardware:** four physical displays, a real touch panel,
  mixed refresh/DPI, cross-GPU output and in-game menus/gameplay/Live2D with
  routing enabled. Synthetic inventories, real D3D readback and the binary
  fixtures cannot establish those. The per-side Live2D gate itself is proven
  statically (static character table, screen table and one draw callback per
  screen) and byte-verified against the supported image, but the visual result
  of one side drawing a character while the other does not has not been
  observed on hardware.
