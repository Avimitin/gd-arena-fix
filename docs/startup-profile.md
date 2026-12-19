# Fast startup on Delta

Enable **Patches → Fast startup** in Display Studio and restart the game.
The corresponding setting is `FastStartup=1` under `[display]`. It defaults
to off. Fast login is a separate option.

## Loading resources

The game queues resources and advances their loading state on the game
thread. Fast startup lets the game process more than one ready entry per
update. It keeps the original loading order.

- The texture loader batches selected common, event, credit, jacket and
  Japanese interface groups. A batch stops at completion, an unexpected
  index change, 64 entries or a 4 ms budget.
- During resource initialization the patch calls the queue service and
  event handler again while they make progress. When the queue drains,
  the game's group controller can register a completed group and submit
  the next one. The early e-amusement phase services the queue separately.
- A pending read that makes no progress gets one short retry. A queue
  change, error, phase transition, stall or the 16 ms work budget returns
  control to the game. Both budgets are checked between calls, so a single
  call can take longer.

The patch also skips the game's separate jacket archive preloading call.
The normal texture loader still processes the `IMG_JKB` jacket groups.

## Session and device setup

On a standalone cabinet, the session settings request starts a wait that
can overlap reader checks, data retrieval and local loading. The patch
continues calling the native session handler. When the elapsed-time hook is
available, the handler reaches its completion threshold after three seconds.

If a peer is already present, the game keeps its original startup sequence.
If a peer appears during the wait, boot progression pauses until the
session handler finishes. The final game-mode transition also waits for
that handler. The game retains control of network responses and errors.

Device setup advances through ready states and yields at a pending poll.
The patch shortens the coin setup delay and removes the extra hold after a
successful reader check. A missing optional `/dev/raw/testmode_check.bin`
uses a shorter retry delay. Other file errors keep the original delay.

## Font cache and fallback

The glyph cache at `%LOCALAPPDATA%\gd-arena-fix\glyphs-v1.bin` stores
grayscale glyph bitmaps and metrics. Its key includes font and style,
device scale, code page and character. The game builds the atlas and GPU
resources. Missing or invalid cache data falls back to Windows GDI.
Deleting the file while the game is closed forces a rebuild the next time
the cache is enabled.

The patch checks the supported game instructions before installing hooks.
A failed base check disables Fast startup. Additional checks guard session
overlap, queue processing, the font cache and jacket preloading separately.
The log records which paths are active. Turning Fast startup off restores
the original loading path and leaves the glyph cache on disk.

The loading rules are in [startup.h](../src/startup.h). The hooks and
compatibility checks are in [platform.cpp](../src/platform.cpp).
