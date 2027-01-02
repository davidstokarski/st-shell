# Architecture

## The module

`modules/st_shell` is a JUCE module (namespace `st`). Layers are included in order and a layer may only use the ones
before it:

| Layer | Contents |
|---|---|
| `core/` | `st::params` (ranges, formatters, builders, `Ref`), `MeterSource`, `AnalyzerSource`, `SpectrumAnalyzer`, `RealFft` (`st::dsp`), `SessionListener` |
| `dsp/` | `st::dsp`: `Biquad`, `Svf`, `TiltFilter`, `OnePole`, `DcBlocker`, `Crossover` (LR 12/24/48, ≤8 bands), `eq::` analog-matched EQ design + `EqCascade`, `PartitionedConvolver`, `UpDownCompressor`, `Oversampler` (1–16x, optionally to 64x), `DelayLine`, `EnvelopeFollower`, `Reverb` (8 types), `LinearSmoother`, utils |
| `mod/` | `st::mod::ModMatrix` (LFOs, envelope followers, macros, routings in `apvts.state`) |
| `state/` | `ProcessorBase`, `PresetManager`, `ABCompare` |
| `theme/` | `Theme` tokens, `fonts`, `icons`, `paint::` helpers, `LookAndFeel` |
| `ui/` | `EditorBase`, `HeaderBar`, `Knob`, controls, meters, `Popover`, modulation UI, `Animated`/`FrameClock`, `showMenu` |

Each layer has an aggregator (`st_core.h/.cpp`, ...). Only the module's top-level `st_shell*.cpp/.mm` files are
compiled, so **register new files in the aggregator** or they won't build. On Apple, `st_shell_menus.mm` replaces
`st_shell_menus.cpp` and `st_shell_registry.mm` replaces `st_shell_registry.cpp` (the other systems: [WINDOWS.md](WINDOWS.md), [LINUX.md](LINUX.md)).

## Processor pattern (`st::ProcessorBase`)

- Gives you `apvts` (with `undoManager`), `presets`, `ab`, `inputMeter`/`outputMeter`, `preAnalyzer`/`postAnalyzer`,
  `uiState`, state save/restore, bus layout checks and `param (id)`.
- Constructor: build the layout (`st::params::make*`), bind fast refs (`st::params::Ref` or a subclass with a mod
  target index), register mod targets, register factory presets.
- `prepareToPlay`: call `prepareShell (sampleRate)`, prepare your engine, report latency.
- `processBlock`: `ScopedNoDenormals`; push input to meter/analyser; process **in chunks of ≤64 samples** so
  modulation and parameter reads are block-rate-but-smooth; push output to meter/analyser.
- Keep DSP in a plain class (ST Sat: `stsat::Engine`) that doesn't know about `AudioProcessor`, so it can be tested
  offline.

## Threading rules

| Thread | May |
|---|---|
| Audio | read atomics (`apvts` raw values, `Ref::get`), process, write meter/analyser FIFOs, try-lock (never block) |
| Message | allocate, touch ValueTrees, presets, UI, `prepare()` DSP, change oversampling (inside `suspendProcessing`) |

- Work too heavy for the audio thread (FIR design, curve analysis) runs on a worker thread that reads the
  parameters' atomics itself and publishes results lock-free (ST EQ: `FirWorker` → `PartitionedConvolver`).
- Never allocate on the audio thread. If a parameter change needs reallocation (ST Sat: oversampling quality),
  listen to it (`apvts.addParameterListener`), defer with `AsyncUpdater`, then
  `suspendProcessing (true); engine.setQuality (q); suspendProcessing (false); setLatencySamples (...)`.
- DSP setters used per block must be cheap and allocation-free (coefficient math only).
- UI → audio: through parameters (atomic) or lock-free structures. Audio → UI: atomics (`std::atomic<float>` meters),
  `MeterSource`, `AnalyzerSource`.

## State

