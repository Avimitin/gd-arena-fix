# Graphics performance and video transfer

The main canvas uses the configured render resolution. The game uses
logical coordinates for layout. The plugin maps viewports, scissor and
clear rectangles and screen-space vertices to the canvas. Intermediate
and auxiliary surfaces retain their own dimensions. See
[native rendering](native-rendering.md) for the drawing path.

## Video playback

[Backgrounds](../src/graphics.cpp) and [shutters](../src/shutters.cpp)
use Media Foundation with a Direct3D 11 device manager. The decoder must
supply NV12 surfaces supported by the video processor. The processor
crops, scales and converts these frames into shared textures that the
game can open through Direct3D 9Ex.

[The transfer queue](../src/video_transfer.h) has three slots. The writer
publishes the newest ready texture and releases any unread frame it
supersedes. The reader keeps the current texture if no new one is ready.
After replacing a texture, the reader uses a Direct3D event query to
check that the GPU has finished using it before releasing its slot.
A failed query or a wait longer than one second reports an error.

If a custom video cannot be opened or decoded, the plugin keeps the
game artwork. Display Studio's format hint comes from the stream metadata.
The game checks device support when opening the video.

## Understanding frame time

The rate of Present callbacks measures how often the game reaches the
presentation hook. A video can have a lower frame rate and supply the
same texture for multiple game frames. Each enabled route also has its
own destination geometry and presentation work. Exclusive routes may
use a CPU transfer when the adapters cannot share textures.

Use [gameplay profiling](frame-profiling.md) to distinguish frame gaps,
video delivery and presentation time. [Output routing](output-routing.md)
describes the supported display paths.

## Developer tools

The optional graphics benchmark uses a hidden window. Its CMake target
requires testing to be enabled and is excluded from the default build.
Substitute the build directory and input video paths as needed.

```powershell
cmake --build build/release --target gd-graphics-benchmark gd-arena-fix-test
build/release/tests/gd-arena-fix-test.exe --benchmark-method-lookup
build/release/tests/gd-graphics-benchmark.exe (Resolve-Path gameplay.mp4).Path (Resolve-Path result.mp4).Path
ffmpeg -v error -f lavfi -i testsrc2=size=326x184:rate=30 -frames:v 1 -an -c:v libx264 -pix_fmt yuv420p loop-test.mp4
build/release/tests/gd-graphics-benchmark.exe --verify-loop (Resolve-Path loop-test.mp4).Path
```

The method lookup command measures virtual method lookup. The video
benchmark exercises frame delivery. The loop check compares frames read
back through Direct3D 9Ex across repeated playback of a one-frame clip.
