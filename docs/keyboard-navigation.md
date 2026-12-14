# Single-monitor keyboard and instrument controls

Open **Key bindings** in Display Studio, check **Enable keyboard navigation**,
save and restart the game. The INI equivalent is `KeyboardNavigation=1`
under `[display]`. Studio loads the plugin automatically.
For a single Spice-managed window use `-gdalayout 1`, set `CustomRouting=0`
under `[outputs]`, and clear **Auto Show Subscreen** in Spice. Keep the
subscreen toggle bound for screens outside the preview. The plugin does
not require the Spice API or any card credentials.

## DrumMania

Enabling keyboard navigation also enables the drum controls. Use one
hit per action on login, PIN, style, lane, tutorial and settings screens
and in the volume panel. No drum action requires a hold.

| Drum input | Action |
|---|---|
| High tom / low tom | Up / down |
| Snare / floor tom | Left / right |
| Left cymbal | Back. In song settings this applies the changes and closes the panel. |
| Right cymbal | Confirm |
| Bass pedal twice at song selection | Open the native settings panel |

**A play plan can charge on the second hit.** Focus starts on Cancel.
Select a visible plan with the toms, then hit the right cymbal twice
within 0.6 seconds. A half-filled bar marks the first hit. Moving, switching
screens or losing focus cancels it. The left cymbal returns to Cancel.
Keyboard confirmation still requires a 1.25-second hold.

## GuitarFreaks

For [two local players](guitar-two-player.md), use P2's guitar for the second
sign-in. On the shared style and lane prompts, P2 Red and Green move the
highlight and P2 Start confirms. Each guitar can open its own song settings.

With keyboard navigation enabled, GuitarFreaks P1 also controls login.
Red moves up and Green moves down. Pick Up moves left and Pick Down
moves right, including on the shuffled PIN pad. Tap Purple (Guitar P1 P)
to confirm the highlighted target. Release and press again to enter a
repeated digit. This shortcut applies only to the custom login screens.
Style, lane and tutorial controls still use P + pick. Blue and Yellow
remain the Settings tab buttons.

**Payment can charge immediately after the hold.** On the play-plan screen
focus starts on Cancel. Highlight the intended row with Red or Green,
then hold Purple alone for 1.25 seconds. Releasing Purple early cancels
the hold. Enter keeps its independent keyboard hold.

## Shared keyboard controls and native shortcuts

| Screen | Controls | Native action |
|---|---|---|
| Start lit | Enter | Start |
| Waiting for a pass | Enter | Skip card and use the guest credit |
| Language at the pass prompt | Down, Left or Right, Enter | Choose a language. Up or Backspace returns focus to Guest. |
| Registration choice, first-play notice | Arrows, Enter | Move the cursor onto the visible native button and select it. |
| PIN | Numpad with Num Lock on, or arrows and Enter | Enter a digit directly or highlight it on the shuffled keypad. Correction and Cancel use their own keys on the keypad. |
| Player board | Enter | Skip |
| Play plans | Up or Down, then hold Enter for 1.25 seconds | Select the highlighted row. **A plan can charge immediately.** Focus starts on Cancel. |
| Play style and lane | Left or Right, then Enter | Choose the outlined card |
| Rookie tutorial | Enter or Backspace | Next or previous page |
| Music selection | Native controls | Use the main list. The touch song browser stays hidden. |
| Song settings | Double-tap the bass pedal on drums or pink on Guitar P1 | Open the original settings panel and demo. Keyboard arrows and Enter operate the panel. Backspace applies and closes it. |
| Score result | Native controls (pink + pick up/down on guitar) | Use the game's confirm and skip controls. The mod leaves the score unobstructed. |
| Headphone volume | V at Start, guest entry or song selection | With the native headphone button enabled, choose master volume or balance with Up or Down and a side with Left or Right. Press Enter to adjust. V or Backspace closes the panel. |
| During a song | Hold R+T or J+K for 1.25 seconds | Restart or end the song. The original button appears during the hold. The game decides whether the button is enabled. Release early to cancel. |
| Premium Free at music selection | Hold S+H | End timed play. Release early to cancel. The game can still offer one last song. |

## Rebinding

Select a binding, press one key or two together, and release. Esc cancels
capture. The × button disables an action. **Restore default keys** resets
the bindings and leaves the enable checkbox alone. Save and restart.
The editor checks duplicates and conflicts such as S with S+H. It cannot
detect Spice or controller assignments. Keep Test and Service in Spice.

In the INI, use letters A–Z, digits 0–9, F1–F12, Left, Right, Up, Down,
Enter, Backspace, Shift, Space, Tab, Home, End, PageUp, PageDown, Insert
or Delete. Examples include `KeyVolume=V`,
`PremiumExit=S+H`, `KeyRestart=R+T` and `KeyEndSong=Off`. The shipped INI
lists all 10 names. A missing key uses its default. Invalid values and
later conflicting entries are disabled in the plugin's binding order.
Premium exit waits 650 ms before starting the native hold check.
At 120 Hz the native check took about half a second.

## Scope

The mod reads the active entry and selection controllers. It draws borders
over the original Main cards and copies live regions from the 800 × 1280
SMALL render target for the keypad, plans and other controls. With Num Lock
on, pressing numpad 7 enters digit 7 wherever it appears on the screen.
Overlapping PC numpad keys are processed in press order. The plugin discards
pending presses on focus loss or a panel change and does not save the PIN.
The keyboard needs game focus and a fresh press after a transition.

Tested on GuitarFreaks Delta M32-007-2025122301 at 3840 × 2160 and 120 Hz
with one Spice-managed window. The guest path, returning-card sign-in,
10-minute Premium Free, Rookie tutorial, full style, lane selection and
exit chord were exercised. Keyboard checks included changing
the pass prompt language, speed, lane type and Detailed Risky setting,
applying settings and reopening the panel, master
volume and balance with the Spice Headphone input, restarting a song,
ending it early, and refusing restart after Premium Free expired.

At 1280 × 720 in a windowed GuitarFreaks session, Spice P1 inputs
confirmed Skip and the registration choice. On the new-card PIN pad,
Green and Red moved down and up, and Pick Down and Pick Up moved right
and left. PC numpad entry worked for registration, confirmation and
returning-card login across three different shuffled layouts, including
overlapping presses released in reverse order. The returning-card
keypad and payment hold still need live guitar checks. Other payment layouts,
reauthentication, event screens, DrumMania and custom output routing
also need live checks. Fixed plan positions can focus an unavailable
or empty row. Only confirm a visibly highlighted plan.
