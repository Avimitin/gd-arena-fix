# GITADORA Delta touchscreen inventory

Target build `M32-007-2025122301`, matching the SHA-256 in [game_profile.h](../src/game_profile.h).
This is a static inventory for single-monitor design. It covers the game DLL,
the base AFP archives, and localized button labels. No live playthrough or
paired Main/SMALL captures were used. Screen order varies with mode and player
data. Each row describes a condition to check, not a step every player sees.

The game draws CENTER and SMALL independently. **No native scene ID tells us
whether a panel placed over Main will obscure useful content.** The common
controls persist across scenes, and several important prompts share the song
selection controller. Treat an active prompt separately from the underlying
screen. Loading an archive alone does not establish visibility.

The 40 keys below identify panels, shared controls and candidate conditions
for discussion. They do not count unique screens. The review used the 81
scene records found by the project's descriptor scan, the selection state
table, IDA cross-references and the 15 base AFP archives ending in `_s.ifs`.
The tables mark asset-only findings and unresolved conditions explicitly.

Addresses below are hexadecimal RVAs relative to `gdxg.dll` at preferred
base `0x180000000`. Scene IDs are hexadecimal. Entry message numbers, entry
panel numbers and selection states are decimal. IDs can repeat across tables.

## 1. Shared controls and attract mode

| Key | When | What SMALL provides | Evidence |
|---|---|---|---|
| A1 | A warning, loading transition or touch feedback animation runs | Caution layer, transition, background and touch effects. No independent action identified for these layers | `1F6BE0` loads `top_s`, `transition_10_s`, `top_bg` and `top_touch` |
| A2 | Attract controller in `0x16–0x1C`, including title/demo | Shared Start button. Enabled when `/coin/start_light > 0` and the first byte returned by `233B90` is nonzero. Disabled otherwise, hidden outside that range by this controller | `1E2F60`, `1E22E0` |
| A3 | An owning scene enables the common action or Back button | Context-dependent Start, Skip, Next, return to music selection or Exit Game. A visible button can be disabled | `1F6BE0`, `239970`, `239B50`, `239BC0`, `239C40`, `239D10` |
| A4 | Volume control is available and expanded | Master volume, play/BGM balance, arrows and sliders. The open panel can block underlying input | `1FC870`, `1FD700`, `33F260`, `3B3500` |
| A5 | Stage or timed mode is active | Stage, countdown and Premium Free time. Hold to exit when the Premium Free control is enabled. Selection and customization poll it | `26E750`, `26DE30`, `33F260`, `252010` |

The common action object is at `0x182EFA648` (preferred VA). Its state at
`+4` is 0 hidden, 1 disabled or 2 enabled. The hit clip is at `+0x18`.
The action label and underlying scene determine what pressing it does.

## 2. Entry, card and session

Scene `0x1F` updates at `2400F0`. Dispatcher `2C7070` maps entry messages to
panel IDs via `2C4F10`. The active panel is the low DWORD at `0x182F4A200`
(preferred VA). Its neighbouring enable byte and the interaction gate at
`0x182F4A2C8` also matter. Button paths and counts come from `603660`
and `6036BC + 4 × panel`. A message may also change text on an existing panel.

| Key | Entry message → panel | When | What SMALL provides |
|---|---|---|---|
| E1 | 7–10 → 10 | Entry transition before the card prompt | No per-panel button registered. Exact visual remains unverified |
| E2 | 11–12 → 01 | Waiting for an e-amusement pass | Card instructions and Skip for guest play. Card reading remains external |
| E3 | 14 → 02 | Checking a pass | Waiting, confirmed, failed or busy status. Messages 13 and 15–17 also update text. No per-panel button |
| E4 | 18–21 → 03 | Registration or transfer offered | Sign up or transfer |
| E5 | 66 → 04 | Existing card information shown | Card number and Skip. Check held-contact behaviour |
| E6 | 57 → 05 | Agreement requested | Yes / No |
| E7 | 22 → 06 | Creating or confirming a new PIN | Digits, correction and Cancel. Same panel also displays validation feedback |
| E8 | 40 → 07 | Newly registered card information shown | User code and Skip. The game also checks a sustained press |
| E9 | 41 → 08 | Existing pass requires PIN verification | Digits, correction, Cancel and status feedback |
| E10 | 48 → 09 | Player board shown on Main | Skip on SMALL. The paired Main routine handles name, title and skill fields |
| E11 | 74–75 → 11 | First-play-free notice for eligible registrations | Skip |
| E12 | Across entry panels | Language controls enabled | Japanese, English and Korean. The panel transition disables the language group for 10 and 11 |
| E13 | Session option enabled during entry | Session cancellation offered or completed | Session Cancel and cancelled status. Verify availability for GF and DM separately |

