# Quality bar & verification

"Done" means verified, not "it compiles". Before reporting a change as finished:

## Audio
- Plugin test app passes (ST Sat: `build/tests/StSatPluginTests_artefacts/Release/StSatPluginTests`):
  every mode/style/band count/oversampling factor, odd block sizes (1, 7, 63, 64, 65, 333, 2048), state round trip,
  bounded output, no NaN/Inf, CPU print.
- DSP unit tests for anything new (shell: `st_dsp_tests`, `StModTests`, `StReverbTests`). `StShellTests` covers what every
  plug-in shares around its sound: saving on any thread, undo, presets, header, prompts, typed values (`--only save,undo`).
  `st_dsp_tests` takes the names of its parts too (`st_dsp_tests stft convolver`): run them side by side.
  A name that isn't there ends the program with an error; one with parts of its own checks the list with `st::partsExist`.
- State, presets or undo touched: the restore test under both sanitizers, each in a build folder of its own (nothing but the checks
  in the output = clean): `cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DST_SHELL_BUILD_TESTS=ON
  -DCMAKE_CXX_FLAGS=-fsanitize=address -DCMAKE_OBJCXX_FLAGS=-fsanitize=address -DCMAKE_C_FLAGS=-fsanitize=address`, then
  `StShellTests --only arrival,restore,wait,older,learned,told,undo --seconds 20`; the same with `thread`. Read a new part of the state in the window? Add it to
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
- Playing must cost little more than not playing, and silence nothing. Measure it: `testing/st_load.h` (`st::LoadTest`, test
  tools only; `st::runLoadTool (processor, args)` is a ready-made `--load` mode for a test program) opens the real editor in a real window, plays, and prints the processor time of the whole program, the message
  thread and the audio thread (ST EQ: `StEqPluginTests --load`, parts with `--only open,selected`, `--playing` without the
  silent runs). About as many frames per second as the display has while playing, 1 or 2 with silence. More frames than the
  display has: something repaints from a timer of its own (see `FrameClock` in COMPONENTS.md). `--wake` plays again after the
  silence, in the same window: what came to rest has to move with the first sound.
- Comparing two versions: run them in turns, and on a Mac go by the instructions per second it prints. The processor time of the
  same program differs up to threefold with the clock and the kind of core the system picks.
- Where the time goes: build with `-DST_PROFILE=1` and put `ST_PROFILE_SCOPE ("name")` into the functions in question;
  `LoadTest` prints them. Without the flag the scopes are gone.
- What a frame costs on a Mac: a window that draws any line or shape in a frame costs a fixed amount (about 5 % of a core at
  120 frames), the next shapes little, a stored picture that stays the same next to nothing, a picture made anew for each frame
  as much as everything else together. So keep what stands still as a picture, draw what moves directly, and make the
  picture only once the thing has stood still for a frame (`st::StillPicture` does both).
- Whatever keeps pictures needs a test that compares them with the same drawn anew after every kind of change, and that keeps
  them again before the next change (else an old picture is gone before it could show). `testing/st_pictures.h`:
  `onlyRounding (count, kept, anew)` is the limit (nothing on the Mac; the other renderers round edges and letters differently in
  a kept picture, by a fraction of a pixel), `saveDifference (kept, anew, at, what)` writes the spot enlarged; on GitHub it is in `test-results/differences`.
- An image that is to be copied pixel by pixel must not start a hair before a pixel (a rounding error is enough): JUCE's own
  renderer on Linux then blends all of it with its neighbours. Add `st::paint::pastThePixel` to its place.
- Three things that cost far more on a Mac than they look: filling a path with an image (`st::paint::fillPathWithImage` instead),
  repainting a tiny spot (12 x 12 around a moving dot cost two to three times as much as the whole 80 x 75 tile it sits in),
  and scaling a large picture in every frame (keep a copy in the size it is shown in).
- A picture that has to be worked out pixel by pixel (ST Sat's spectrum in band colours): only the columns and rows that hold
  something, column by column so the processor does four at once, in tiles that skip the empty and the even parts
  (`Source/ui/SpectrumRaster.cpp` there, with a plain version to compare with in its `tests/PictureTests.cpp`).
- A kept picture needs a test that it is never out of date: ST EQ's `testStoredPictures` compares it with a fresh drawing after
  every kind of change, ST Sat's `runPictureTests` too.

## Interaction
- Every control: drag, shift-drag, double-click entry, cmd-click reset (`testing/st_gestures.h` runs both on the whole editor), wheel, right-click menu (native), undo/redo.
  Speeds, Shift and the wheel are checked in the shell (`StShellTests --only feel,pointer,lower`); a display of your own needs one check that
  a notch moves its value by 0.2 dB in the wheel's direction, and one that what the wheel moves away from under the pointer still gets
  every notch: `st::testing::turnWheel` turns it through the window over a mouse at rest
  (`testing/st_window.h` is a window for tests, on no screen and away from the real pointer), `checkWheel` over every control there is.
  By hand, in a host: the pointer is back where a drag began.
- Popovers: ×, Esc, reopen shows the correct state.