- Everything that belongs in a preset is in `apvts.state` (parameters + child trees such as `MODULATION`).
- Editor-only, session-scoped things (scale, selected band, open panels, analyser mode) go in `uiState`.
- Presets: `.stpreset` XML in `~/Library/Audio/Presets/Stokarski Studios/<Product>/` (moved from the old "ST Audio" folder on first load). Factory presets are registered in code
  with `presets.addFactoryPreset (name, category, { { "paramId", plainValue }, ... })`; unspecified params use defaults.
  All instances in the process share them in memory: never change a `Preset::state`, copy it.
- Loading a preset/A-B/session calls `apvts.replaceState`; listen to state changes rather than caching values.
- Hosts save on any thread. `getStateInformation` away from the message thread doesn't touch the live trees: it takes the
  parameters' atomics and a copy of everything else that `ProcessorBase` renews with every change. So change `apvts.state` and
  `uiState` on the message thread, and what is in them is saved. What only the sound knows (a learned noise profile) is added in
  `addToSession (window)`, a copy, not in `uiState` from there, and goes back in `takeFromSession (window)`: given to the sound after
  `ProcessorBase::setStateInformation()` instead, it can be that of another session when two come at once.
- Some hosts restore on a thread of their own, too, with the window open. **`apvts.state`, `uiState` and the undo history belong to
  the message thread, which may read them directly for that reason**: a session restored elsewhere only gives the sound its values
  and routes at once (the host may bounce right away) and waits. The message thread puts it into the trees a moment later, then
  calls `stateRestored()`. Until then the waiting session is what is saved.
  - Never call `apvts.replaceState()` or `apvts.copyState()` away from the message thread.
  - An override of `setStateInformation` runs on the host's thread: read `copyUiState()` there, not `uiState`, and leave everything
    that is only looked at to `stateRestored()`.
  - A sound that needs more of the state than its parameters is a `st::SessionListener` (as `ModMatrix` is, by itself).
  - Replace the whole state with `ProcessorBase::replaceStateOf (apvts, tree)`, as presets and A/B do: it keeps the order.
  - What an older version saved is put right in `prepareState()`, not in `stateRestored()`: that comes after the sound, and a host
    that saves meanwhile, have had it as it was.
- **A host is called with every parameter that is set, and may stop in its callback until a thread of its own has saved or restored.**
  So the shell holds no lock then that another thread waits for without an end, and it says what a session, a preset or A/B is
  putting in before it sets the first value: a host that saves meanwhile gets that, all of it, without waiting. In the middle of
  undo and redo it gets the state from before the step, and is told afterwards that the state has changed. (What it automates
  itself at that moment is not in what it saves then.)
  - One at a time changes the state as a whole (`ProcessorBase::Turn`), and nobody else sets the parameters meanwhile. Who comes
    then waits for its turn for a tenth of a second at most. After that it leaves what it has, a session or a preset, to whoever has
    the turn, who puts it in before giving the turn back. So the last one counts, all of it, never a mix.
  - `setStateInformation()` then returns before the sound has the session: only when another change is held up in the host.
  - Undo and redo need the turn, and do nothing without it.
  - A host that restores in answer to every value, those of its own session as well, never comes to an end. So nobody puts in more
    than ten in one turn; the rest goes on with a message.
  - What JUCE holds itself stays: one lock per parameter, while a host is told of that one.
- Go through the undo history with `undoLastStep()`, `redoLastStep()` and `jumpInHistory()`, not with the `UndoManager` directly.
- **A host only asks to save the project if it hears of a change.** Of the values it does by itself; of everything else in
  `apvts.state` (a route, a chain, a preset, the name it was saved under, A/B, undo of any of these) the shell tells it: one notice, a
  tenth of a second after the last change, and only if the state differs from what the host knows. So a plug-in calls no
  `updateHostDisplay()` for its state. Not told: what a restore of the host's brings, what `stateRestored()` changes, `uiState`.
  - What a plug-in writes into the state by itself, at a time of its own (ST Split: the settings of the plug-ins inside it), goes
    through `ProcessorBase::changeQuietly (apvts, change)`. Else a project counts as changed right after it was opened, or saved.
