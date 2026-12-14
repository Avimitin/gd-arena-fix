# Development

[Gameplay performance captures](frame-profiling.md) covers the opt-in launcher control, local trace viewer export, resource sampling and optional Windows stack recording.

See the [graphics performance audit](graphics-performance-audit.md) for 144 Hz frame pacing, the shared video transfer path and the opt-in D3D benchmark.

## Native configuration editor

The C++20 Win32 executable hosts the local cabinet UI in WebView2. CMake downloads the pinned WebView2 SDK at configure time and statically links its loader. The runtime is installed on the user's system. The resource build embeds the UI from `src/config_editor/ui`, its Three.js scene and textures, and license notices. The desktop executable reads monitors and uses `src/config_editor/model.cpp` for INI validation and safe writes.

The editor also builds against a pinned NVIDIA NVAPI SDK. Diagnostics query the driver settings database on a worker thread. The game DLL has no dependency on NVAPI. The native collector in `diagnose.cpp` returns readings to the editor. The UI’s `diagnostic-report.js` interprets those readings independently of the DOM, and both the dialog and clipboard use the resulting report. Settings controls emit edits to `app.js`, which owns the draft and native commands.

Run the `config-editor` CTest for file and model coverage. For the end-to-end desktop test, install Playwright Core in a build directory and run from PowerShell:

```powershell
npm install --prefix build/ui-tools playwright-core@1.55.0
$env:NODE_PATH = (Resolve-Path build/ui-tools/node_modules).Path
node tests/config_editor_ui.cjs
```

The test opens the desktop editor with a disposable WebView2 profile and INI. It exercises both a screen and a clickable output label, all three languages, save, reload, the absence of INI backups, recording requests and validation. Build `gd-config-editor-test` alongside the editor. The test copies it to a temporary game directory as a stand-in for Spice and checks the arguments received through **Save & Start**. To refresh the cabinet screenshots used in both READMEs, run `node tests/config_editor_ui.cjs build/release/dist/gd-arena.exe --screenshots`. See [Configuration editor](config-gui.md) for the user controls.

### Live2D framing investigation

The Delta build computes the bounds of a drawable in `0x1800C30B0`.
The underlying Cubism model is reached through the game model at offset
`0x10`, then the framework model at offset `0xA0`. The renderer uses
`0x180135B50` for the drawable count, `0x180135E90` for per-drawable
vertex counts and `0x180135ED0` for the XY vertex arrays. The geometry
is independent of the resolution of the PNG texture atlas.

The draw path at `0x1800B1510` multiplies the model matrix into the
incoming transform via `0x1800BD630` before handing it to the D3D9
renderer. The multiplication writes into the incoming matrix. Auto Fit
supplies a private copy of that matrix, reads the first visible geometry
using the renderer's dynamic visibility bit and drawable opacity, and
caches the correction per model instance. The bounds come from geometry
before clipping, so a visible mesh extending beyond a mask can influence
the fit. Recomputing every frame would turn pose changes into camera
movement. Tests cover framing math with synthetic meshes. Check full-body,
bust and asymmetrical models in the game before release.

### Cabinet navigation input

The P1 update at `0x180430310` publishes the current sample at
`0x1B04D50E8` and fresh presses 12 bytes later. The native confirm
predicate at `0x180441FD0` tests held Pink and a fresh combined pick.
Spice P1 Pick Up maps to bit `0x20` and Pick Down to `0x40`. For login,
read the cabinet instrument at `0x182823C40` (DrumMania is 0, GuitarFreaks is 1) initialized
by `0x1801F2170`. The gameplay mode at `0x1808F5540` remains zero during
card entry until the session setup at `0x1802ECF10` copies that value.
The navigation layer reads these samples without consuming the game
input. During custom login, the P fret (Purple, bit `0x10`) alone sends
Accept on a fresh press. On the play-plan screen this starts the hold.
Losing focus or changing prompts cancels it. Style, lane and tutorial
prompts retain the combined pick check.

