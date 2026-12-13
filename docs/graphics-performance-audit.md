# Graphics performance audit, 14 December 2026

## DrumMania at 1920×1080 and 144 Hz

The target is one callback every 6.94 ms with a consistent interval. A 10× reduction in **game-thread video upload time** proved feasible. A 10× improvement in the whole renderer would require eliminating at least 90% of the previous frame time. The evidence does not support that claim.

The cabinet uses Spice-managed fullscreen output on a GTX 1660 SUPER. The log confirms direct backbuffer reuse after reset, native character rendering, side compositing, animation mode 2, note smoothing and a 1080p video. With custom routing off, `entry.cpp` keeps the native character and side paths enabled regardless of the two disable flags in the INI.

### Cabinet observations

These are arithmetic means of five-second Present callback reports, excluding windows overlapping scene entry or exit. Callback timing measures the game loop, not physical scanout. The runs have different song and scene loads. Treat them as observations, not a controlled comparison.

| Gameplay sample | Windows | Mean callbacks/s | Largest gap |
| --- | ---: | ---: | ---: |
| Original artwork after custom decode failed | 24 | 144.00 | 15.85 ms |
| Dynamic texture, first run | 23 | 112.17 | 20.07 ms |
| Dynamic texture, second run | 18 | 113.85 | 19.14 ms |
| Three staging textures, game-thread copy | 11 | 110.72 | 23.62 ms |
| Decoder-filled D3D9 staging, still on game device | 4 | 113.88 | 17.98 ms |
| Shared GPU transfer, first full minute | 12 | 113.94 | 20.72 ms |

The game-thread copy run logged 1,652 uploads averaging 1.192 ms each, peaking at 3.674 ms. Frame prep averaged 0.011 ms and Present averaged 0.172 ms. Those two counters start too late to include the movie hook. The measured upload accounts for about 36 ms of CPU time per second, so arithmetic alone does not explain all the gaps. Driver waits and missing a refresh deadline can amplify small delays.

Filling the staging texture on the decoder thread brought the mean game-thread call below 0.01 ms. In four consecutive full gameplay windows, 601 of 601 video updates coincided with a gap over 10.42 ms. Zero such gaps occurred elsewhere. This rules out the CPU copy as the sole cause. It points to activity associated with submitting or consuming the new frame. No GPU trace isolated the exact driver wait.

The shared GPU build delivered 1,802 video frames during the first twelve full gameplay windows. Game-thread acceptance averaged 0.0027 ms. Of 1,803 slow intervals, zero coincided with accepting a frame, seven occurred immediately after, and 1,796 occurred elsewhere. The callback deficit remained close to 30 per second. Faster game-thread acceptance alone did not restore 144 Hz. A useful next comparison would separate decoding, worker GPU submission and display on the same chart.

### Earlier shared transfer experiment

The first shared transfer implementation used a separate D3D11 device to upload CPU RGB32 frames. Three shared textures cost about 23.7 MiB at 1080p. A D3D11 event confirms completion before publication. D3D9Ex opens each handle on first use, displays the latest completed texture, and marks the previous one reusable only after a D3D9 event completes. The game polls without flushing or waiting. The worker drops video frames under backpressure. Only the game thread touches D3D9.

The original movie copy and texture substitutions both read the selected texture. The earlier build could fall back to D3D9 staging for movies. The current build reserves staging for still images.

The launch log identifies the selected path as `transfer=shared GPU` or `transfer=staging`. With sharing, the upload timer now measures the game thread accepting a completed GPU frame, excluding the worker transfer and most deferred GPU work. The five-second log now counts gaps above 1.5 refresh intervals (10.42 ms at 144 Hz) on callbacks with an upload, on the immediately following callback, and on all others. Categories are exclusive, with the current upload taking priority. A correlation is a clue about where to profile. It cannot establish which CPU or GPU operation caused the wait.

## Local measurements of the earlier upload paths

Windows x64 optimized build, RTX 2070 SUPER, D3D9Ex hidden window, immediate presentation. Each 1080p30 clip ran for five seconds per path. The loop targets 144 calls/s and can catch up after a late call. The table times successful game-thread updates including mailbox access. It excludes the later screen copy, GPU completion and frame pacing.