Useful checks include `2C3F90` for presses, `2C3C70` for held contacts,
`2BFDE0` for the hold counter, `3C5C00` for the player board,
`3C9A90/3C9DA0` for language controls and `2C6280` for session input.

## 3. Payment, events and guided play

| Key | When | What SMALL provides | Evidence |
|---|---|---|---|
| P1 | The entry flow offers play plans or tickets | Standard, Light, Premium Free 15 or 10 minutes, trial variants and ticket choices. The enabled subset depends on the cabinet and payment state | `2C0A70 → 3C7FE0`, `afp_paseli_10_s` |
| P2 | PASELI requests confirmation, authentication or reauthentication | Amount/balance, Yes/No, password keypad, correction and cancellation when offered | `1FA6D0`, `385700–389330` |
| P3 | Check-in, consumption or subsequent-play eligibility changes | Payment progress, messages and any acknowledgement. Verify which states require input | `paseli_checkin`, `paseli_consume`, localized reauthentication labels |
| M1 | Major event scene `0x37` is scheduled | Event corner and character choices, points/rewards, draw quantity, confirmation and continuation where enabled | `246630`, `247720`, `2D4BA0`, `3D06E0` |
| M2 | Tutorial scene `0x38` enables its common action | Advance or skip a tutorial phase. Main carries the demonstration | `24D140`, `24DA60` |
| M3 | Selection enters state 3 | Guitar or Drum Rookie, Middle or full GuitarFreaks/DrumMania. Includes a tutorial branch | `33D6A0`, `3F62C0`, `33D5F0` |
| M4 | Selection enters state 4 | Approach, Vertical FULL or Vertical XG lane. The full-style choice at index 2 leads here. Other choices go to state 7 | `33D2F0`, `33D280`, `3F7640` |

The selection initializer uses the owner byte at `+0x24` to choose state 3
or 7 on the normal branch (`33EE66`). This depends on player/mode flags.
Do not assume all new players or all guests receive the same prompts.

## 4. Song selection and the panels opened from it

The selection descriptor at `7D9A00` has ID `0x3A`. The wrapper at
`3D1780` also calls `33F260`. Use the active controller and substate to
distinguish these screens. The controller table at `8C2D30` has 15 triples.
The state index at owner `+0x48` differs from the input mode at `+0x78`.
At `33F319`, mode 0 first runs `2FECE0` and reloads the mode. The test at
`33F328` skips the touch handler for modes 0 and 4. Other modes can call
`2FD190` if the touch object exists at `+0x3EBC38` and the volume overlay
does not block it. Cases 4–9 below refer to the separate touch object's
local state at `+0x5708`, sampled at the start of `2FD190`. State 0 or a
missing receiver at `+0x5690` returns immediately. A separate flag at
`+0x568A` waits for release before accepting another contact.

