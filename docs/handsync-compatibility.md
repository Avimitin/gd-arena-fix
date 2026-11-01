# Community handsync compatibility

The `delta_handsync` profile accepts this exact community-modified image:

```text
7399720efd45975c09d396e092f4a96cf8e2f2df2e9c946a30d2b6ecb84e4142
```

It shares the stock M32-007-2025122301 address table through `profile_variant`
in `src/game_profile.h`. Other modified images still require their own review;
the filename does not establish compatibility. No instruction guard is relaxed.

Compared with the supported stock image, 1,494 bytes differ in 38 regions.
The PE headers, imports, resources, relocation and unwind tables are identical.
IDA shows changes to the stand-alone settings menu, GuitarFreaks judgment
dispatch, custom routines occupying part of the input-check renderer, and two
per-player window values in `.shared`. The custom menu displays `HANDSYNC` and
a window in ticks/milliseconds. These changes are retained as supplied.

All 490 existing guarded instruction sites are unchanged. The native fixture
passes for this image at 60/120/144/240 Hz and confirms that all 1,494 modified
bytes remain intact after our hooks are installed. To repeat that check:

```powershell
.\dist\gd-arena-fix-test.exe --verify-image 'C:\path\to\gdxg-handsync.dll' 1 120 2 1 1 'C:\path\to\stock\gdxg.dll'
```

This verifies hook compatibility and exercises the existing timing/rendering
fixtures. It does not validate the community judgment algorithm, execute its
custom judgment path, or replace an in-game handsync check.
