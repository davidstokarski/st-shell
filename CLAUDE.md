# ST Shell — guide for agents

This repo is the shared foundation for every **ST** audio plugin (JUCE 9, C++20, VST3 + AU on macOS, VST3 on Windows and Linux).
It holds the DSP building blocks, state/preset plumbing, modulation system and — most importantly — the
**design language**. Every plugin in the family must look and feel like it was made by the same team.

The reference implementation is **ST Sat** (multiband saturation): `../st-sat` locally,
https://github.com/davidstokarski/st-sat on GitHub. When in doubt, do what ST Sat does. **ST EQ** (`../st-eq`,
parametric / dynamic EQ) is the second plugin: look there for EQ maths, convolution / linear phase and worker threads.
After changing the shell, rebuild and test both plugins.

## Read before you write code

| Doc | When |
|---|---|
| [docs/DESIGN.md](docs/DESIGN.md) | Before touching any UI. What "premium" means here, concretely. |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Before writing a processor/editor. Layers, threading rules, state. |
| [docs/COMPONENTS.md](docs/COMPONENTS.md) | Catalogue of shell components and helpers, with usage. |
| [docs/NEW_PLUGIN.md](docs/NEW_PLUGIN.md) | Step-by-step checklist for starting a new plugin. |
| [docs/QUALITY.md](docs/QUALITY.md) | How to verify (tests, snapshots, auval, CPU). Required before "done". |
| [docs/EXAMPLES.md](docs/EXAMPLES.md) | Where each pattern lives in ST Sat, file by file. |
| [docs/RELEASING.md](docs/RELEASING.md) | Building universal binaries and publishing the download zip. |
| [docs/WINDOWS.md](docs/WINDOWS.md) | Windows builds and tests (on GitHub, no PC needed), trying them by hand, platform rules for code. |
| [docs/LINUX.md](docs/LINUX.md) | The same for Linux, and what is different there (message threads). |

`examples/MinimalPlugin` is the smallest complete plugin using the shell — copy it to start.

## Non-negotiables

1. **Look**: our own design language, described in docs/DESIGN.md: near-black graphite, a full-window display, a floating
   panel of smoked glass, dark dials whose outer ring can be a second control, pill handles, text-only header/footer,
   modulation tiles with thin trails. New and redesigned plugins use the silk style. Never model a UI on another
   company's product, and never use other companies' names, logos, preset names or artwork (in code, comments, docs or
   tests either) — our brand is the "ST" mark + product name.
2. **No hard edges**: lines fade at their ends (`st::paint::fadedLine`), panels are rounded, shadows live inside
   component bounds (no dark squares behind rounded corners), nothing pops — things ease (`st::Animated`).
3. **Use tokens**: colours from `st::Theme::get()`, fonts from `st::fonts::`, icons from `st::icons::`.
   No hard-coded hex colours or system fonts in plugin code.
4. **Native menus**: always open menus with `st::showMenu (...)` (real NSMenu on macOS), never `PopupMenu::showMenuAsync`.
5. **Real-time safety**: no allocation, locks, logging or file I/O on the audio thread. Anything that must
   reallocate (e.g. oversampling factor changes) happens on the message thread inside `suspendProcessing`.
6. **UI performance**: animate with `st::FrameClock` (in step with the display: 60 / 120 / 144 Hz; the shared "Cap Frame Rate"
   setting holds it to ~60 fps), advance everything by the frame's `dt`, repaint only when something changed,
   cache static components with `setBufferedToImage (true)`. A plugin UI must never make the host stutter.
7. **Verify visually**: render the editor to PNG with the snapshot tool and look at it before saying a UI change is done.
   Check every popover/state you touched (see QUALITY.md).
8. **Feel**: every drag and every turn of the wheel goes through `ui/Gestures.h` (slow, Shift = fine, the same everywhere).
   No speeds of its own in a plug-in.
9. **Everything that belongs in a preset lives in `apvts.state`**; editor-only state goes in `ProcessorBase::uiState`.

## Build & test

```bash
# a plugin (from its repo; uses ../st-shell and ../.st-deps/JUCE-9.0.5 automatically)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build

# shell tests (DSP, modulation, reverb, state and controls)
cmake -S . -B build-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DST_SHELL_BUILD_TESTS=ON && cmake --build build-tests
./build-tests/tests/st_dsp_tests_artefacts/Release/st_dsp_tests
```

Command Line Tools are enough (no Xcode needed). `auval -v aufx <PluginCode> StAu` validates the AU.

## Layout of this repo

```
cmake/STShell.cmake        st_add_plugin(): one call creates VST3 + AU (+ Standalone) targets (AU on macOS only)
modules/st_shell/          the JUCE module (namespace st)
  core/  dsp/  mod/  state/  theme/  ui/      (included in that order — lower layers never include higher ones)
  st_shell_menus.mm        native NSMenu bridge (st::showMenu); st_shell_menus.cpp off macOS
  st_shell_registry.mm     process-wide instance registry; st_shell_registry.cpp off macOS
resources/fonts/           Inter (OFL), embedded via STShellBinary
examples/MinimalPlugin/    smallest complete plugin
tests/                     DSP / modulation / reverb / state and controls test apps
docs/                      the guides above
```

When you add something reusable to a plugin, ask: would the next plugin want this? If yes, put it in the shell
(right layer, registered in that layer's `st_<layer>.h/.cpp` aggregator) and document it in COMPONENTS.md.
