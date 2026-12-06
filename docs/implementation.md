# Implementation and limitations

## Supported game image

Addresses, byte guards and native layout offsets are maintained in
[`src/game_profile.h`](../src/game_profile.h). See
[Game build profiles](development.md#game-build-profiles) for the porting workflow.

The unmodified reference `gdxg.dll` has this SHA-256 digest:

```text
0ed4aabc75f5bd997c237759d5fcf17143aa69073110b5c9235d1515cf0fd32c
```

Initialization checks the loaded build identity and the expected bytes at
guarded sites. A custom patch elsewhere in the same build can change the file
digest while preserving these checks. An unrecognized build or a conflicting
change to a guarded site stops initialization and records the reason in
`gd-arena-fix.log`. Use the matching game's AFP/AVS libraries.
Preferred addresses below assume image base `0x180000000`; the mod relocates
them through `gd::at()`.

## Initialization and display

DllMain temporarily redirects the game's Direct3DCreate9Ex and AVS option-query
imports. Configuration, profile selection, and hook installation run on the
first qualifying option query or D3D factory call outside loader lock. The
original factory is retained to preserve spice2x's wrapper.
The DLL is pinned once active; hot unloading is unsupported.

The main canvas and presentation use the configured output dimensions while
game layout coordinates remain 3840x2160. Device and main-swapchain GetBackBuffer
calls expose the native canvas. Compatible swap chains reuse the physical
backbuffer; others use a same-size canvas and output copy. Reset and ResetEx
recreate it. Auxiliary render targets retain their original dimensions. See
[Native rendering](native-rendering.md) for coordinate handling and limitations.

COM hooks replace individual slots in the shared vtable and retain the
original methods. A limited clone of the public COM vtable is unsafe here:
the native runtime also uses private slots. A thread-local internal-call
guard permits access to the actual physical backbuffer without recursion.
Original-method lookup caches the last registered vtable per thread, avoiding
the registry lock on repeated calls. Only immutable original-method snapshots
are cached; device state still comes from D3D, including after state blocks.

The game's 4K main window uses D3DCREATE_NOWINDOWCHANGES. Its mouse/touch
handler normalizes positions with GetClientRect, so resizing only the
backbuffer can restrict pointer reach to half the logical range. The mod
fits the main client to the selected output size on device creation and reset. Fullscreen is
positioned at the selected monitor's origin. Windows can constrain a
decorated window; presentation and input use its actual client size.
Auxiliary input windows are not resized.

## Frame timing

With `Refresh=60` the original timing logic is retained. Above 60 Hz the mod:

- Removes the normal frame's 14 ms wait at `0x1801A39F1`, retaining display synchronization.
- Measures elapsed time in the normal-frame hook at `0x1801A3910`.
- Supplies that delta only to the normal-frame AFP ordinal-15 call.
- Captures the main thread's existing audio-position sample and replaces the
  recursive song-filter output with audio time, retaining fractional ticks.
- Advances shared menu countdowns and timed-play counters using elapsed time.
- Converts the identified audio/song fallback `+5` advances into elapsed
  time with fractional 300-Hz tick accumulation.

The main presentation hook is at `0x180420360`. It logs callback cadence,
maximum gap, and CPU time spent submitting the copy and presentation calls.
These call durations are not GPU timings.

The clock implementation has no fixed-120 divisor and supports configured
rates such as 144 and 240. Native fixtures verify the identified timer and
audio paths across steady and uneven cadences; see [Timing](timing.md).
Per-update scene/draw counters have not all been converted. A high-refresh
display mode alone does not prove correctly timed frames. Judgment accuracy,
keysound synchronization and visual correctness require actual game tests.

`AnimationTiming` adds a separate native-animation and effect clock, with
optional render interpolation. It does not throttle the main frame, cabinet
input update, or gameplay callback. See [Animation timing](animations.md)
for the covered paths, isolated tests, and remaining limits.

Players have reported no noticeable timing mismatch after selecting the
correct 120 FPS configuration, but faint notes at higher fall speeds remain
under investigation. The mod does not claim to fix that behavior.

## Optional Live2D suppression

Zero character IDs already select the game's no-character branches.
`DisableLive2D=1` masks local IDs at three guarded instruction sites:

| Site | Behavior |
| --- | --- |
| `0x180306192` | Zero both menu character IDs; retain the pair builder's existing cleanup. |
| `0x180288DB4` | Zero both alternate gameplay IDs and test the masked register. |
| `0x18028B29B` | Replace two saved-ID reads with zero in the inlined gameplay pair creation. |

This avoids creating the optional left/right models and their command
queues. The saved selection globals remain intact. Global Cubism update,
initialization, and cleanup still run. Separate creation paths for special
scene characters and cut-ins remain enabled so their motion-completion
callbacks can finish. Other preloading and scene work can still cost CPU/GPU
time; the FPS benefit needs measurement on the target installation.

These patches join the timing patches' transactional installation and
rollback. Disabling the INI option leaves all three sites untouched.

## Source and validation

Project source is MIT licensed. MinHook v1.3.4 is vendored from commit
`c3fcafdc10146beb5919319d0683e44e3c30d537` under its own license, including
the HDE notices. The DLL embeds both license files as RCDATA resources.
Game files, assets, and IDA databases are excluded from distributions.

See [Development](development.md) for build instructions and the distinction
between local synthetic checks and actual game validation.
