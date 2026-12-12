# Startup timing on GuitarFreaks Delta

## Using Fast startup

In Display Studio select **Settings → Fast startup**, save and restart.
The INI equivalent is `FastStartup=1` under `[display]`. The packaged
default is off. Fast login is independent. Turning Fast startup off restores
ordinary loading and leaves the cache unused on disk.

## Measured results

Measured on 2026-12-12 on one M32-007-2025122301 PC with Spice-managed
3840 × 2160 output. Times run from process creation to the native Start
control becoming active with a service credit. These are individual
launches on the same machine and server, with the Windows file cache left
intact. An empty glyph cache means the plugin had to generate its own file.

| Configuration | Refresh | Start active |
|---|---:|---:|
| Fast startup off | 120 Hz | 39.60 s |
| Earlier release with eight-entry batching and shorter local waits | 120 Hz | 20.75 s |
| Expanded batching and overlap, empty glyph cache | 120 Hz | 13.42 s |
| Expanded batching and overlap, warm glyph cache | 120 Hz | 12.11 s |
| Previous installed build, warm glyph cache | 120 Hz | 12.05 s |
| Expanded batching and overlap, warm glyph cache | 60 Hz | 14.81 s |
| Ready queue and elapsed session timer, warm glyph cache | 120 Hz | 10.68 s |
| Ready queue and elapsed session timer, warm glyph cache | 60 Hz | 12.01 s |

The installed 120 Hz run completed all 39 credit, jacket and icon groups by
9.75 s. Visual checks at 60 Hz covered guest entry, Japanese text, song
selection, jacket thumbnails, the selected jacket and double-P Settings.
The linked-cabinet, slow-server, offline, test mode, DrumMania and other
language flows still need live coverage.

## How loading advances

The original loader (`1801FA6D0`) services the queue (`18017E1B0`) once
per frame. The first optimization batched texture creation inside a pass.
Group submission, checks and registration still took successive updates.

| Sampled interval with warm cache | 60 Hz | 120 Hz |
|---|---:|---:|
| Previous 39-group loop | 2.53 s | 1.28 s |
| Current 39-group loop | 0.65 s | 0.57 s |
| Previous standalone session wait | 4.14 s | 3.02 s |
| Current standalone session wait, logged | 3.00 s | 3.00 s |
| Process start to first machine stage 1 | 3.03 s | 2.35 s |

Fast startup now services the queue and its event handler (`180188780`)
again while they make progress. During the group loop, an empty queue
with no pending events lets the native controller (`1801F9C50`) register
the finished group and submit the next one. The same queue service loads
early e-amusement artwork and shared assets without advancing the group
controller. Movies, input, network polling and gameplay keep their own updates.

The game thread yields after a 16 ms work budget checked between calls.
An unchanged pending read gets one short sleep and retry. A stalled queue,
error, changed queue or phase boundary returns control to the game.
One native call can exceed the budget. Resumption still depends on the
next game update, so the whole startup is only partially decoupled.
About 0.68 s of the measured 1.33 s launch gap was already present at
machine stage 1. The two launches cannot establish its cause.

## Why the session screen appears during initialization

The normal boot dispatcher (`1801E12B0`) advances one screen at a time.
Screen 4 (`180229230`) starts the session in test mode, checks the group
and sends the cabinet settings request. State 3 then waits for its age to
exceed 180 ticks. There is no response predicate in that branch. The timer
allows time for peers to synchronize, though the code does not say why
the developers chose three seconds. Other branches handle errors.

The outer game loop (`1801D0050`) already calls `sess_manager_step` each
frame. After the successful request, the plugin lets the next screen start
and supplies the original settings handler with elapsed time from the
performance counter. The first update at or after three seconds consumes
the normal completion state. Frame stalls no longer extend the countdown
by the number of missed updates.
When a peer is already present the original order is retained. If one
appears mid-wait, further boot progress pauses until the countdown finishes.
The final game-mode session transition in phase 8 of `18022B7A0` waits for
the original handler to complete. The plugin keeps rendering, the loader
queue and session calls on the game thread.

| Installed 120 Hz run | Time from launch |
|---|---:|
| Session settings sent, IC reader starts | 7.06 s |
| Data retrieval starts | 7.08 s |
| Database and local resource initialization starts | 7.82 s |
| Resource group loop starts | 9.17 s |
| Session countdown completes while the worker is active | 10.06 s |
| Resource initialization reaches phase 8 | 10.13 s |
| Start active | 10.68 s |

The full three seconds overlapped useful work. The data handler
(`18022A630`) advances known forward transitions together and stops on
request submission, pending checks and error paths. The game still
controls responses, timeouts and retries. No work moved into the first song.

## Other changes

- **Texture batches.** The game still creates every texture in order.
  The plugin repeats the native single-entry routine for selected shared UI,
  event-result, credit, jacket and Japanese title groups. Batches stop at
  64 entries, completion, unexpected queue progress or a 4 ms budget checked
  between entries. One slow entry can exceed the budget.