- Values reach the state, and with it the undo history, a moment after the parameters. `undoManager.takeValues()` (or
  `apvts.copyState()`) writes them now, on the message thread; the controls do it at both ends of a gesture, and
  `undoManager.beginNewTransaction()` before it begins a step (a plain `juce::UndoManager*` doesn't). What is only listened to
  while a switch is held is no step: `StateUndoManager::writePastOf (undo, parameter)`, as `ToggleChip::setPressAndHold` does.
- A window can close, and a control go, with the mouse button down. Shell controls end their gesture then; a display with drags of its
  own calls `endChangeGesture()` from its destructor, too, and switches off what was only on while held.

## Editor pattern (`st::EditorBase`)

- Design at a fixed size (ST Sat: 1040×690); the base scales the whole content with an affine transform, keeps the
  aspect ratio and persists the scale. An editor whose display gains from a larger window (ST EQ) passes a `FreeSize`:
  then dragging adds room and only "Interface size" scales; lay out from the size you are given.
- Add children to `getContent()`; lay out in `layout (body)`; **call `relayout()` at the end of your constructor**
  (layout is deferred until the subclass exists).
- `header` is provided; call `header.toFront (false)` after adding a full-window display so it stays on top.
- Animate with one `st::FrameClock` (usually owned by the main display) and pass `onFrame` to the editor for panel motion.
  It fires on every display refresh (120 Hz on ProMotion screens) unless the user caps the frame rate, so advance
  animation, ballistics and analysers by its `dt`, never by a fixed step per frame.
- Cache static components: `setBufferedToImage (true)` on header, footer, control bars.
- Repaint only from a `FrameClock` (its third argument for slower things), only when something visible changed, and only the
  area that did. Inside a display that moves with the sound, keep what stands still as pictures. With silence the window
  must come to rest. What each of these costs, and how to measure it: QUALITY.md, "UI performance".

## Modulation

- `ModMatrix::addParameters (layout, config)` adds the source parameters; construct `ModMatrix (apvts, config)` as a
  processor member; `addTarget (paramId)` for every modulatable parameter.
- Audio thread per chunk: `setTransport`, `feedEnvelopeInput`, `advance (n)`, then read
  `getModulatedNormalised (target, base)` only for targets where `isTargetModulated`.
- Editor: `ModulationStrip` + `ModulationBinder` (wires every `st::Knob` registered as a target: rings, drop, depth
  drag, context menu) + `ModulationTrails` (glow). See ST Sat `PluginEditor.cpp`.

## CMake

`st_add_plugin (Target PRODUCT_NAME "ST X" PLUGIN_CODE Abcd VERSION ... SOURCES ...)` creates VST3/AU/Standalone,
links the module + fonts, sets company "Stokarski Studios" (`st::kCompanyName`; formerly "ST Audio"), manufacturer code `StAu`, bundle id `com.staudio.<target>` (code and bundle ids kept from the "ST Audio" days so sessions still load).
Instruments pass `IS_SYNTH` (AU type `aumu` / VST3 `Instrument`, MIDI in); `VST3_CATEGORIES` and `AU_TYPE` override
the defaults (ST Sample: `IS_SYNTH VST3_CATEGORIES Instrument Drum Sampler`). An instrument has no input bus, so it
overrides `isBusesLayoutSupported` and `acceptsMidi` (see ST Sample's processor).
Plugin codes must be unique per plugin. JUCE comes from `../.st-deps/JUCE-9.0.5` if present, else `ST_JUCE_DIR`, else
FetchContent. Plugins find the shell at `../st-shell` or fetch it from GitHub.
