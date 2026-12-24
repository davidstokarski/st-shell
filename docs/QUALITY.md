# Quality bar & verification

"Done" means verified, not "it compiles". Before reporting a change as finished:

## Audio
- Plugin test app passes (ST Sat: `build/tests/StSatPluginTests_artefacts/Release/StSatPluginTests`):
  every mode/style/band count/oversampling factor, odd block sizes (1, 7, 63, 64, 65, 333, 2048), state round trip,
  bounded output, no NaN/Inf, CPU print.
- DSP unit tests for anything new (shell: `st_dsp_tests`, `StModTests`, `StReverbTests`). `StShellTests` covers what every
  plug-in shares around its sound: saving on any thread, undo, presets, header, prompts, typed values (`--only save,undo`).
- State, presets or undo touched: the restore test under both sanitizers, each in a build folder of its own (nothing but the checks
  in the output = clean): `cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DST_SHELL_BUILD_TESTS=ON
  -DCMAKE_CXX_FLAGS=-fsanitize=address -DCMAKE_OBJCXX_FLAGS=-fsanitize=address -DCMAKE_C_FLAGS=-fsanitize=address`, then
  `StShellTests --only arrival,restore --seconds 20`; the same with `thread`. Read a new part of the state in the window? Add it to
  the test's `Rich::look()`.
- `auval -v aufx <PluginCode> StAu` → `AU VALIDATION SUCCEEDED`.
- No allocation/locks on the audio thread (review the diff with that question in mind).
- Latency reported to the host equals the engine's latency for every mode.

## Windows and Linux
- The repo's "Windows" and "Linux" workflows are green for the branch, and their `test-results` pictures look right
  (WINDOWS.md, LINUX.md).
- Code that differs per platform (menus, files, processes, native windows) was exercised there, not only on macOS.

## Visual
- Render snapshots: `StSatPluginTests --snapshot <dir>` writes PNGs at 2x for several presets, scales and popovers.
- Website videos: `modules/st_shell/testing/st_video.h` (test tools only, never in a plug-in build) renders use-case
  clips of a plug-in's real editor: a synthesized mix (or MIDI) plays through the processor in real time while a
  scripted pointer drives the components' own mouse handlers, frames piped to ffmpeg. Each plug-in keeps its scenes
  in its test tool (`--video` / `--usecases`, see its CLAUDE.md).
  Add a job for every state you touched (see `tests/PluginTests.cpp`: `Snapshotter::Job` with `setup` / `afterOpen`).
- Open the PNGs and check against DESIGN.md §8: overlaps, clipped shadows / dark corners, hard line ends, truncated
  text, misaligned captions, stale state (e.g. a control visible that shouldn't be).
- Check 75% scale too.

## UI performance
- Display repaints only when something changed; animation via `FrameClock` (display rate, or ≤60 fps when capped),
  advanced by `dt` so motion has the same speed at 60 and 120 Hz.
- Static parts cached (`setBufferedToImage`), backdrop cached.
- Heavy work (blur images, path building for static things) cached and invalidated on change.

## Interaction
- Every control: drag, shift-drag, double-click entry, cmd-click reset (`testing/st_gestures.h` runs both on the whole editor), wheel, right-click menu (native), undo/redo.
- Popovers: ×, Esc, reopen shows the correct state.