- **Font cache.** `%LOCALAPPDATA%\gd-arena-fix\glyphs-v1.bin` stores
  grayscale glyph bitmaps and metrics. The game creates its own atlas
  and GPU resources. The key includes the selected font header, style,
  device scale, ANSI code page and character. The cache checks its SHA-256
  digest, sizes and record structure before use. Unsupported metrics or
  missing files fall back to Windows GDI. Writes use a temporary file and
  replacement. Removing the cache with the game closed causes a rebuild.
  The test cache held 14,182 glyphs in 23.2 MiB. Two fresh builds produced
  identical files. Font initialization took 2.69 s when building the cache
  and 1.33 s when reusing it, with 28,544 calls served from cache.
- **Local waits.** The absent optional test-mode marker still gets three
  attempts, with a 5 ms delay on file-not-found. Other file errors keep
  their original delay. Normal coin configuration waits 16 ms after
  processing. Machine setup advances through the ten-count pause in one
  pass and stops at a pending device poll. The IC reader drops its extra
  success hold. Its error and retry paths keep the full delay.
- **Compatibility.** The base changes, session overlap and glyph cache
  have separate instruction checks. A mismatch keeps the corresponding
  group on its native path. Look for `Fast startup` and `Startup fonts`
  in the game log.

## What could be deferred further

The plugin starts reading and validating cached glyphs on a thread-pool
worker during the 1.6 s cabinet device check. If submission fails, the
font hook reads the cache synchronously. Native atlas creation and GPU work
still run on the game thread. The installed run spent 1.29 s inside font
initialization. The loading and caution screens consume shared
art before title. Event result assets are used later but share texture
registration order. Postponing them needs a separate first-use check to
avoid missing textures or a stall during play.

## Earlier measurements

The sections below describe the baseline and intermediate builds used
to select these optimizations.

### Remaining costs in the eight-entry prototype

The 20.75 s run still spends 3.35 s between the initial database checks
and the CREDIT batch. A follow-up queue trace measured 3.35 s in the same
interval. These are approximate times within that interval.

| Work | Seconds |
|---|---:|
| COMMON_10 shared textures | 1.65 |
| MAJOREVENT_RESULT_LIVE10 and MAJOREVENT_RESULT_10 | 0.64 |
| Other early groups and transitions | 0.21 |
| Frame stalled after queue drained | 0.85 |

The COMMON_10 entry index advanced from 40 to 48 as the initialization
frame advanced from 52 to 60. That batch filter excludes this
group. During the stall, the frame counter stayed at 306. A separate stack
sample found the main thread in the AFP resource loading path through
`1801F6BE0` and `1800D6520`, with activity in AFP utilities and AVS.
This part needs separate profiling from per-frame texture pacing.

The 1.57 s from the end of the group loop to active Start also contains
another queue. The follow-up run spent about 0.95 s draining COMMON_SUB_10,
JA_COMMON_10, JA_GAME_COMMON_LIVE10 and JA_GAME_GF_10. The expanded implementation batches these groups in that window.

## Earlier batching experiment

Three regular launches reached that state in 39.66, 39.78 and 39.54 s.
A temporary build reached it in **25.50 s**. The change was confined to
startup resource processing. This isolated trial preceded the combined
option measured above.

| Elapsed interval | Regular | Trial |
|---|---:|---:|
| Process start through first initialization phase 1 | 17.42 s | 17.48 s |
| Checks and initial resources through start of CREDIT | 3.49 s | 3.51 s |
| CREDIT | 1.72 s | 0.23 s |
| 33 IMG_JKB jacket groups | 15.17 s | 2.54 s |
| Remaining icons, finalization and transition to attract | 1.74 s | 1.74 s |
| **Process start to first attract state** | **39.54 s** | **25.50 s** |

Both runs completed 39 groups. In a separate trial the group loop also
took about 3 s. Its timing log stopped at the end of the loop, so the
table uses the complete run. In the trial, guest entry, jacket thumbnails,
the selected song's large artwork, chart selection, settings and the start
of gameplay were checked visually. Other songs, different refresh rates,
DrumMania, events, cold disk and slow servers still need coverage.

## Inside the first 17.42 seconds

The times below come from a follow-up launch with the installed build.
Another run took 17.49 s to reach the same point. Wall times come from
sampling native state transitions, with about one frame of uncertainty.
Call stacks from a separate, slower profiling run identify the work inside
each phase. Time spent waiting counts toward these totals.

