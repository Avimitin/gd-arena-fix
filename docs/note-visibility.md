# Note visibility

## What controls the image

The game controls note positions, hit timing and Hidden/Sudden visibility.
**Note smoothing** changes the visual song position used when the game
draws notes. See [note timing](note-timing.md) for the timing rules.

**Note skins** in Display Studio replaces the artwork for selected lanes.
The **Hit effect** setting changes the flash at the judgement line.
The two settings are independent. Clearing a file path restores the
corresponding game artwork on the next launch. See
[note skins and hit effects](config-gui.md#note-skins-and-hit-effects).

The plugin draws the main canvas at the selected render resolution.
Output routing can scale that canvas to the destination rectangle. The
desktop resolution and the signal sent to a display can also differ.

## Checking dim output

If the entire image, including the Spice overlay, changes brightness when
the game gains focus, check the active display mode and HDR setting.
Windows manages the display's HDR state. Arena Fix does not set it on
launch. Borderless mode keeps the desktop display mode.

If only the notes look faint, check the selected note skins and the
player's Hidden/Sudden settings. A change in apparent brightness during
motion alone does not identify where the change occurs.

## Diagnostics

Set `Diagnostics=1` under `[display]` and restart. The log reports note
alpha, the speed scalar and visibility flags. With the game focused, press
**Ctrl+Shift+F8** to save a pair of images beside the DLL.

| File | Contents |
| --- | --- |
| `notes-*-canvas.bmp` | The game's main render canvas |
| `notes-*-output.bmp` | The physical backbuffer before presentation |

The captures show the pixels at two stages of rendering. They cannot
measure brightness at the display or motion between frames. Reading the
surfaces back from the GPU can briefly pause rendering.
