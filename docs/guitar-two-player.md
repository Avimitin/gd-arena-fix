# Two local GuitarFreaks players

Arena Fix has an experimental two-player mode for Delta `M32-007-2025122301`. Keep it on a test setup until you have verified your controllers, login and results. The setting defaults to off. DrumMania keeps its usual single player.

## Setup

1. In SpiceCfg bind both guitars separately, including **Guitar P2 Start**, the five frets, both picks and the wail controls. Use a Spice2x build with SDK v0 button support. Assign P2 Start its own button.
2. In Arena Fix open **Patches** and turn on **Two-player GuitarFreaks** and **Enable keyboard navigation** in the same tab. Both toggles are required for any display. Restart the game. The INI equivalents are `ExperimentalGuitar2P=1` and `KeyboardNavigation=1` under `[display]`. For one launch use `GDMOD_ExperimentalGuitar2P=1` and `GDMOD_KeyboardNavigation=1`. Both `GDMOD_` overrides use the same setting names as the saved switches. Saving the config with **Keyboard Navigation** off leaves that switch off, warns, and disables the two-player hooks and P2 SDK.
3. Enter the game directly from title (`ExperimentalGuitar2P` admits two-player entry unconditionally on ARENA GuitarFreaks when the split HUD slot is loaded—no 1s **P2 Start** hold toggle is needed).

Turn off the switch and restart to remove the two-player hooks. If you set `GDMOD_ExperimentalGuitar2P`, clear it or set it to `0` because it overrides the saved switch. With the feature off, the DLL skips P2 controller registration, keeps navigation on P1 and leaves the original entry, gameplay and result screens in place. Autoplay and keyboard navigation have separate switches.

## Playing together

- **Side selection**. Scan the first card and press **Purple + Pick** on the guitar that should own it. P1 is left and P2 is right. Scan the other card on the same reader while the first player enters their PIN. The second player gets the remaining side automatically.
- **Entry**. The game supplies the background, profile textures and matching touch-screen artwork. Each guitar has its own cursor. The shared touch screen may be on a different page, in which case the other player sees a short status or selected option. The native touch keyboard can shuffle its digits. Follow the guitar key indicator and use Red/Green for up/down, Pick Up/Down for left/right and Purple to enter the key. The guitar layout is 123, 456, 789, CLR/0/00. On PC the numpad targets the first waiting PIN with P1 priority, and the four masked marks are independent.
- **Purchase**. Move with Red/Green and confirm with Purple. The focus border follows the native control positions, including Cancel at the bottom in credit mode. A ready player can wait for the other side.
- **Two guests**: Press **P1 Pink** (slot 0 first) or **P2 Start** (slot 1 first) as normal, or finish card #1 then press Start on the remaining side for guest.
- **Style and lane**: Shared via `navigation::update`. Use P2 red/green/Start or P1 controls.
- **Difficulty and part (`guitar_diff_input` + `song_select_update` hooks)**: Per-player isolation feeds only P1 inputs to slot 0 and only P2 inputs to slot 1, masks `0x63` / cabinet directional bits when holding **Pink**, debounces the first entry frame from the song list, and draws **P1** (orange) and **P2** (purple, inset if sharing a cell) borders and badges over the native 2×4 difficulty grid.
- **Settings (`DoublePurpleTracker`)**: Double-tapping **Pink** on P1 opens **P1 Settings** on the left (`30..630`, orange border); double-tapping **Pink** on P2 writes `guitar_gesture_p2` (`1` open / `12` close) and opens **P2 Settings** on the right (`1290..1890`, purple border). Non-owner frets, presses, and cabinet bits are muted while open, and P2 held/presses are mirrored to drive the native options widget.
- **Gameplay HUD & Stereo L/R audio**: `hud_clip_fix()`, `sprite_scissor_clip_hook`, `sprite_scissor_set_hook`, and D3D9 `set_scissor_rect` enable `D3DRS_SCISSORTESTENABLE` cleanly to clip the native guitar `gdg_gauge_gfm` and `gdg_gauge_effgf00` tracks inside each excitement gauge. They keep their original colors, driven by each player's life. Hooking `guitar_audio_pan_checks` splits P1 Guitar/Bass Left (`pan=1`, bus `4`) and P2 Guitar/Bass Right (`pan=127`, bus `5`) when both players are active, while keeping solo play centered.
- **Skill Meter**: The native Skill Meter remains unavailable with both players active, even when **My Best** is selected.
- **Stage results**: Uses the game's two-player layout when both guitar slots are active (`split_result`). Solo play keeps the ARENA result screen.

## Hook registration (`src/timing.cpp`)

`guitar::configure(inline_hooks)` registers all `InlineHook` sites (including all 19 `guitar_audio_pan_checks`). Additionally, `src/timing.cpp` should call:

```cpp
guitar::register_extra_hooks(p, scenes, inline_hooks);
```

which registers the `DiagnosticHook` entries for `p.guitar_diff_input`, `p.song_select_update`, `p.sprite_scissor_clip`, and `p.sprite_scissor_set` when `config.guitar_two_player` is enabled.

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
