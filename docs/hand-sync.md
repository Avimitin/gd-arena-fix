# Hand Sync for GuitarFreaks

Open **Patches → Hand Sync (GuitarFreaks)**, choose a grace window and restart
the game. This applies to both guitar and bass in Delta `M32-007-2025122301`.
Each player has a separate pending pick. Leave the standalone `handsync.dll`
out of the launch command because it hooks the same functions.

If you pick before your fingers reach the right frets, Hand Sync waits briefly
for a match. For example, if you pick 20 ms early and finish fretting 30 ms
later, the game judges the note 10 ms late by default. A match still has to
pass the game's normal timing checks. An open note needs no extra wait.

The launcher saves the first two settings below in `modules/gd-arena-fix.ini`.
The other two can be edited directly under `[display]`.

| Key | Default | Effect |
| --- | --- | --- |
| `HandSync` | `0` | Set to `1` to enable on the next launch. |
| `HandSyncMs` | `100` | Whole milliseconds from 0 to 100. The nearest game tick is about 3.33 ms, so 0 and 1 ms both disable the hooks. |
| `HandSyncJudgeAtPick` | `0` | Use the fret match time. Set to `1` to grade at the original pick time. |
| `HandSyncReplacedPickCountsAsMiss` | `1` | Submit a replaced pick to the game as a miss. Set to `0` to drop it silently. |

Hand Sync works independently of refresh rate. DrumMania and the game's
auto-pick mode bypass deferral. Built-in and detected external Autoplay
disable the hooks. The launcher's controls take the place of the standalone
DLL's in-game menu edits. Its label archive rewriting, timing probes and
per-song statistics are outside this patch. The package's separate
`hz120.dll` is also unnecessary.

## Findings from IDA MCP

The supplied `handsync.dll` has SHA-256
`5cbed33df0e3f199ece5622bace71ab440a405f595798fb75d9fc316cc14d12c`.
The archive name refers to GALAXY WAVE, but the installer at DLL RVA
`0x6670` selects between two implementations using PE metadata.

* **GALAXY WAVE 2025021201** uses `game.dll`. The installer at DLL RVA
  `0x79E0` detours the play loop and timing check at game RVAs `0x95B40`
  and `0x977B0`. It redirects the imported `game_util_input_pick_on2`
  and checks the caller. When the loop sees no new pick, the wrapper can
  report one to resolve a waiting pick or replay a miss. The loop restores
  the temporary auto-pick flag after the update.
* **Delta 2025122301** uses `gdxg.dll`. The installer checks timestamp
  `0x69435E80`, image size `0x35B68000` and function signatures. Its two
  detours keep the original functions callable through trampolines. The
  implementation in [hand_sync.h](../src/hand_sync.h) follows this path
  using Arena Fix's existing build profile and MinHook transaction.

| Delta game RVA | Reference DLL RVA | Role |
| --- | --- | --- |
| `0x275190` | `0x5D70` | Capture the player's song clock, run the original update, then check any pending pick. |
| `0x2744E0` | `0x5FE0` | Intercept the 13-argument pick judgment called at game RVA `0x2767A6`. |
| `0x271CD0` | Called directly | Read the player's five held frets with native button masks applied. |

The deferral check at DLL RVA `0xABD0` examines the game's three candidate
notes and their signed timing differences. If any candidate already matches
within the native window (absolute difference below 60 ticks), the game
handles the pick immediately. The same applies to a leading open note in
range. Otherwise only fretted, unjudged candidates in range qualify. The
mask is the low byte at note offset `0x30`. The low nibble at `0x3C` must be
clear. State byte `0x4AD1` indicates auto-pick. In simplified play any
nonzero fret combination matches a fretted note.

Only another **deferred** pick replaces a pending one. The resolver at DLL
RVA `0xA640` uses `(3 * ms + 5) / 10` with integer division. Through the last
tick inclusive, it checks each eligible note again in order. On a match it
passes just that note, the new fret mask and the adjusted difference to the
original judge. The default difference is the saved note time minus the
original judgment time minus the elapsed ticks. Delta retains its grade
boundaries at 12, 20, 28 and 60 ticks, as well as scoring and feedback.
On expiry the original arguments are replayed once. The reference drops
stale picks on negative elapsed time or a gap exceeding the window by
more than 150 ticks. Arena Fix also clears the slot on a clock rewind or
chart change before using saved pointers.

## Verification

The `hand-sync` CTest exercises the INI reader, note eligibility, both
players, replacement, expiration, alternate judgment timing and stale state.
The [image verification command](development.md) checks signature failures
before installation and confirms that disabling the patch leaves both
entry points unchanged. With Hand Sync enabled it simulates one pick inside
the update, then changes the fret sample. The mapped game executes its
actual fret reader and judgment code through the installed hooks. The test
checks that Delta marks the note hit exactly when the frets match.

For a live check, use a guest profile. Compare a correctly fretted pick,
a late chord inside the window, a missed chord, two quick mismatched picks
and an open note with the switch off and on. Check sound, visible timing
and combo feedback on both sides in two-player mode.