| Key | When | What SMALL provides | Evidence |
|---|---|---|---|
| S1 | Ordinary browsing | Jacket grid, scrolling and song selection. Main has its own list sharing the movement controller | `2FD190`, `303D80`, `3049A0`, `3DBE20` |
| S2 | Category, folder or sort opened | Separate lists, scroll controls, order choices and folder opening | `2FA2F0`, `2FD190` cases 4–6 |
| S3 | Song details or chart choice open | Info, BPM, note breakdown, skill/rank, favorites, GF guitar/bass or DM difficulty and confirmation. Available charts vary by style | `311130`, `2FA2F0`, `2FD190` |
| S4 | Player Data opened | Play data, clear data, skill targets and HOT ranking. Some entries link back to song selection | `2FD190` case 7, `2CFDE0`, `321E00` |
| S5 | Event opened | Event pages, challenge progress, jump targets and event-specific choices. Contents depend on event availability | `2FD190` case 8, `2D04E0`, `3236D0`, `325870`, `3282F0` |
| S6 | Character opened | Left/right character selection, Off and OK | `2FD190` case 9, `3425D0`, `afp_character_10_s` |
| S7 | Settings opened, customization scene `0x3B` | Pages, toggles, sliders, defaults, OK and play-style/lane restrictions | `252E90`, `2F3E20`, `2F6730` |
| S8 | Drum pad calibration available within customization | Cabinet/personal settings, pad selection, hit-strength feedback and adjustment | `3E1730`, `3E4890`, localized custom labels |
| S9 | Ticket, LONG song or DX target dialog requested | Yes/No and two- or three-choice variants. Both Main and SMALL contain related dialog assets | `2FCD40`, `3E9C40`, `3E96D0–3E9890` |
| S10 | Search and Filter assets present | Both initialize to `off` at `2FAB1E` and `2FAB5F`. No active path confirmed. Exclude from required keyboard coverage pending evidence | `2FA2F0`, `afp_select_music_10_s` |

The six `top00–top05` roots are loaded together. They do not imply six
mutually exclusive menu states. S1 is the strongest candidate for a hidden
panel. S2–S9 each need an independent check for Main equivalents.

## 5. Gameplay, results and exit

| Key | When | What SMALL provides | Evidence |
|---|---|---|---|
| G1 | Live play enables the game panel | Speed, shutter IN/OUT and target-line position. Some settings are unavailable for the current lane | `2899A0`, `2B5B32`, `3B2C10`, `3B3500` |
| G2 | Game panel live and action not switched off | Restart or End midway. Verify the allowed modes before assigning any shortcuts | `3B3C80`, `3B3500` |
| R1 | Stage result or summary enables the common action | Advance through result phases. Main owns the detailed result graphics | `3ADCA0`, `3AF420 → 3AED40` |
| R2 | Record scene `0x43` opens a continuation or reward phase | Shared advance/skip. Player Data and Event can reopen here through the same handlers as S4/S5 | `25E5C0 → 25CD20`, state 13 → `25BCD0 → 34D640` |
| R3 | Closing, card removal or return to title | No separate touch menu confirmed. Watch for common prompts, payment messages and the return of A2 | `261740`, `261DA0`, `1E2F60` |

The gameplay panel starts disabled. `2B5B32` enables it on a guarded path.
`3B3500` returns immediately if the byte at `0x1B04C2D80` (preferred VA)
is clear. The presence of a game surface alone is insufficient.

## 6. Operator menus and coverage limits

Test mode uses separate pointer helpers. The service menu, screen/color,
ROM, IC card, audio, game, standalone/session, shop/name, display, time,
coin, network, language, factory, system and license pages reference them.
The touch panel check and calibration paths include `29C5B0` and `29C890`.
These need separate operator coverage. The presence of a pointer helper
does not establish a distinct SMALL image for every page.

The installed `afp_shutter_10_s` and `afp_test_s` archives have no confirmed
dedicated filename reference in this DLL. The shared transition layer is
referenced. No separate interactive panel was established for session
handshake, battle matchmaking, a network wait or the KAC record sequence.
Indirect calls, regional variations and server-controlled events remain open.

For live verification, record the Main/SMALL pair, scene and substate,
enabled controls, timeout and the action that exits each row. Cover GF and DM,
guest and card, fresh and returning player, paid and free play, session,
Premium Free, and a multi-stage run. Mask names, card numbers, balances
and PINs. Leave unknown prompts reachable until their actions are accounted for.
