# Two local GuitarFreaks players

Delta `M32-007-2025122301` supports an experimental local two-player
mode on ARENA GuitarFreaks. It is off by default. Entry stays open to a
second player, and the game uses the split layout when both players join.
Solo play keeps the single lane. DrumMania is unaffected.

## Setup

1. In SpiceCfg bind both guitars separately. Assign **Guitar P2 Start**,
   all five frets, both pick directions and the wail controls. P2 input
   uses the Spice2x SDK v0 button interface.
2. In Display Studio open **Patches**, enable **Two-player GuitarFreaks**
   and **Enable keyboard navigation**, then restart the game.
3. Join at the title screen. P1 plays on the left and P2 on the right.

The corresponding settings in `gd-arena-fix.ini` are

```ini
[display]
ExperimentalGuitar2P=1
KeyboardNavigation=1
```

Both settings must be enabled. The environment variables
`GDMOD_ExperimentalGuitar2P` and `GDMOD_KeyboardNavigation` override
their respective INI values. To return to ordinary entry, turn off
**Two-player GuitarFreaks**, clear any override for that switch and restart.

## Joining and signing in

- **Cards** — Scan the first card and press **Purple + Pick** or **Start**
  on the guitar that should own it. Scan a different card on the same
  reader for the remaining side. The first player can continue entering
  their PIN while the other joins.
- **Guests** — Start with **P1 Purple** or **P2 Start**. A guest can
  also join on the free side after the other player signs in.
- **PIN entry** — Red and Green move up and down. Pick Up and Pick Down
  move left and right. Purple enters the highlighted key. The guitar
  grid has rows `1 2 3`, `4 5 6`, `7 8 9` and `CLR 0 00`. Each player has
  a separate cursor and masked digit count. The PC numpad serves the first
  waiting player, with P1 taking priority when both are waiting.
- **Play plan** — Each player selects a plan with Red or Green and
  confirms with Purple.

The native touch panel can shuffle its digits and switch pages during
entry. The patch copies its empty frame and keys, puts the keys in guitar
grid order and keeps that panel visible for the player still entering a PIN.
Card details and entered digits are excluded from the copy.

## Song selection and settings

Style and lane selection are shared. On the difficulty grid each guitar
selects its own part and difficulty for the same song. The orange outline
marks P1 and the purple outline marks P2. Both outlines appear when the
players choose the same chart.

Double-tap Purple on the guitar whose settings you want to change.
Only that guitar controls the editor until it closes. Each player can
adjust speed, reverse, judgement-line position and Hidden/Sudden separately.

The game has one ARENA settings editor. For P2 the patch temporarily loads
P2's options into it. When the editor closes, the patch restores P1's
active and saved options. Confirmed changes go to P2's playstyle and are
reapplied when the next stage opens. The game handles profile saving.
Guest settings last for the session.

## Gameplay and results

- Song confirmation and the in-game title show both charts in one row,
  P1 on the left and P2 on the right.
- Scores and judgement counts appear outside the lanes. Achievement rate,
  song skill and phase meters appear between the lanes. The optional
  **My Best** graph is unavailable in split play.
- Each life bar spans its lane. The speaker frame sits at the bottom in
  normal scroll and at the top in reverse. The judgement arrow follows
  the direction of travel. The hit flash follows that player's line.
- Both players follow the same song clock. Guitar audio pans toward each
  player's side during two-player play. Solo audio stays centered.
- The game shows both result panels with separate ranks, judgement totals
  and song skill. The patch hides the in-song skill graph during results
  so the character remains visible.

## How the split layout works

[The two-player hooks](../src/guitar_two_player.h) run the native ARENA
lane and HUD initializers for each player. The patch switches animation
controllers and player options for the second update. Each chart keeps its
own grade, hit, combo, gauge and phase state. The note projector reads the
corresponding player's judgement height before applying the game's
positioning curve. The game still handles chart timing and scoring.

The confirmation animation has a single chart slot. P1 uses that slot.
[The display code](../src/platform.cpp) captures P2's chart tile from the
selection grid before adding cursor outlines and releases the copy on a
device reset. During gameplay the two native HUDs supply their own digits.
Distinct layer priorities keep the shared title background behind both.

The split result screen uses the two panels under `gdg_top03` in
`game_common_10`. For the total-skill background, ARENA supplies a whole
disc where the common layout expects four quarters. The patch centers one
disc and hides the three extra copies. The animated gauge retains all four
quarters.