| Seconds after launch | Duration | Work observed |
|---|---:|---|
| 0–2.42 | 2.42 s | Spice and library loading, AVS and EA3 startup, game entry, window, D3D and audio setup. The device and service startup work can overlap. |
| 2.42–3.77 | 1.35 s | Configuration, test-mode file probe and image filesystem mounts. The missing file accounts for about 0.90 s. |
| 3.77–5.51 | 1.74 s | Machine setup and serial I/O readiness. About 1.63 s is the phase that polls the cabinet interface. |
| 5.51–8.53 | 3.02 s | Resource setup including AFP, D3 and fonts. Most samples here were in Windows glyph rasterization and Direct3D font texture work. |
| 8.53–9.83 | 1.30 s | Network and local coin configuration, transition into normal frames. Includes a 1 s sleep on the existing configuration path. |
| 9.83–10.50 | 0.67 s | Early network and e-amusement screens, including their assets and configuration. |
| 10.50–13.51 | 3.01 s | Session network. A timer runs after the settings request is sent. |
| 13.51–16.54 | 3.03 s | IC card reader. Success state entered by 13.53 s and held until 16.53 s. |
| 16.54–17.33 | 0.79 s | Data retrieval. Separate requests are polled for completion. |
| 17.33–17.42 | 0.09 s | Entry into the music database phase through its first state change. Follow-up work continues beyond this endpoint. |

### What can overlap

The first lifecycle dispatcher is `180148880`. During initialization,
`1801C84E0` switches on `182823B80`. Once normal frames start, the nested
boot sequence at `1801E12B0` uses `1AEEEBC2C` as its index. The game keeps
rendering and processing input through the later waits. High CPU usage
during that interval does not establish a CPU-heavy parsing job.

- **Session network and IC card.** In `180229230`, state 3 waits for
  `1AF5BAD2C` to exceed 180 after sending the session settings request.
  The timer alone does not prove a response has arrived. In `1802299D0`,
  state 4 waits for `1AF6BEC4C` to exceed 180 after reader success. State 2
  uses that same counter for retries. Fast startup changes the comparison
  in state 4 alone.
  These are elapsed 60 Hz ticks with the mod enabled at 120 Hz.
- **Independent preparation.** Investigate overlapping the remaining
  session window with local file reads and decompression into private
  buffers. Start with one resource group and trace its first consumer.
  Publish in order on the game thread. The later loader owns a shared
  queue and scratch arena, so running it concurrently as-is risks corruption.
- **Fonts.** `1801CB300` calls `1800DD1D0`. Its glyph path at `1800A6FD0`
  mixes GDI and Direct3D operations. A worker could prepare glyph bitmaps
  with its own GDI context during device polling. Keep texture creation,
  upload and registration on the device thread. Check when font selection
  and rendering parameters become available before moving that work.
- **Configuration.** `1801AD9D0` opens `/dev/raw/testmode_check.bin` via
  `18014F070` and `18014D590`. The file was absent and the open loop waits
  300 ms after each of three failures. Limit any change to this optional
  file and distinguish absence from transient I/O errors. `1801968B0`
  sleeps 1 s on the normal coin configuration path.
- **Existing concurrency.** The image filesystem manager creates a worker
  at `1801BCE90`. Device readiness at `1801C7A40` is polled across frames,
  and `18022A630` polls request handles. Moving the polling calls to more
  threads would not make the device or server respond sooner.

## How to interpret the trace

The timestamps use Windows process creation time and sampled game state.
All addresses below are preferred virtual addresses in this build of
`gdxg.dll`. Sampling can miss short states. Process I/O counters measure
logical traffic across the process and cannot identify physical disk reads.

- `18022B7A0` advances initialization at `1AFEC5108`. Phase 0 includes
  the music database path. The preceding startup steps use separate
  counters, so zero here alone cannot tell which earlier task is running.
- Phase 3 runs `1801FA6D0`. Subphase 2 at `1AFEC37F8` runs the group loop
  in `1801F9C50`. The current group is `1AFEC37F0`. The group name table
  for this mode starts at `1805DCCA0` with a 32-byte stride.
- `18017E1B0` drains the queue referenced by `1808C0468`. Sample the
  two 16-bit indices at offsets 4 and 6, step at 22 and entry index at 24.
  During jackets about 0.50 s was sampled in step 3 (read completion and
  format handling) and 14.16 s in step 4 (processing). Logical read volume
  grew only about 14 MiB. Step 4 fell to about 1.64 s in the trial.
- The texture path through `18017E5E0` and `18017E8A0` processes one
  entry per update. For example, a 100-entry jacket group advanced from
  entry 2 to 99 in 97 initialization frames. At 120 Hz each such group
  takes roughly 0.83 s. This explains why faster storage alone helps little.

## Original experiment

The scratch build called the original texture routine up to eight times
per update for CREDIT and IMG_JKB groups in the startup loop. It stopped
on completion, a change of queue step, an unexpected index increment, or
after a 4 ms time budget. It left the original per-entry work, resource
registration, error handling and group completion in place. No persistent
cache or changes to game files were needed.

Two seconds from process start is not supported by these measurements.
Even eliminating CREDIT and every jacket group would leave about 22.65 s.
The follow-up trace above found that most of this remaining time precedes
the music database path. Look for repeated local parsing before adding
a versioned cache. Preserve live server checks
and rebuild from source on cache mismatch or failure. A warm restart that
keeps the game process alive would be a separate benchmark.
