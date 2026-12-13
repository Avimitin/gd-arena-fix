# Gameplay performance captures

## Reproduce once

1. Close the game and open **Settings → Gameplay performance** in the launcher.
2. Click **Record Next Song**. To undo the request before launch, click **Cancel Request**.
3. Start the game and play a song for at least 20 seconds.
4. Return to **Gameplay performance** and click **Show in Folder** to select the latest completed CSV. Check the filename before sharing it with support. The launcher sends nothing automatically.

The request creates an empty `gd-arena-fix.profile-once` next to the plugin INI. The plugin reads it at launch and records the first 20 seconds after gameplay starts, including transitions if you leave early. The plugin removes the request after a successful write. If recording stops early or the file cannot be saved, check the plugin log and try again on the next launch. Recording works independently of the general diagnostics checkbox.

The file contains hardware and driver details, Windows build, configured display and visual options, process and thread IDs, time anchors, and measurements. It excludes key presses, credentials, file paths, song titles, screenshots and raw launch arguments. Review the file before sharing. A second machine can analyze it without contacting the cabinet.

## Offline analysis

Run with Python 3.10 or newer. The analysis needs only the standard library.

```powershell
python tools/frame_report.py "D:\captures\gd-arena-fix.profile-1234-5678.csv"
```

The command prints a summary and writes an HTML report and a Chrome Trace JSON file next to the CSV. Open the HTML locally. Load the JSON into a compatible local trace viewer for a flame chart of the instrumented spans. The chart shows elapsed time and overlap on real threads. It cannot recover arbitrary call stacks. Incomplete files are rejected. Check the event drop count before relying on a capture.

- Start with callback p95, p99 and worst gap, using 1.5 refresh periods as the late threshold. At 144 Hz one refresh takes 6.94 ms. These are intervals between returns from the game presentation hook. They do not measure physical scanout.
- Compare visual steps in the `Drum clock`, `Guitar P1 clock` and `Guitar P2 clock` lanes against callback gaps. Each active clock records raw and visual time in microseconds at most once per game frame. Note sampling requires a refresh above 60 Hz and note smoothing or general diagnostics. Each `Guitar P1 frame entry` or `Guitar P2 frame entry` event marks a sample taken without a completed Present interval for that frame. A held raw clock with advancing visual time indicates interpolation. A long visual step alongside a long interval can reflect catch-up.
- Compare render thread cycles and elapsed time. Long gaps with little added CPU work suggest a wait or scheduler delay. A sampled stack and scheduler trace can distinguish them. Cycles depend on CPU frequency. The process and render CPU samples use accumulated kernel and user time, expressed in logical cores.
- Worker reads, GPU video processing submissions and completion polling are timed separately. The wait includes sleeps and scheduling. GPU counters report the busiest sampled engine for this process, its busiest video decode engine and dedicated memory when Windows supplies them. Both utilization counters use hundredths of a percent in the CSV. Short bursts can fall between samples. These readings cannot attribute a specific GPU packet to a frame.
- The collector samples CPU, process I/O and memory roughly every 250 ms, and GPU counters roughly once a second. It writes after capture on a lower priority thread. The fixed buffer holds up to 131,072 events. No new waits, file writes or stack walks are added to the render loop.

### File layout

The first row after the header identifies the render thread, process and requested Hz. Timestamps are microseconds on the Windows performance counter clock. Metadata rows have thread ID zero. `UTC` pairs a counter reading with Windows FILETIME. The `Presented` counter stores cumulative render thread cycles. `Drum clock` stores raw and visual time in microseconds. `Process CPU` and `Render CPU` contain kernel and user time in 100 ns units. `Process IO` contains read and write bytes. `Memory` contains working set and private bytes. `GPU busy` is in hundredths of a percent. `GPU dedicated` is in bytes. The last row gives event and drop counts.

## Optional sampled stacks

For a suspected block inside uninstrumented game or driver code, support can run `tools/capture-stacks.ps1 -Seconds 20` in an elevated PowerShell window **on the game PC** during a reproduction. This separate Windows Performance Recorder capture is system-wide and may contain unrelated process names, paths and other activity. Get the operator's agreement and keep the ETL local unless separately approved for sharing. It can add overhead. The launcher never starts this recording.

Open the ETL in Windows Performance Analyzer. Filter CPU Usage (Sampled) to the game's process and render thread, load the matching plugin PDB, and group by stack. Use CPU Usage (Precise) for waits and scheduling, and GPU activity for queue timing. The CSV process ID, thread ID and UTC anchor help align the two recordings when taken together. Preserve the exact DLL and PDB for the run.

## Local verification

CTest `frame-profile` uses disposable files and synthetic frame delays. To check GPU readings with a real clip, build `gd-graphics-benchmark`, create an empty `benchmark.profile-once` in a writable working directory, and run `gd-graphics-benchmark.exe --profile-video <absolute-video-path>`. It captures four seconds of hidden, paced video playback. This does not simulate gameplay or monitor scanout.