| Clip | Staging p95 | Shared GPU p95 | Reduction factor | Shared maximum | Deliveries, staging / shared |
| --- | ---: | ---: | ---: | ---: | ---: |
| Gameplay | 1.7977 ms | 0.0106 ms | 170× | 0.3383 ms | 147 / 146 |
| Result | 1.4345 ms | 0.0082 ms | 175× | 0.2381 ms | 149 / 147 |

The CPU call got much shorter because the decoder now does the transfer. These factors describe only that part of the game thread. The synthetic stress case with 90 copies per upload saw 1.63 ms per iteration with staging versus 1.15 ms with prefilled buffers including a final GPU drain. Prefilled buffers omit real decoding and filling. Even this idealized comparison gave only 1.42× for the complete iteration.

A full FFmpeg `framemd5` pass found 670 consecutive duplicate frames out of 6,514 in gameplay and zero of 788 in results. Perfect duplicate detection could skip about 10.3% and 0% of those uploads respectively, before paying the comparison cost. These hashes cover decoded source frames, before Media Foundation conversion.

## Other graphics paths

Times below are local microbenchmarks. They isolate operations or use an existing test. Entries without a time are source review only.

| Path | What runs and what is worth changing |
| --- | --- |
| Main render target, projection, clipping and vertex scaling (`graphics.cpp`) | Direct physical backbuffer on the cabinet. Logical 3840×2160 coordinates are transformed to the 1920×1080 viewport, scissor, clear rectangles and screen-space vertices. Auxiliary targets keep their own dimensions. No final 4K main resolve to remove here. Method lookup measured 1.34 ns for one vtable and 2.00 ns with three interleaved. Keep the cache. |
| Movie, song picture, result and chart overrides (`backgrounds.cpp`, `graphics.cpp`) | Each scene selects one stream. The main movie region uses a surface copy. Matching song and result sprites use texture substitution. Still images use WIC once. Neither scene selection nor artwork lookup needs a per-draw asset scan. Prioritize transfer deadlines. |
| Routed destinations and overlays (`routing_present.cpp`, `routing_exclusive.cpp`, `overlay_pointer.cpp`) | Inactive on this cabinet. One fenced clear and copy cost 0.113 ms median against 0.080 ms for copy alone. Repeated batches gave 0.069 versus 0.004 ms per operation. Repeated identical blits can be coalesced. Consider skipping black clears **only** when the destination is entirely overwritten. Retain black bars for partial coverage. |
| Exclusive output fallback | A same-device copy, readback and re-upload proxy cost 3.16 ms median, excluding the extra CPU row copy and second device. Favor the existing shared GPU route on compatible adapters. Keep cross-adapter fallback. Its real device waits require a multi-display trace. |
| Navigation and touch views (`navigation.cpp`) | Twelve small fills for a focus border cost 0.0044 ms median per group in batches. Touch crops depend on UI state. Arrow extraction is cached. Preserve drum hit edges and double-pedal timing. |
| Live2D (`characters.cpp`, `live2d_fit.h`) | Package lookup and successful framing are cached. First visible mesh measurement runs under the model lock. The game still draws the model. Measure first draw separately before moving package work earlier. No evidence for cutting animation quality. |
| PMX (`pmx.cpp`, `model_assets.cpp`) | Geometry and texture creation belong to first use. Draws still bind materials, clear depth and restore device state. A state block create/apply pair took 0.0168 ms versus 0.0083 ms for capture/apply in isolation. Reuse would require releasing captured game resources on reset. This is not a measurement of a model draw. |
| Animation, visual clocks and effects (`animations.cpp`, `note_diagnostics.cpp`, timing hooks) | Thread-local pose history and frame events, interpolation, drum clock reads and guitar projection. No full-image upload. Profile per-object work and periodic history cleanup if gaps continue independently of video. Do not skip events or change game clocks as a performance shortcut. |
| Startup fonts and diagnostics | The most recent startup log had 28,544 cached font calls and 199 native calls. See [startup measurements](startup-profile.md). Diagnostic screenshots require GPU readback and file I/O on demand. Diagnostics were off in the drum run. |
| Editor cabinet and portraits (`config_editor`) | Three.js draws on interaction and animation, with pixel ratio capped at two. Portrait rasterization uses a worker with a pending request. These belong to the editor process and do not consume game draw calls. |

