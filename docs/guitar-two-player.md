# Two local Guitar players

This experiment is off by default. Use a local test setup with two guest credits. **A single Start tap enrolled both guests and consumed both test credits when two were available.** Independent opt-in for each player is unverified. Avoid using the experiment for paid play.

Set `ExperimentalGuitar2P=1` under `[display]` in the plugin INI, or set `GDMOD_ExperimentalGuitar2P=1` for one launch. Restart the game. Setting it to zero and restarting restores native behavior. Separate P2 bindings alone may be insufficient on J33I. See the live test below. Keyboard navigation still targets the first player's menus.

The log should contain `Experimental Guitar 2P` with `expanded 1` during entry. This verifies the slot calculation only. To check both chart renderers, enable smoothing above 60 Hz and use **Record Next Song**. Check the CSV for both `Guitar P1 clock` and `Guitar P2 clock`.

## Implementation and tests

For the supported Delta image, the entry hook removes the single-slot choice for ARENA Guitar when the prior restriction was clear. The game computes its own count and initializes the players. The experiment leaves the cabinet ID, credentials, credit processing, judgment and session networking unchanged.

When the second Guitar slot is active, the experiment selects the native split layout in the gameplay state after the game has copied the player flags. The two lane passes also need a separate branch selection because the ARENA compositor otherwise draws a single lane. Some HUD elements still use the ARENA positions. The machine class stays unchanged. Native setup selects the normal ARENA layout at the next initialization.

The isolated game-image test executes the original slot calculation before and after installing the hook at 60 and 120 Hz. It checks the native origins at 285 and 953 for two players and 619 for solo P1, plus the corresponding perspective calculation. DrumMania retains a single slot.

## Local Smart EA test

An offline guest run on the supported Guitar image used a temporary test build that tapped the touch menu while the window was hidden. The normal build does not include that automation. Both player flags were active and both lanes and note streams appeared in Rookie Basic. The first song recorded 3,108 chart clock samples per player with no dropped profile events. Both players remained active on the second song. An earlier build exited during gameplay before the lane artwork change. The cause of that exit is unknown.

The score and gauge still use the solo layout and overlap the lanes. The note bars can extend past lane boundaries. Treat this as a rendering and entry experiment.

Spice reported the injected P2 fret and pick buttons as pressed. Only P1 produced a visible fret response. The game log reported COM1 on J33I. The local Spice2x reference source in `games/gitadora/j33i.cpp` builds the 0x012F status from P1 controls only. Check the installed Spice build and the game's second input path before assuming that a P2 binding reaches gameplay.

Independent input, player judgments, separate results and a linked three-person session with DrumMania remain unverified.
