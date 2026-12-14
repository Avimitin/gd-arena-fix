# Two local GuitarFreaks players

Arena Fix has an experimental two-player mode for Delta `M32-007-2025122301`. Keep it on a test setup until you have verified your controllers, login and results. The setting defaults to off. DrumMania keeps its usual single player.

## Setup

1. In SpiceCfg bind both guitars separately, including **Guitar P2 Start**, the five frets, both picks and the wail controls. Use a Spice2x build with SDK v0 button support. Assign P2 Start its own button.
2. In Arena Fix open **Patches** and turn on **Two-player GuitarFreaks**. For a single monitor, also turn on **Enable keyboard navigation** in the same tab. Restart the game. The INI equivalents are `ExperimentalGuitar2P=1` and `KeyboardNavigation=1` under `[display]`. For one launch use `GDMOD_ExperimentalGuitar2P=1`.
3. At the title screen press and release **P2 Start** just before starting the game. The request expires after five seconds and applies to one entry. On newer Spice2x builds a notification confirms it. For solo play start as usual without pressing P2 Start.

Turn off the switch and restart to remove the two-player hooks. If you set `GDMOD_ExperimentalGuitar2P`, clear it or set it to `0` because it overrides the saved switch. With the feature off, the DLL skips P2 controller registration, keeps navigation on P1 and leaves the original entry, gameplay and result screens in place. Autoplay and keyboard navigation have separate switches.

## Playing together

- **Two guests** need two credits at the tested rate. Press P2 Start, then use P1 pink or the touch screen to start.
- **Two cards** share the ARENA reader. Press P2 Start and present the first card. Present the second card on the same reader once P1's prompt appears. Finish P1's PIN and plan first. On the second prompt use P2's guitar. Each player confirms their own plan. The cabinet's normal countdown applies. [Login controls](keyboard-navigation.md#guitarfreaks) are the same on both guitars. Holding purple on a plan for 1.25 seconds can charge immediately.
- **Style and lane** are shared at first. Use P2 red and green to move and P2 Start to confirm the highlighted choice. Use this method promptly to choose full GuitarFreaks before the Rookie tutorial starts.
- **Difficulty and part** are individual. At song selection double-tap yellow to change between Guitar and Bass. Double-tap blue to change difficulty. Use pink plus pick to open the chart grid and confirm each player's choice. Check the highlight and the GO mark. The loading screen shows only one chart. After a failed stage the game can suggest a lower difficulty. Check both choices before confirming again.
- **Settings** open with a double tap on pink at song selection. Edit one player's settings at a time. Use the guitar that opened the panel and double-tap pink again to finish.
- **Stage results** use the game's two-player layout when both guitar slots are active. The character stays behind the score panels. Solo play keeps the ARENA result screen.

## Verification

The DLL uses Spice2x's SDK for P2, routes the native player records through the shared prompts and selects split gameplay only with a second active player. The three menu music packs lack the Guitar+Bass stem. The menu uses their Guitar mix for those requests. Playable charts keep their original mixes.

Delta still contains the two result panels in `game_common_10` under `gdg_top03`. The game draws both panels, including the rank, skill, judgments and character. ARENA selects its cabinet type at boot and separately checks it during entry, gameplay and results. The patch keeps the ARENA cabinet type and selects the two-player layout only for the relevant screens.

The common layout expects four rotated quarters for the total-skill background. ARENA loads a whole disc under the same texture name. At result setup the DLL centers one disc and hides the other three after checking the four layers. The animated gauge still uses all its original quarters.

Use `gd-arena-fix.log` to check for `Guitar P2 SDK input ready`, the HUD slot, `expanded 1` at entry and the split gameplay layout. With smoothing above 60 Hz, **Record Next Song** should capture both Guitar chart clocks.

### Acceptance checks

| Area | Expected behavior |
| --- | --- |
| Solo and disabled mode | One credit, one active player and a centered lane. No P2 hooks with the switch off. |
| Login | Present different cards and sign in each player with their own PIN and plan. Verify both player flags in song selection. |
| Settings | Change speed for one player, close and reopen the editor, and check the other player's previous value. |
| Chart selection | Choose different parts and difficulties, including Extreme and Master. Both charts should follow the same song time at each player's chosen speed. |
| Gameplay and results | Verify simultaneous and isolated inputs, separate scores, both result panels and the transition to the next stage. |

For a repeatable clear, use **Patches → Autoplay** with two guests on a local server. Choose different charts so the two note totals can be checked against the results. Autoplay affects both sides and leaves score saving enabled. Turn it off and restart before using regular player cards.

### Local test results

The windowed test used 1280×720 at 120 Hz, two disposable cards on a loopback server and controller inputs through the Spice API. Both players entered their own PIN, confirmed Light separately and reached song selection. P1 set 1.0× and P2 set 2.0×. Both settings held for all three stages. The scores below are snapshots during short controller tests.

| Song | Player 1 | Player 2 | Input check |
| --- | --- | --- | --- |
| GHOST | Guitar Master 9.20 | Bass Extreme 6.20 | P2 alone changed the scores to 0 and 138. P1 alone then changed them to 25 and 138. |
| GHOST | Guitar Extreme 6.80 | Bass Master 7.70 | Simultaneous input produced 297 and 71. |
| For UltraPlayers | Bass Extreme 7.00 | Guitar Master 9.10 | After switching parts the scores reached 313 and 81. |

All three stages ended in failure after the short input checks. The game returned to the title sequence. The local server recorded one play and all three corresponding charts per card, including the instrument swap. Reversing the cards at the next login restored 2.0× in P1's settings and 1.0× in P2's.

Two Smart EA guests cleared 朧 with built-in autoplay. Both players received SS with their own judgment totals, max combo and song skill. Each rank appeared to the left of its skill panel. The game advanced to the second stage. The guest run did not test saving a clear to two cards.

| Player | Chart | Perfect / Max combo | Score | Song skill |
| --- | --- | --- | --- | --- |
| P1 | Guitar Extreme 6.00 | 496 / 496 | 1,397,000 | 120.00 |
| P2 | Bass Extreme 6.05 | 443 / 443 | 1,438,748 | 121.00 |

Smart EA guest runs also covered solo entry with the feature on and two guest players on different charts. A linked DrumMania session, physical controller and card hardware and live service behavior need separate validation.

### Two saved profiles on Asphyxia

The windowed game connected through Spice2x `-url` to a loopback copy of Asphyxia Core and the GITADORA plugin with an empty database. Two new test cards registered, signed in and completed a three-stage Light session using autoplay. Each profile saved one play and three chart records across two songs. Every chart saved 100.00%, SS, clear, full combo and Excellent. The plugin's chart records do not retain the raw point totals.

| Stage | First card | Second card |
| --- | --- | --- |
| Ater Regis -Alius- | Guitar Extreme 7.65 · 153.00 | Guitar Master 8.90 · 178.00 |
| ABSOLUTE R6 | Bass Extreme 6.80 · 136.00 | Bass Master 8.90 · 178.00 |
| ABSOLUTE R6 | Guitar Extreme 7.30 · 146.00 | Guitar Extreme 7.30 · 146.00 |

After restarting both processes and reversing the cards, P1 recovered 2.50× and 356.00 total skill. P2 recovered 1.50× and 299.00. A separate solo login with the first card showed 146.00 for ABSOLUTE R6 and MAX on both Extreme charts. The plugin's per-song `update` field for that card still referenced Bass at 136.00. Check the chart records and in-game display when investigating that field.