## First gameplay profile on the drum cabinet

Capture `4636-27005718` covered 20.1 seconds with 22,335 events and zero drops.
The 2,297 Present intervals averaged 114.30 callbacks/s. Of those intervals,
597 exceeded 10.42 ms, with a p95 of 13.84 ms across the run.

Every Present was followed by one drum clock sample. After the first two
seconds, all 538 large visual advances followed a late interval by one
callback. The raw song clock advanced on time. Frame-entry timing was stale
by the time the drum passes ran. Replaying the recorded intervals and song
clock through all five passes gave the following results for the 2,069
intervals after the lead-in.

| Measurement | Recorded | Replay with latest Present interval |
| --- | ---: | ---: |
| Large advances coinciding with late callbacks | 0 of 538 | 538 of 538 |
| RMS difference between visual advance and callback interval | 4.092 ms | 0.071 ms |
| Peak visual time difference from raw song time | 8.985 ms | 0.741 ms |

The replay fixes the callback schedule to the recorded values. A new live run
is needed to measure throughput or assess visible motion. The render thread
averaged 0.96 CPU cores and the busiest sampled GPU engine averaged 57%.
The video worker finished waiting for a GPU copy in 588 of 597 late intervals.
Its work overlaps the render thread. Sampled CPU stacks and GPU queue timing
would help distinguish scheduling, driver work and other game code.

## Video removal and hardware decoding

The operator removed the custom video for capture `2184-28073640`. Both
captures used 1920×1080 at 144 Hz, animation mode 2 and note smoothing.
The second build also included the drum clock timing correction.

| 20-second run | Callbacks/s | p95 interval | Intervals above 10.42 ms | Process CPU cores |
| --- | ---: | ---: | ---: | ---: |
| Custom video, CPU RGB32 | 114.30 | 13.84 ms | 597 / 2,297 | 2.12 |
| Custom video removed | 144.01 | 7.33 ms | 1 / 2,893 | 1.36 |

This comparison implicates video playback. It cannot isolate the decoder,
transfer or driver. The current build checks hardware decoder support for
the input codec and size, requests Media Foundation DXVA with a D3D11 device
manager, and accepts only NV12 decoder surfaces. A D3D11 video processor
crops, scales and converts directly into shared textures. Any failure keeps
the game artwork. The log identifies the decoded surface and output sizes.

On the RTX 2070 SUPER both cabinet H.264 clips produced 1920×1080 D3D9Ex
textures. The hidden playback test recorded a mean 5.36% video decode engine
utilization for the gameplay clip. This verifies local GPU activity. Cabinet
frame pacing with the new path still requires a gameplay capture.

## Reproducing the measurements

Build with testing enabled using the normal Windows x64 project setup. The GPU benchmark is opt-in, excluded from the default build and CTest, and uses a hidden window. Substitute your build directory and local video paths.

```powershell
cmake --build build/release --target gd-graphics-benchmark gd-arena-fix-test
build/release/tests/gd-arena-fix-test.exe --benchmark-method-lookup
build/release/tests/gd-graphics-benchmark.exe (Resolve-Path gameplay.mp4).Path (Resolve-Path result.mp4).Path
ffmpeg -v error -f lavfi -i testsrc2=size=326x184:rate=30 -frames:v 1 -an -c:v libx264 -pix_fmt yuv420p loop-test.mp4
build/release/tests/gd-graphics-benchmark.exe --verify-loop (Resolve-Path loop-test.mp4).Path
```

The exchange test sends two distinct NV12 gray levels before each poll and verifies that the newest one arrives exactly once. The one-frame fixture then loops through hardware decoding. The check compares D3D9 readbacks against the first decoded frame across three stream lifetimes and ten transfers each. Both 326×184 (cropped to 326×183) and 1920×1080 inputs passed.

For steady gameplay, compare the same chart with the same routing, background and refresh settings over at least six complete five-second windows. Separate loading, results and menu transitions. Track callback rate, worst gap, video deliveries per second and the three gap categories together.
