# Frame-independent timing, input and judgment line

See the [coverage audit](frame-dependency-audit.md) and
[game build profiles](development.md#game-build-profiles).

Rendering may target 120, 144, 240 or another supported refresh rate. Musical
time comes from sampled audio playback. Countdowns use elapsed time, and
authored animation ticks use a separate clock with optional render
interpolation. The stock 60 FPS configuration keeps the original timing
paths.

## Supported game image

The addresses below use the preferred image base `0x180000000` for the
Delta image identified in [the game profile](../src/game_profile.h).

## Drum hits run in the sound-engine thread

The cabinet-button update in the render loop is not the whole drum-input path.

| Address | Observed role |
| --- | --- |
| `0x180154AA0` | Starts the sound worker with entry `0x1801549B0`. |
| `0x1801549B0` | Sets thread priority 15, requests MMCSS `Pro Audio` / critical priority, and loops on virtual slot +24. |
| `0x1806278F8` | `bmsd_engine` vtable; slot +24 points to `0x180150F80`. |
| `0x180150F80` | Updates drum I/O, computes rising edges, calls the registered judgment callback, then processes sound commands and mixing. Includes backend-dependent waits/buffer work. |
| `0x180168F40` / `0x180169270` | Update serial drum state and process pad thresholds/history/pedals. |
| `0x1801FDF80` | Copies the drum chart and installs `0x1801FE4D0` in callback slot `0x1808DD250`. |
| `0x1801FE4D0` | Reads playback position, chooses nearby notes, checks nine pad edges and dispatches judgments. |
| `0x1801FF370` / `0x18004F8B0` | Map lanes to drum bits and read the sound worker's rising-edge mask. |
| `0x1801FEBD0` | Classifies hit error and writes the chart/result flags. |
| `0x1801FEE80` | Dispatches matched-note or empty-hit sound handling. |

The judgment callback reads `0x180164FE0` directly. Its normal clock is
`playback_position * 3.0 / 1920.0 + song_offset`, consistent with conversion
of 192,000 PCM bytes/sec to the chart's 300 units/sec. Pad and pedal judgment
offsets are separate. The lane loop truncates the signed error to an integer,
takes its absolute value, and passes it to the classifier; it retains the
float error for result reporting. These are chart-time units, not render frames.

The callback can reach `0x180286290` and the keysound path before the sound
worker consumes its command queue. Sound commands are queued, not necessarily
audible at the instant of the input event. Some note types dispatch sound
sequences rather than a single immediate sample.

The worker shares mutexes with main-thread gameplay work. The audio
buffer size alone cannot establish how often the worker processes a pad
event. These addresses describe the DrumMania input path.

Spice's GITADORA serial emulator constructs a status packet on read and samples
button states in the J32D handler. That packet does not carry the original MIDI
event timestamp. Its general J32D ACIO IAT hook is a different path and should
not be used to infer GITADORA's input cadence. See the upstream
[serial reader](https://github.com/spice2x/spice2x.github.io/blob/main/src/spice2x/games/gitadora/handle.cpp)
and [drum packet builder](https://github.com/spice2x/spice2x.github.io/blob/main/src/spice2x/games/gitadora/j32d.cpp).

## The visible notes use a different clock

`0x180286EC0` filters the audio-derived integer timestamp. Its first history
contains up to 16 raw values. Its second history feeds filtered output back
into the history. Both compensation stages assume a constant update cadence.
When the audio clock replacement is active, the original filter still
updates its initialization, seek and history state. The plugin then writes
the clock using the audio sample. The original divisors stay in place.

`0x180287230` returns the filtered clock plus the song offset. In
`0x1802B5760`, the same scene-clock value is sent to `0x18035C070` for main
gameplay work and `0x18028A940` for visual updates. The latter sets the DM
visual clock at `0x1AFFC9C58`, adding separate display offsets from
`0x1AEEEBB70`, `0x1AEEEBB84`, `0x1AEEEBB98`, and an optional further offset.
The drum worker instead receives its pad/pedal offsets through
`0x1808F0BA0 + 0x18/+0x1C`, populated by `0x180275190`.

DM drawing paths including `0x1803BB200` subtract the visual clock from the
chart timestamp, then apply fall speed and the lane projection through
`0x1803BA2C0` / `0x1803B8E30`. Doubling render frequency does not itself
double that timestamp difference. However, separate clocks and offsets mean
the note reaching the drawn line is not automatically proof of zero hit error.

## Audio clock implementation

`0x1801B60F0` remains the owner of the audio sample and its timestamp globals.
Its call at `0x1801B6152` to the raw cursor function `0x180164FE0` is
redirected through a nearby bridge. The bridge calls the original function
once and captures its result in a thread-local sample belonging to that
invocation. Capture state and frame clocks are thread-local. The loading/command
thread also calls the sampler, but bypasses the correction because it has no
render clock. Other callers of the raw cursor, including the drum worker,
retain their direct calls and receive no new hooks, locks, logging or allocations.

The sampler's format record converts PCM position to chart time:
`ticks = position / ((bits * sample_rate) / 4) * 300`. For 16-bit, 48 kHz
stereo this is `position * 300 / 192000`. The captured value keeps fractional
ticks discarded by the native integer return. It is accepted only with a valid
format, a matching native quantization interval, the same main-frame serial,
and the matching selected source timestamp. The output remains a native float.

After `0x180286EC0` runs, the mod replaces `0x1B008B430` with this audio time.
Without a matching capture it uses the resolved native raw time at
`0x1B008B438`. Startup below three ticks retains the native zero output.
Backward/forward seeks take effect immediately; a held nonzero playback
position stays held in the shared song clock. There is no recursive settling delay or extrapolation
past a valid held position. The already-existing missing-source fallback
advances at 300 units per elapsed second, retaining fractional remainders and
charging each frame once. Long stalls are not clipped for this fallback.

Song, visual, pad and pedal offsets remain unchanged. No assumed ASIO buffer
or display latency is added. A backend cursor may itself be quantized or lead
audible output; measuring that relationship remains necessary. Direct sampling
can expose mixer cursor steps previously hidden by smoothing. Optional
[note smoothing](note-timing.md) estimates visual positions between these
updates without changing the shared clock or judgment time.

## Menu and timed-play clocks

`seconds()` uses Windows `QueryPerformanceCounter` and caches
`QueryPerformanceFrequency`. The main-frame wrapper measures consecutive QPC
timestamps. Countdown and missing-position clocks consume the full delta,
without the animation catch-up clamp. They need no dedicated ticking thread:
on the next update the elapsed interval includes the time spent stalled.
Reading a high-resolution clock does not guarantee scheduling, input capture,
audio-buffer service or visible frames during a CPU/process suspension.

The shared menu state starts at `0x1B008B2C0`: subcounter, remaining seconds,
previous seconds, pause/hold flags, and two UI pointers. Native update aliases
`0x180280FE0`, `0x180281170`, and `0x1802D46E0` decrement the seconds field once
per **80 updates**, as confirmed in disassembly. The latter is reached from
multiple menu scenes. This is separate from the native animation clock.

The wrappers evaluate the native pause path each frame and schedule the native
second-boundary action once per elapsed second. Calls through multiple aliases
in the same frame share one clock. The original code still updates UI, warning
sounds, the hold-at-one flag, zero and negative expiry values. Hooks on
`0x180281320` and `0x180281440` reset the fractional phase when setting or
clearing the timer. Inactive scenes accrue no backlog. Render stalls count
their full duration; catch-up calls are bounded by the remaining countdown.
Callers that wait for a negative value retain the original extra zero interval.

The separate timed-play value at `0x182927BB4` is stored in 60 ticks/sec.
Its wrapper at `0x1801F3170` subtracts elapsed ticks with pause/mode/reset
handling, while its other frame work still runs at the actual render cadence.
Only the original `dec eax` at `0x1801F31B5` is removed. No global main-loop
throttling is used.

All new entry and instruction signatures are checked before any mutation.
Installation and rollback share the existing MinHook/byte-patch transaction.

## Timing limits

The game samples input, updates the visible note positions and submits
sound commands at different points. The displayed judgement line provides
a visual reference. End-to-end delay also depends on the input device,
audio backend, presentation queue and display. Increasing the render
frequency alone does not set the judgement rate.

See [development checks](development.md#local-checks) for the isolated
game-image verification commands.