DrumMania uses the fresh P1 press mask at `0x1B04D50F4` for each strike.
The nine readers in `dm_tutorial_inputs` use bits 0, 1, 5, 2, 3, 4, 6, 8
and 7 in lane order. The navigation layer samples these bits at present
and leaves the sound worker alone. Two separate right-cymbal hits within
600 ms confirm a play plan. A held bit cannot confirm it.

Song selection already recognizes the bass pedal. `0x1802FF800` encodes
the pedal press (`0x20`) as command input 1. `0x1802FF400` records it
and `0x1802FEF90` matches the pair in the table at `0x1808C2C40`.
`0x1803D9F40` consumes command 1 and calls `0x1802FE1A0` with action 8,
which sets the touch controller to state 10 (Settings). The plugin
adds no pointer event for either pedal hit.

### Character preview

The editor uses [Purism Core](https://github.com/SakuraMotion/PurismCore)
to evaluate the default pose of a Live2D MOC3. CMake fetches a pinned
archive and links it statically into the editor. Its MIT license is
embedded as `purism-license.txt`. The game DLL keeps its native Cubism
runtime. PMX geometry and framing are shared with the DLL.

The editor draws a transparent still on a worker thread. One pending
request replaces older pending requests, and WebView2 drops stale replies.
The game initializes the model matrix from the reciprocal canvas width
at `0x1800C2A10`. For each slot the preview uses placement 6 from the
table initialized at `0x1800120D0` and the projection in `0x1800AB1D0`.
The PMX rasterizer culls counterclockwise faces in screen coordinates
for single-sided materials, matching the D3D9 pass.

CSS applies percentages to the full 1080 × 1920 portrait surface.
Comparing the jacket corners and facial landmarks in a recording of Rio
gives an estimated 540 × 960 destination at (−10, −45) in the 1280 × 720
sample result. Clip after placement so the visible height does not change
the drag distance or zoom pivot. The score background and rank are
illustrative layers adapted from a supplied result screenshot.

## Build

Install Visual Studio 2022 with the x64 C++ tools, a Windows SDK, and Python
3.10 or newer. MinHook is vendored; no game files are needed to build.

From an **x64 Native Tools Command Prompt**, install the developer tools and run:

```bat
python -m pip install -r requirements-dev.txt
cmake --preset windows-release
cmake --build --preset windows-release
ctest --preset windows-release
```

The preset uses Ninja, C++20, a static MSVC runtime, and an optimized build with
debug symbols. `build.cmd` is a convenience wrapper that sets up the x64 compiler
environment and invokes the same CMake preset. For IDE or local overrides, use
an ignored `CMakeUserPresets.json`.

The release preset places the DLL and INI under `modules/` and the launcher at the root of `build/release/dist/`.
The packaging target writes its ZIP and checksum alongside them. Developer test
executables and their disposable INI live in `build/release/tests/`. Linker
symbols live in `build/release/symbols/`.

For a portable SDK installation, set these environment variables before
running `build.cmd`:

```text
GD_SDK_HEADERS=<Microsoft.Windows.SDK.CPP>/c/Include/<SDK version>
GD_SDK_LIBROOT=<Microsoft.Windows.SDK.CPP.x64>/c
GD_SDK_BIN=<Microsoft.Windows.SDK.CPP>/c/bin/<SDK version>/x64
```

`GD_SDK_BIN` supplies the resource compiler. `src/licenses.rc` embeds the
project license and the complete MinHook/HDE notices as `GD_LICENSE` and
`MINHOOK_LICENSE` RCDATA resources in the DLL.

## Formatting

The developer requirements pin clang-format so local and CI output agree.
Run `python tools/format.py` to format project C++ or add `--check` to check it
without changes. CMake exposes the same commands as `format` and `format-check`
targets. Vendored MinHook and assembly are excluded; include order is preserved.

## Packaging

With Python 3.10 or newer, run:

```powershell
cmake --build --preset windows-release --target dist-zip
```

Alternatively, run `python package.py` after building. For a different CMake
build tree, pass its distribution folder with `--dist-dir`. The binary ZIP contains the DLL, default INI and editor executable at its root.
Packaging always takes the INI from the source root,
so a developer's active `dist` settings cannot change the shipped defaults.
The packager checks embedded license text, archive integrity, the exact
binary file list, and the archived payload hashes.

GitHub provides source downloads automatically. `SHA256SUMS.txt` lists the
binary ZIP hash. The package version is set in `package.py`.

## Game build profiles

[`src/game_profile.h`](../src/game_profile.h) is the single source for game
addresses, instruction signatures, replacement bytes and native layout offsets.
Addresses use IDA's preferred virtual addresses; `at()` relocates them against
the selected profile's image base. At startup, the DLL identifies the linked game
build from its loaded PE header fields, section layout, CodeView GUID and age,
and AVS entry export addresses. It then verifies the instructions and data used
by its hooks. The stock file digest remains available to analysis tools that
need the original bytes. Run `gd-arena-fix-test.exe --verify-game-profile <dll-path>`
to test a patched copy against the runtime build checks.

For a new game build, verify the corresponding routines in IDA, add a named
`Profile` in that header, and register it in `supported`. Keep version checks out
of hook implementations. The common `layout` section describes the currently
supported native ABI; a changed object layout or calling convention requires
new verification, not just a replacement hash. Build support is not established
until instruction guards and the native image fixtures pass for that image.

The Python probes read the same literal profile definitions. Run
`py -3 tests/profile_data.py` to check that game addresses have not escaped into
other source or test files; this check also runs in CI. Direct3D/Win32 API slots
and generic x64 bridge instructions are independent of game build profiles.

See the [frame-dependency audit](frame-dependency-audit.md) for confirmed
coverage, remaining paths and the reproducible scanner.

## GitHub Actions

`.github/workflows/build.yml` runs only on tag pushes using `windows-2022`.
It checks formatting, builds with CMake, runs CTest, packages the binary ZIP,
and uploads it with the checksum as separate artifacts with 30-day retention.
After all checks pass, it publishes the binary ZIP to the pushed tag's GitHub
Release. The checksum is available among the workflow artifacts. Actions are
pinned to commits and use the built-in `GITHUB_TOKEN` with `contents: write`.

Before tagging, update `VERSION` in `package.py` and the startup log in
`src/entry.cpp` to match the release version. The workflow marks tags
containing `-beta` as GitHub prereleases so testers can download them
while the latest stable release stays available.

CI does not run the game or the Direct3D smoke test. Those checks require
the supported game image or a suitable graphics environment.

## Local checks

### Output routing

Routing has its own headless checks and one Direct3D fixture:

```powershell
.\build\release\tests\gd-routing-test.exe --test-parse     # strict INI/environment parsing
.\build\release\tests\gd-routing-test.exe --test-resolve   # monitors, geometry, pointer mapping
.\build\release\tests\gd-routing-test.exe --test-input     # tracker + production window path
.\build\release\tests\gd-routing-test.exe --test-routing-d3d
```

`--test-routing-d3d` needs a Direct3D 9Ex adapter. It builds four distinguishable
sources (three plain render targets shaped like spice2x fake-chain back buffers
and one real additional-swapchain back buffer), runs the production destination
creation/copy/present code, reads every destination back before the flip and
checks role colour, letterbox fill, main-off, all-off, device reset and failure
cleanup.

`--verify-image` also checks the routing seams against the supported game image:
the relocated `-WINDOW` return addresses and import slot, the fact that exactly
two instructions in `.text` reference the literal, the acquisition `GetSwapChain`
call site and device-object load, a relocated role table/record-vector fixture
(including malformed slots and bounds), and that a corrupted seam or a failing
registered hook rolls the whole installation transaction back.

On a fresh build, check the shipped 120 Hz Refresh default and supported
output sizes without starting the game:

```powershell
.\build\release\tests\gd-arena-fix-test.exe --check-config 120 0 0
.\build\release\tests\gd-arena-fix-test.exe --test-output-resolutions
```

The check-config arguments after the command are expected Refresh in Hz,
`DisableLive2D`, and `DisableSideCompositing`. The resolution check covers
1280x720, 1920x1080, 2560x1440, and 3840x2160, and rejects unsupported sizes.
Both use the same configuration validation as the DLL. The packaged INI uses 3840x2160 at 120 Hz with `AnimationTiming=2`, `NoteSmoothing=1` and both legacy side disables set to `0`. The two `GDMOD_Refresh=144` override tests cover a custom rate. `GDMOD_<field>`
environment variables override corresponding INI values; clear them when
checking file-only defaults.

Run the graphics checks on a machine with a Direct3D 9Ex adapter. Use one
invocation for each output size:

```powershell
.\build\release\tests\gd-arena-fix-test.exe
.\build\release\tests\gd-arena-fix-test.exe --rendering 1280 720 discard
.\build\release\tests\gd-arena-fix-test.exe --rendering 1920 1080 discard
.\build\release\tests\gd-arena-fix-test.exe --rendering 2560 1440 discard
.\build\release\tests\gd-arena-fix-test.exe --rendering 3840 2160 discard
```

These checks cover fractional timing, unsupported-image rejection, logical 4K
coordinates on the requested native canvas, projected and screen-space drawing,
clipping, state restoration, auxiliary-target isolation, BMP color and format,
reset behavior, and input dimensions. The optional final argument selects
`discard`, `copy`, or `flip`; `copy` and `flip` also check direct backbuffer
reuse across presentation and reset. A hidden fullscreen-style window checks
pointer normalization and monitor placement; it is not an actual fullscreen
game test. CTest remains headless and does not run graphics checks.

The game-image check maps file-backed sections without loading the game's
dependencies. Supply your own supported `gdxg.dll`:

```powershell
.\build\release\tests\gd-arena-fix-test.exe --verify-image 'C:\path\to\gdxg.dll' 1 120
```

The trailing arguments are `DisableLive2D` (`0`/`1`), Refresh in Hz
(e.g. `60`/`120`/`144`/`240`),
`AnimationTiming` (`0`/`1`/`2`, default `2`), `DisableSideCompositing` (`0`/`1`),
and `NoteSmoothing` (`0`/`1`). Side compositing suppression and note smoothing default to `0` in this test command.
For note smoothing, use `--verify-image 'C:\path\to\gdxg.dll' 1 120 2 0 1`.

Two optional arguments follow note smoothing. The first selects GuitarFreaks
two-player hooks (`0` off, `1` on, default `1` for verification only). The second
selects the autoplay test case (`0` manual, `1` built-in, `2` simulated external
patch, default `0`). For example, `--verify-image 'C:\path\to\gdxg.dll' 0 120 2 0 1 1 1`
checks two-player hooks alongside built-in autoplay at 120 Hz. Repeat at 60 Hz
to cover the native Wailing queue. Both INI switches default to off.

Run all four combinations after changes to the character patches. The test
checks instruction guards, MinHook relocation, the selected timing patches,
unchanged shared constants and game-file hash, and retained character IDs.
It executes two real character-pair builders with synthetic empty state and
the patched gameplay ID block. Each character patch's conflict guard must
abort before installing hooks. It does not load models or test scene changes.

With animation hooks enabled, the test also executes the real native
animation evaluator, recursive updater, GF/DM sprite batches and standalone
sprite updater. A substitute draw function observes fractional movement and
alpha without a graphics device. These tests check callback frequency,
pose restoration, manual overrides, stopped animations, native register
preservation and avoidance of double throttling. Modes `0`, `1`, `2` and
the `Refresh=60` path should all be checked after animation changes.

`--test-animation-clock` checks elapsed-time accumulation at several render
rates, jitter, inactive objects and bounded catch-up without a game image.
This arithmetic check also runs in CI. Detailed scope is in
[Animation timing](animations.md).

`--test-timing` checks configuration and elapsed-time clocks at 60/90/120/144/
240/360 Hz, duplicates, pauses, stalls and inactive scenes without a game image.
It also runs in CI. Above `Refresh=60`, `--verify-image` executes the native menu
countdown aliases, reset/clear functions, audio sampler, cursor lookup and song
filter using synthetic state. The timed-play wrapper uses a substitute callback
for its unrelated frame work. Run at 120/144/240 with animation modes 0/1/2 after
clock changes. See [Timing](timing.md) for exact coverage and hardware limits.

## Output routing modules

| File | Responsibility |
| --- | --- |
| `src/routing.h` | Roles, configuration, monitor/placement/geometry types, module state and the present/pacing entry points |
| `src/routing_bootstrap.cpp` | Image-range test, relocated `-WINDOW` literal/caller authorization (executed by the fixtures) |
| `src/routing_config.cpp` | Strict `[outputs]`/`[output.*]` parsing, environment overrides, section-level duplicate detection |
| `src/routing_monitor.cpp` | Monitor inventory, selector resolution, 64-bit placement validation, contain/stretch and pointer mapping |
| `src/routing_input.cpp` | Contact tracker, destination window procedure, fixed-extent 800x1280 injection bridge, promotion filtering |
| `src/routing_present.cpp` | Native source lookup, destination windows/chains, copy/present phases, cadence election, bounded wait, seam hooks |
| `src/entry.cpp` | Bootstrap import swaps (Direct3DCreate9Ex and the avs2 option query), single lazy initialization, fail-closed restore |
| `src/game_profile.h` | Every routing VA, instruction signature and native layout constant |

Rules to preserve:

- The `-WINDOW` answer is only produced for the two verified call sites
  (relocated return addresses) and the exact literal pointer; the candidate
  filter only tests whether the option name lives in the game image, so no
  caller pointer is ever dereferenced.
- Routing hooks (source acquisition, per-slot output initialisation, the native
  input handler and the presentation-release seam) are handed to
  `install_timing_and_present()` through `set_transaction_hooks()` and are
  created/enabled inside that single transaction; any failure rolls back both
  timing patches and routing hooks.
- `0x1804204B0` is a GPU drain + rebuild, not terminal teardown. The release
  seam is `0x18041AA80` ("free presentation objects"), reached both from the
  rebuild path and from the `0x18041C070` teardown path, so destinations are
  released before the game frees its swapchains and render targets.
- The per-slot output-initialisation contract tolerates the native record vector
  growing one slot at a time (the global slot count is already final there);
  only the acquisition path requires the complete four-record vector.
- Destination chains exist only between a successful source acquisition and the
  next release/reset, so they can never pollute the game's `GetSwapChain`
  indices.
- A malformed routed configuration disables the mod instead of falling back to
  native windows that look configured.

## Diagnostics

Above `Refresh=60`, song-list and category readiness use each asset's `[loop, move)` label interval
instead of requiring a poll at one exact frame. AFP executes intermediate
actions during catch-up, but C++ sees only the final position; missing the
`loop` frame otherwise leaves a queued scroll permanently busy. Label lookup
needs no new timer or frame-number exception. Intro/closing phases, native
scroll motion and the other readiness ranges retain their existing behavior.

`Diagnostics=1` also logs shared song-list state and accepted/rejected scroll
requests at most once per second after scrolling input. These passive probes
help investigate stalls affecting both the main list and touchscreen grid.
They do not reset locks or change scrolling behavior.

`Diagnostics=1` adds three observation-only hooks to the GuitarFreaks note
path. Every five seconds they report note-batch cadence, repeated/changed
song positions, alpha ranges of upcoming note heads inside the lane, the
speed scalar, and two fade-option flags. Post-judgment notes are counted
separately. Zero counts do not establish that all notes are opaque; these
hooks do not cover DrumMania's note path.

With the game focused, Ctrl+Shift+F8 saves paired canvas and output BMPs from
the same frame before presentation. GPU readback can briefly stall rendering.
Compare a low fall speed with the speed at which faintness appears on the
same chart, using the same visibility settings. The capture test verifies
24-bit BGR output and ignores alpha when writing the BMP.

## References

- [Timing, input, audio and judgment line](timing.md), including the earlier fixed-divisor filter probe.
- [Implementation and limitations](implementation.md)
- [Spice2x launcher](https://github.com/spice2x/spice2x.github.io/tree/main/src/spice2x/launcher)
- [MinHook](https://github.com/TsudaKageyu/minhook/tree/v1.3.4)
- [D3D9 presentation parameters](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dpresent-parameters)
