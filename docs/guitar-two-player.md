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
- **Player settings**. Each player uses the game's own settings editor. The shared editor loads the requesting player's options. When P2 closes it, the patch restores P1's active and saved settings, updates P2's playstyle and reapplies edited fields at the next stage. The game handles saving to each card. Guest settings last for the session.
- **Song confirmation**. The jacket and song text stay in the game's title panel. The original difficulty artwork shows P1's chart on the left and P2's on the right, both before and during play.
- **Gameplay**. Each player has a copy of the ARENA lane and HUD. Scores and judgement counts sit outside the lanes beside the thinner vertical indicators. Each life bar matches the lane width. The original speaker frame sits at the bottom for normal scroll and the top for reverse. The judgement arrow points in the direction of note travel. Achievement rate, song skill and phase meters sit between them. The game still calculates each note's position, including reverse and adjustable judgement lines. The song clock and title are shared.
- **Stereo audio**. The guitar pan hooks send P1 to the left and P2 to the right when both players are active. Solo stays centered.
- **Skill Meter**. The optional My Best graph remains unavailable in two-player mode. The song skill readouts are separate.
- **Stage results**. Both players use the game's two-player result panels. The in-song skill graph is hidden so it cannot cover the character. Solo keeps the ARENA result screen.

## Implementation

`guitar::configure` and `guitar::register_extra_hooks` install the entry, selection, gameplay and result hooks in `src/timing.cpp`. The dual layout uses native chart projection and scoring. Delta's ARENA renderer stores a single set of animation controllers. The patch runs its initializer for each player and switches the active controllers and relevant option fields during P2's visual update. Each player's judgement, hit effect, life, combo and phase meter use their own state. P2's note projector reads P2's line height before applying the game's normal positioning curve.

The confirmation animation has one difficulty label. The DLL keeps P1's label in that animation and copies P2's original chart tile from the selection grid before adding cursor outlines. It discards the tile on a device reset. The in-song title uses the two native HUDs' own animated digits. The two layers have distinct draw priorities so the shared title background sits behind both labels.

The PIN screen reuses the empty frame, header and key tiles from the touch panel. The patch orders the shuffled keys for guitar input and holds the panel in memory across page changes. It excludes the card information and input fields from that copy. The prompt, cursor and masked digit count come from each player's current entry state.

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
| Settings | Move P2’s judgement line and change speed and shutter. Reopen settings on the next stage and verify that P1’s values are unchanged. |
| Reverse | Set reverse and an offset on only one side. Verify the downward arrow, hit flash and note position at the lower line, and check the speaker and combo clear the lane. Swap sides and repeat. |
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

### Independent ARENA lanes and settings

A second three-stage Light test used two freshly registered local cards with different speeds, scroll directions and judgement positions. The players swapped instruments on stage two and played different guitar charts on stage three. All six chart records saved with 100.00%, SS, clear, full combo and Excellent under the expected profiles.

| Stage | First card, normal scroll | Second card, reverse scroll |
| --- | --- | --- |
| 23 -twenty three- | Guitar Advanced 4.95 · 99.00 | Bass Extreme 6.55 · 131.00 |
| Alternative Tactics, Second Urgent Issue | Bass Advanced 4.50 · 90.00 | Guitar Extreme 7.50 · 150.00 |
| Artisan | Guitar Extreme 7.30 · 146.00 | Guitar Master 9.30 · 186.00 |
| Total skill | 335.00 | 467.00 |

The first card saved speed 2.0×, judgement offset 0 and shutter-in 0. The second saved 3.0×, reverse, judgement offset +87 and shutter-in 12. After restarting the game and server, swapping the cards restored 467.00 skill on P1 and 335.00 on P2. Without opening the options menu, P1 played in reverse at 3.0× with the shutter and lower judgement line. P2 played at 2.0× with the default upper line.

The title regression check used Artisan with P1 on Master 9.30 and P2 on Extreme 7.30. In one run P2 confirmed first and played in reverse. In the other P1 confirmed first and played in reverse. Both levels appeared on the confirmation screen and in all 12 sampled gameplay frames per run. At 1280×720 the reverse arrow pointed down at y=531 and the normal arrow pointed up at y=156. The speaker frame followed each player's scroll direction. The PIN check covered two simultaneous keypads and P2 continuing after P1 advanced.
