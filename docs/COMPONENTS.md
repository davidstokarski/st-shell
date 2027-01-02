# Component catalogue

Everything here is in namespace `st` unless noted. Paths are relative to `modules/st_shell/`.

## Editor scaffolding — `ui/EditorBase.h`, `ui/Animation.h`, `ui/Popover.h`, `ui/NativeMenu.h`

| Component | What / how |
|---|---|
| `EditorBase (proc, w, h)` | Scaled, resizable editor with cached backdrop, `header`, tooltips, Cmd-Z/Cmd-Shift-Z. Override `layout (body)`; call `relayout()` at the end of your constructor. |
| `EditorBase (proc, w, h, FreeSize)` | The same for an editor whose display is worth more room: dragging the window makes the content larger and nothing in it changes its size, "Interface size" alone scales. `{ width, height, minWidth, minHeight, maxWidth, maxHeight }` at 100 %. Lay out from `getContent()`'s size, not from constants, also what opens over the display. The session keeps the size (`uiState` "winW" / "winH"); one from before, which only knows a scale, opens at `w` x `h` times that as it did. ST EQ uses it. |
| `HeaderBar` | Logo tab + text buttons (undo/redo, A/B, Copy, presets, Save, settings). `setProductName`, `setLogoColour` (default: the theme's accents; ST EQ uses white), `extendSettingsMenu`. |
| `TextPrompt::show (parent, title, text, ok, callback)` | In-window text prompt (preset save); avoids native dialogs in hosts. Return in the field confirms, Esc closes it from anywhere inside. |
| `Popover` | Base for floating panels: shadow margin, title + subtitle, × and Esc, click-through margin. `setTint (colour)` puts a small dot of that colour before the title (silk style: the band it belongs to). Override `layoutContent (contentBounds)` / `paintContent (g)`; use `getHeaderBounds()` for header controls; size with `Popover::totalSize (w, h)`. |
| `Animated` | `setTarget`, `tick (dt, speed)` → true while moving. Repaint while it is true: the last move it tells is the end, and it comes to rest exactly on the target, however large (pixels, Hz). Use for every visual transition. |
| `FrameClock (component, onFrame)` | vblank-driven callback at the display's refresh rate (≤60 fps when the shared "Cap Frame Rate" setting, `userSettings::isFrameRateCapped`, is on), timer fallback offscreen; `getDisplayRate()`. One per editor is usually enough. A third argument asks for fewer calls (`30.0` for a live value in a dial): all such clocks of a window fire in the same refresh. Use it instead of a `juce::Timer` for anything that repaints: a repaint between two refreshes makes the system draw the window one more time. |
| Keyboard | A click on something that doesn't take the keyboard gives it to the window (`EditorBase`), never to the first button JUCE finds: Cmd-Z works after every click, Return and Space stay the host's. The header's buttons never take it. Components that need keys say so (`setWantsKeyboardFocus (true)`) or grab them. |
| `UndoHistoryList` | The header's undo history: rest the pointer on Undo / Redo (or `HeaderBar::showUndoHistory()`) for the recent edits, newest first, undone ones dimmed; click a row to jump there. Rows are transaction names: `ParameterControl` names every edit "Parameter  value"; name your own with `beginNewTransaction (name)` / `setCurrentTransactionName`. A gesture on a shell control is in the history as soon as it ends. Values changed any other way (the host, `setValueNotifyingHost`) reach the state a moment later, so undo from code or a key goes through `ProcessorBase::undoLastStep()`, which takes them along; redo through `redoLastStep()`. A list of your own sets `onJump` to `jumpInHistory()`. Own controls with an attachment of their own use `st::gesture::begin / end / set` (`ui/Knob.h`) in place of the attachment's: a step of its own, named, and in the history at once. |
| `showMenu (menu, target, onResult, atMouse)` | Native dark NSMenu on macOS, JUCE's menu in the ST look elsewhere. Item `action`s fire, a message later and only if `target` is still there; result = item ID. |

## Parameter controls — `ui/Knob.h`, `ui/Controls.h` (all derive from `ParameterControl`: gestures, undo, host menu)

| Control | Notes |
|---|---|
| `Knob (param, undo, label)` | `setSize (large/medium/small/mini)`, `setLook (classic/ringed/arc)`, `setColour`, `setBipolar`, `setRimParameter (param, label)` (rim becomes a second control), `valueToText`. Modulation via `ModulationBinder`. |
| `Knob` arc look | `Look::arc`: dark disc with a value arc in the knob colour on the disc face (band controls, ST EQ; colour = band colour). `setRecessed (true)` puts it in a dark well; the gap is the rim zone, where `RimStyle::range` draws a thick red span and live activity in yellow. Use `Size::mini` and draw captions yourself when they must overlap the well (ST EQ `BandIsland`). |
| `Knob` glass look | `Look::glass`: a quiet dark face with a thin open outline and the value arc just inside it; no pointer and no hover ring. With `setRecessed (true)` the rim (`RimStyle::range`) is a band in the knob's colour with a white marker at its end, the only white on the knob. Same geometry as `arc`. ST EQ `BandIsland`. |
| `Knob` dial look | `Look::dial` + `setRimParameter (param, label)`: two full controls in one. The middle edits the main parameter, the ring the rim parameter, the arcs outside their modulation depth (outermost = middle, inside it = ring). Drag, fine drag, wheel, reset, typed value, right-click menu, undo name and modulation drops all act on the part under the pointer, and the halves of the caption "Middle / Ring" count as those parts. `RimStyle::ticks` (57 ticks lit up to one white mark) or `::mark` (plain track, white mark, L / R letters). `setRimCentreValue (0.0f)` puts a value straight up (drawing only, the range is untouched), `setCentreReadout (true)` writes the number on the face and shows the ring's value with its name while the ring is in use, `setDialSize` / `setCaptionOverlap` fine-tune the layout. ST Sat: Drive / Gain and Spread / Pan. |
| `ToneCurve (points, undo, caption)` | `ui/ToneCurve.h`: a few bipolar parameters as rings on one monotone curve with a soft fill to the zero line. Every ring is a complete parameter control (drag, fine drag, wheel, reset, typed value, host menu, tooltip, modulation); anywhere in its column grabs it and the caption shows its name and value. ST Sat's four tone bands. |
| `FrostPane (behind, paintBackdrop)` | `ui/FrostPane.h`: smoked frosted glass to lay controls on. Put it between a live display and the controls, place it with `setGlassBounds`. `setBehindPainter` blurs a simpler drawing than the component's own paint (no handles, no labels). It paints `behind` at a quarter of the resolution and blurs that; tint, edge and shadow are cached. The pixel scale reported while it does is the window's, so images `behind` keeps for that scale are reused. A control on the glass that repaints itself renders only the glass under it. `setBackdropStandsStill (true)` if `paintBackdrop` always draws the same: it is then painted once per place of the pane. |
| `StillPicture<State>` | `ui/StillPicture.h`: keeps a picture of the part of a component that stands still while something else in it moves: `still.draw (g, *this, area, State { … }, [&] (juce::Graphics& p) { … })`. `State` is everything the picture depends on (`operator==`), so there is nothing to invalidate by hand; while it changes the content is painted directly. The picture lies exactly on the window's pixels. For a display whose spectrum moves behind handles and names, for tiles, scales. |
| `Knob` gestures | Every knob (both halves of a dial), `NumberBox`, `Fader`, tone curve and modulation amount: double-click types a value, Cmd-click (Ctrl on Windows) or Alt-click resets. `Knob::setDoubleClickEntersValue (false)` would swap the first two for a whole plugin; the family never does. One turn of the wheel is one undo step, over the ring of a knob it turns the ring. Speeds: `ui/Gestures.h`, next row. An open field closes with the next click anywhere else in the plug-in, or when a gesture starts: what was typed counts, as an undo step before that gesture, and untouched text changes nothing. One field is open at a time. `testing/st_gestures.h` checks them all on a real editor. Own controls use `ParameterControl::openValueEntry (area)`; one with a `ValueEntry` of its own calls `ValueEntry::closeAny()` first in `mouseDown` (except on the third click) and `mouseWheelMove`. What was typed goes through `params::readValue (parameter, text)`: nothing when there is no number in it and no word that the parameter knows ("Off", an entry of a list), so that such text changes nothing; it reads a decimal comma also for parsers that don't (a parser that throws away all but digits and points has the host's own text entry to think of: give it `params::plainNumbers (text)`). One comma before three digits groups in Hz and ms (`1,250` = 1250) and is decimal elsewhere. `params::parseHz` accepts `1.5k` and note names (`A4`, `C#3+13`), `params::parseDb` (used by `dbAttributes`) accepts `-inf` and amplitude ratios (`2x` = +6 dB, `50%` = -6 dB). |
| `st::feel`, `ValueDrag`, `PointerTrail`, `WheelTurn`, `HeldPointer` | `ui/Gestures.h`: how every control feels (numbers in DESIGN.md §7). A control of your own that turns a value keeps a `ValueDrag`: `begin (*this, e, normalised, feel::pixelsFor (parameter))` in `mouseDown` (that is 480 px for the whole range, more for wide decibels and for many whole entries, an `AudioParameterInt` or one that `isDiscrete()`), `setNormalisedDuringEdit (drag.move (e))` in `mouseDrag`, `end (e)` as the last statement of `mouseUp`; it knows Shift, keeps the exact position over coarse steps, hides the pointer and brings it back. A bar that lies on its side takes `ValueDrag::Axis::both`. `getLastStep()` is for what is changed by differences (modulation depth). A handle in a display that lies under the pointer stays 1:1: `start + PointerTrail::move (e)`. Wheel: a `ParameterControl` calls `turnWheel (parameter, e, details)`, anything else keeps a `WheelTurn` and calls `turn (parameter, undo, e, details)`, or `turnBy` with the notches and the limits the value has just now (a crossover between its neighbours). In a display ask `goesOn (e)` first, once per event of the wheel, and keep what you found when it was false: while it is true, the turn belongs to the handle it began on, which may have moved away from under the pointer. In `mouseMove` (the resting mouse is reported again after each notch) what is pointed at stays as it is while `isResting (e)` or `goesOn (e)` is true. Begin a drag with `WheelTurn::endAny()`. A panel or rack that follows such a handle slides under the pointer meanwhile: its `hitTest` says no where `WheelTurn::restsAt (*this, { x, y })`, or it takes the wheel. For a value that is no parameter `feel::wheelSteps (e, details)` gives notches (up = positive, parts of one on a trackpad, 0 when the fingers have left it) and `begins (what)` says when a new undo step starts; `entries (what, steps)` counts whole entries of a list. Never read `deltaX`, `deltaY` or `isReversed` yourself. Put a number that is missing into `st::feel`, not into the plug-in. |
| `Knob::setLowerRange (low, share)` | Two parameters on one knob: the lowest part of the travel (12 %) edits `low`, which continues the main one below its minimum, for a range that has to grow in a released plug-in (a release of 5..2500 ms and a new `low` of 0.1..5 ms, whose default is its maximum). `low` counts while the main one is at its minimum and `low` is below its maximum; going up puts it back to its maximum first. Drag and wheel run through the joint; text, typed value, reset, undo step and the host's gestures cover both. The sound reads `params::joinedValue (main, low)` (any thread), a label `getPlainValue()` / `getValueText()`. A subclass that paints itself draws `getDialPosition()` instead of `getNormalised()`, and the ends of a modulation with `dialPositionOf (n)`. On a card: `CardView::KnobSpec::lower`. |
| `Knob` rim styles | `setRimStyle (RimStyle::spread)` (default: L/R markers, stereo spread / pan) or `RimStyle::range`: the rim value is an offset in the main parameter's units (dynamic EQ range), drawn as a span from the value; `setRimActivitySource (fn)` adds live activity (e.g. current dynamic gain) in the warning colour. |
| `Fader` | Vertical slot + pill cap; centre detent for bipolar params. |
| `ToggleChip` | Bool param. Styles: default chip, `setGreyStyle` (bar buttons), `setFlatStyle` (footer text + indicator light), icon or text, `setInverted`. `setPressAndHold` for a switch to listen with ("Delta"): a click switches, held down it is on until released (or the window closes), which is no undo step. |
| `Segmented` | Choice param as pills (`PRE/POST`, reverb types...). |
| `Dropdown` | Choice param. One entry per notch of the wheel, it ends at its ends. `setGreyStyle`, `setFlatStyle` + `setCaption` (footer), `setShowArrows`, `setGlyph` (silk style: a small drawing before the text), `buildMenu` for categorised menus (uses `showMenu`), `setList` for choices that came after a release and have a parameter of their own, `setTakesWheel (false)` for a choice that changes the latency. |
| `showParameterMenu (over, parameter, reset, addItems)` | The right-click menu of a parameter (name, own items, reset, the host's items) for a handle that a display draws itself. Controls have it built in. |
| `NumberBox` | Drag-to-edit value, also with the wheel; `setFlatStyle` for footer "In 0.0 dB". A subclass can show another value for now (`getValueText`) and hears when the user is about to set one (`ParameterControl::aboutToSet`, which can also keep it from being written); see ST Master's `LookaheadBox`. Where its parameter is a modulation target and the editor has a `ModulationBinder`, it takes modulation like a knob: drop, right-click menu, and below the number a bar with the range (drag it = depth) and a dot where the value is now. |
| Decimal commas | What is typed into any of these may have a decimal comma: `1,5 kHz`, `-3,5`. The shell's parsers (`params::parseHz`, `parseDb`, `percent` / `ms` / `ratioAttributes`) read it. A parser of your own that keeps only digits and points gives the text to `params::plainNumbers (text)` first, or "2,5" becomes 25. One comma before exactly three digits groups thousands in Hz and ms (`1,250` = 1250; pass `LoneComma::group` there) and is decimal elsewhere, also in kHz, in seconds and after a 0 (`1,234 kHz`, `1,250 s`, `0,125`). |
| `FlatButton` | Text-only button; `setDimmedText (prefix, suffix)`, `setDropdownArrow`. Use `•••` text for popover openers. |
| `FrequencyScale (frequency, q, undo)` | `ui/FrequencyScale.h`: the adaptive ruler along the arched top of a floating band panel (ST EQ). One ruler, three views that ease into each other: range and Q (at rest, or while Q / gain / dynamics change), fine (small moves) and spectrum (sweeping, constant scrolling), plus notes on top of any of them. Call `setArch` in `resized`, `advance (dt)` every frame and `getSpectrum` for the live spectrum; report edits made elsewhere with `frequencyMoved (px)` (0 = held still) and `edited (Edit)`. `setPreference` pins one view, `setNotes` snaps to semitones, `setSettleOnPeaks`, `setListening`. `getDirection` picks which way the ruler's drag and the wheel go (standard: drag left / wheel up = higher; reversed: the other way); it is asked when each drag or scroll starts, so point it at a user setting and every instance follows a change at once. `getDefaultQ` is what a reset of Q goes to and `getShownQ` the number shown for it (for shapes whose Q counts differently). Automation never switches the view. |
| `IconButton` | Icon button; `setMinimal` (header style), `setDrawBackground`. |
| `PillButton` | Small text pill toggle. |

## Meters & analysis — `ui/Meters.h`, `core/Metering.h`

`MeterSource` (audio → UI peak/RMS), `LevelMeter`, `GainChangeMeter`, `AnalyzerSource` + `SpectrumAnalyzer`
(Blackman-Harris FFT, fractional-octave smoothing, `createPath`). Call `update (dt)` from the `FrameClock`: with the default
`hopSize = 0` it computes a fresh FFT on every display frame (in step with the monitor) and its rise smoothing is time
based; a larger `hopSize` is the minimum new samples per FFT, for cheap compact views (multiview modules).
`update` returns true only if the picture has to be drawn again: repaint on that and nothing else, then silence costs
nothing. Tell it the bottom of the display (`lowestShownDb` / `setLowestShownDb`), so what moves below it doesn't count.
Where a spectrum is drawn several times per frame (body, line, threads, a blurred copy), take `createOutline` once and
build the paths from its points instead of calling `createPath` for each. Its `tolerance` (and `thinOut`) leaves out points that
don't show: a blurred or faint copy needs far fewer.
`LevelHistory` (`core/LevelHistory.h`): lock-free level / gain-change history for scrolling dynamics displays (one
frame every ~4 ms: in / out / detector peaks and the signed gain change, negative = reduction, positive = upward),
written by the audio thread, read without consuming by any number of views. `ui/LevelHistoryView.h`: `HistoryReader`
(local ring by absolute frame index, optional peak envelope for calm level lines), `SmoothScroll` (glides at the frame
rate although audio arrives in host-block bursts), `HistoryPaths` (in / out fills, out line, gain trace + fill,
bucketed on absolute indices so nothing shimmers), `LiveLevels` (meter / readout values with display ballistics).
Used by ST Comp's level display, knee, meters and multiview module.
`AnalyzerSource` also keeps a non-consuming history tap (`readLatest` / `getHistoryPosition`), so any number of
readers — e.g. another instance's editor — can analyse it; `SpectrumAnalyzer::Options::nonConsuming` uses it.

## Modulation UI — `ui/ModulationStrip.h`, `ui/ModulationBinder.h`, `ui/ModulationTrails.h`, `ui/ModulationPanel.h`

`ModulationStrip` (tiles + connectors + "+", popover editors), `ModulationBinder` (attach knobs: rings, drop targets,
depth drag, context menu), `ModulationTrails` (glow overlay), `ModulationPanel` (older tabbed panel; prefer the strip).

A control that edits more than one parameter implements `ModulationZones` (`ui/ModulationZones.h`): one zone per extra
parameter. The binder and the trails treat each zone like a knob of its own, so a target never loses its display, drops,
depth drag or menu because it moved onto a ring or a curve. `Knob` (dial ring), `ToneCurve` (every point) and
`NumberBox` (its one parameter) do this. Trails lead up from a tile's connector, or from its lower end down to what lies
below the strip, such as a footer's numbers.

## Painting helpers — `theme/LookAndFeel.h` (`st::paint::`)

What a plug-in adds to the window's backdrop (a strip behind the header, a hairline) goes into
`EditorBase::paintBackdropDetail`: it is drawn once, into the stored backdrop. Overriding `paintBackground` draws it anew
in every frame.

`knobDisc`, `pillHandle`, `greyButton`, `connectorDot`, `lightTrail`, `fadedLine`, `tray`, `glass`, `panel`, `well`,
`softShadow`, `glowStroke`, `caption`; silk style: `liftedTab`, `menuArrow`, `silkCap`, `smokedPanel`. Icons: `st::icons::draw (g, Icon::..., area, colour)` — includes `pencil`,
`headphones`, `scissors`, `stereoLink`, `bars`, `chevronsRight`, `chevronsLeft`, `sidechain`, `lock`, `unlock`, `piano`, `dynamics`, `split`, `sliders`, `rows`, `drive`. Theme token `curve`: the main response curve of
filter / EQ displays.

`fillPathWithImage (g, path, image, placed)`: an image inside an outline, without the price `Graphics::fillPath` with an image fill
has on macOS. `onPixelGrid (g, component, area)`: whether a picture for `area` can be put together from pieces without seams.

## DSP — `dsp/` (`st::dsp::`)

| Class | Notes |
|---|---|
| `Crossover` | Phase-coherent LR crossover, 1–8 bands, 12/24/48 dB/oct, smoothed frequencies, `getBandMagnitude` for UI. |
| `UpDownCompressor` | Upward + downward compressor/expander (`depth` −1..1), static curve for UI, meters. |
| `LevelRider` | Rides the level of a voice towards a target, phrase by phrase (up / down range, speed, hold, sensitivity, breaths left alone). Writes one gain per sample, the same for any block size, without latency. For vocal riding. |
| `Oversampler` | 1–16x FIR (`prepare (..., maxFactorIndex = 6)` for up to 64x, ST Master), all factors prepared up front; switch on the message thread. |
| `eq::designAnalog / designDigital`, `EqBandSpec`, `EqShape` | Parametric EQ bands (bell, shelves, cuts, notch, band pass, tilt shelf, flat tilt, all pass; 6–120 dB/oct, resonance). `EqBandSpec::bellSlopes` (off by default: a bell is the classic biquad whatever its `order`) lets a bell's order count: 4, 6 .. 20 are flat-top bells of order / 2 biquads (a Butterworth-type shelf taken from low pass to band pass), as wide at half their gain as the classic one, which order 2 still is (`testBellSlopes`). One analog prototype gives the exact analog response (drawing, FIR design) and analog-matched biquads (impulse-invariant poles, least-squares / matched-z numerators): no cramping near Nyquist. Pure low / high cut sections are pre-warped bilinear instead (`CutStyle::bilinear`, the default): exact corner, monotonic and wiggle-free at any cutoff up to and past Nyquist, the corner eased past 0.8 π so sweeping never jumps; they fall away faster than the analog close to Nyquist. `CutStyle::matched` keeps every section analog-matched (for a correction FIR that needs a bounded analog / digital ratio). `CutStyle::analog` is as neat as bilinear (it only bends the frequency axis, so no wiggles or jumps) but keeps the analog slope up to the top of the audio band: the corner and 20 kHz are exact, 0.1–2 dB off in between at 48 kHz down to -24 dB; ST EQ uses it for new instances. Every design is stable at any setting (poles strictly inside the unit circle; `testEqStability` sweeps 566,000 designs): a cut-type section is matched as the inverted boost section unless that fit would put a pole on or right next to the circle, then it is matched the right way up or pre-warped bilinear, whichever strays less from the analog section. Near and past Nyquist: a section the standard design can only do roughly (a resonance at or past 0.95 Nyquist, resonant zeros past 0.9 Nyquist, a fitted zero clamped onto the unit circle, an inverted boost section turned down although its poles are calm (radius 0.9 at most: deep cuts from 17 kHz up at 44.1 / 48 kHz), DC off by more than 0.05 dB) gets the best of the near-Nyquist match (impulse invariance up to Nyquist, a resonance past it as a double pole at Nyquist as far in as the analog one is from it), its inverted version and pre-warped bilinear, judged against the analog curve; a band takes them only if it then follows the analog curve better as a whole (`testEqNearNyquist`). Identical sections are designed once. Design cost: about 1 µs per band on average, 21 µs at worst (a 20th-order resonant shelf near Nyquist), cheap enough to redesign dynamic bands every 32 samples. `EqCascade::setDesign` cross-fades to another slope. `hasGain / hasSlope / hasQ` (`hasSlope` is false for bells: a plug-in that turns `bellSlopes` on shows their slope itself, see `steq::hasSlope`). |
| `EqCascade` | Up to 12 biquads (TDF-II, double) for one band, per-sample coefficient glide when the design changes (automation, dynamic EQ). Another slope (other sections, `Digital::matches`) is cross-faded to in 15–110 ms, without latency: the new filter settles unheard, then takes over. Go on calling `process()` / `advance()` while `isGliding()`. |
| `StftProcessor` | Streaming STFT (sqrt-Hann WOLA, hop N/4, latency N) with a per-frame callback that may modify the main channels' spectra; analysis-only side channels for detectors. Extra outputs (`prepare (..., numExtraOutputs)`, `getExtraSplit`, `processSplit (..., extraOut)`) turn spectra the callback fills itself into sound beside the main channels, e.g. only the loud bins of a band. Spectral dynamics, de-noising, spectral gates. |
| `PartitionedConvolver` | Uniform partitioned FFT convolution, mono / diagonal / true-stereo 2x2 routing, latency = partition size. IRs written from one worker thread and swapped lock-free with a one-partition cross-fade. Linear-phase EQ, natural-phase correction, IR reverbs. |
| `Reverb` | 8 types (Room, Chamber, Plate, Hall, Cathedral, Spring, Ambience, Bloom); runs at base rate internally when fed oversampled audio; `isSilent()`. It has memory for every type (~2.6 MB at 48 kHz); a plug-in that plays only some says so with `setTypes ({ ... })` before `prepare()` (Room alone ~0.5 MB), with the same sound. |
| `analog::Colour` (`Analog.h`) | Saturation for a plug-in that has its own levels around it: tube, tape, transformer, diode, soft, solid (a transistor). Slope 1 and flat for small signals, bends at about 1, one channel each, no latency to report (an eighth of a sample). `prepare`, `reset (kind)`, `process (kind, x, n)`; `shape (kind, x)` is the curve at rest for pictures and level tables. |
| `analog::QuietColour` | What a `Colour` makes of a signal too quiet to bend (its tenths of a dB and its eighth of a sample). `Colour (g x) / g - QuietColour (x)` is what the drive adds and nothing of a quiet signal: for plug-ins that leave their signal alone and add only the change, as ST EQ's `ToneStage` does. |
| `TransientShaper` (`Envelope.h`) | Attack (±12 dB) and tail (±9 dB) of a sound whatever its level, as a gain per sample; steady sound keeps gain 1. `setFrequency` fits its windows to the band it listens to, `join()` starts it in the middle of a sound without hearing an attack. |
| `analog::Stage`, `Power`, `Magnetic`, `Iron`, `Bend` + `Curve` factories (`Analog.h`) | The parts behind it, for whole chains (ST Sat): tube / transistor stages whose resting point moves (grid charge, cathode), a power stage on a sagging supply, four layers of tape or core with a memory, iron that only the lows magnetise. Curves (`triode`, `mellowTriode`, `pentode`, `pushPull`, `silicon`, `germanium`, `diodes`, `gentle`, `soft`) are solved from the devices and run exactly averaged between samples, so they hardly fold back even without much oversampling. Run blocks (`run (spec, x, n)`), not samples: several times faster. Always use these for new saturation instead of a bare `tanh`; plain maths only where digital is the point (hard clip, folding, bit reduction). |
| `LoudnessMatch` | Measured make-up gain: how many dB a processed signal needs to be as loud as before (K-weighted energy of both, latency aligned, over about the last ten seconds of what was loud; silence and noise floors don't count). `measure (before, after, channels, n)`, then `getGainDb()` through a smoother of your own. Call `expect (db)` when a control moves (`LevelSpread::through (curve)` works out what a static curve does to the loudness) and the gain is right at once. A curve alone promises too much with a slow attack: give `LevelSpread::add` the gain there really was, multiply by `reachAt`, and `move` the levels along with each change, so that a drag in many steps ends where one jump does. `reachIn` works out from a detector's `LevelHistory` how far an attack and a release will get, also on a part of the curve where the compressor has never been. Tell `expect` how long a change takes to arrive (`onItsWay`): what slips through an attack until then counts for little; while nothing is processed, `expect (getGainDb())`. ST Comp's `Engine::expectChange` does all of it. Keep `getLearned()` with the session (`addToSession`: no undo step, no modified preset) and `start()` from it, offline each time from the same one: then every render is the same. ST Comp's Auto Gain. |
| `Biquad`, `Svf`, `TiltFilter`, `OnePole`, `DcBlocker`, `DelayLine`, `EnvelopeFollower`, `LinearSmoother` | Building blocks; per-sample APIs need the caller's `ScopedNoDenormals`. |

## Sessions — `state/ProcessorBase.h`, `core/SessionListener.h`

| Call | Use |
|---|---|
| `stateRestored()` (override) | Message thread, after a session or preset is in the trees. Once for several sessions in a row. |
| `prepareState (state, saved, origin)` (override) | Any thread, before anything hears of a session (`Origin::session`) or preset (`userPreset`, `factoryPreset`): puts right what an older version saved. `saved` is what was read, `state` what goes in (a preset's with the defaults for what it doesn't say). |
| `prepareWindow (window)` (override) | The same for a session's window part. Not valid if the session has none: then what the window shows stays, unless there is something in it afterwards. |
| `addToSession (window)` (override) | Any thread, while saving: sets properties of a copy of `uiState` to what only the sound knows (ST DN's learned noise). Not asked while the sound doesn't have that of the last session yet: then the session says it. |
| `takeFromSession (window)` (override) | Any thread: the way back, before `setStateInformation()` returns. Of several sessions at once, the one that stays is the last. |
| `copyUiState()` | Any thread: what `uiState` holds, or will in a moment. For an override of `setStateInformation`. |
| `SessionListener` | For a sound that needs more of the state than its parameters: `sessionArrived (state)` on the thread that restores, before `apvts.state` has it. Register with `addSessionListener`. `ModMatrix` does so by itself. |
| `copyStateOf (apvts)`, `replaceStateOf (apvts, tree)` | Message thread: `apvts.copyState()` / `replaceState()` in the right order with a session that is still on its way. Presets and A/B use them. `replaceStateOf (apvts, tree, keep)` leaves the parameters in `keep` as they are; false when another state is there by the end of it, or this one goes in a moment later. `setPropertiesOf (apvts, properties, arrived)` gives a state that was just copied its new name, also when it still waits. |
| `changeQuietly (apvts, change)` | Message thread, for what a plug-in writes into its state by itself (ST Split: the settings of the plug-ins inside it): the host isn't told of it. Of every other change that is in no parameter it is, by the shell. |
| `undoLastStep()`, `redoLastStep()`, `jumpInHistory (n)` | Message thread. A session on its way goes in first, and ends the history. |
| `isSessionWaiting()`, `isTakingSession()` | For a tree's listener that gives the sound more than parameters: a newer session waits, and the sound has that one's already; or what it hears of is a session of the host's being put in, not an edit. |

Which thread may touch what: ARCHITECTURE.md, "State".

## Cross-instance and the multiview — `state/InstanceRegistry.h`, `state/SharedInstances.h`, `ui/MultiView.h`

Every ST plug-in is its own binary (own JUCE, own shell), so cross-plug-in features go through one process-wide,
plain-C registry (`st::shared::Registry`, found by name through the Objective-C runtime, on Windows through a named
section, on Linux through a memfd; layout frozen, versioned).
`InstanceRegistry::get()` is this binary's view of it: `getAllInstances()` lists every ST instance in the process
(kind, number, host track name / colour, `local` ProcessorBase* for this binary's own), `getInstances()` only this
binary's. ProcessorBase registers itself; call `unregisterInstance()` first thing in your processor's destructor.
Listeners get `instancesChanged()` (async) and `instanceRemoved (uid, local)` synchronously on the message thread
before the instance is destroyed — drop it and never call into it again.

**Multiview** (`st::MultiView`): a full-editor overlay with one row per track (grouped by the host's track name;
Logic sends it to AUs as the context name) and every ST plug-in on that track as a card in it, `Options::leftmostKind`
first (ST EQ and ST Sat use "ST EQ"). `Options::requiredKind` shows only tracks that have a card of that kind (with every
other ST plug-in on them), `Options::orderFor` sorts rows by a key of this binary's instances, `Options::title` names the
view (ST DC: "Drum Multiview", only drum tracks, in kit order), `Options::glowFor` gives a card a red glow. The cards share
the width of their row by `getStripWidth (height)`; with many of them, or with "Small" in the header, they are small ones.
A closed card is a picture, only its power button works; a click opens it (`openCard (uid, animate)`): it widens to the
full card, the others on the track fold to tabs, and a click beside it or Esc closes it. The search looks through track
names, plug-in names and the words of `getCard()`. The track list on the right scrolls along, and the window over it
covers exactly the rows on screen; it can be dragged.

A plug-in brings a card with four overrides of `ProcessorBase`:

| | |
|---|---|
| `getCard()` | name, glyph (SVG path in an 18 x 18 box) and more words for the search (style, key, ...) |
| `getCardBypass()` | the parameter behind the power button; nullptr hides the button |
| `createStripView()` | the card, an `st::CardView` |
| `getStripWidth (height)` | `st::CardView::widthFor (height, weight, knobs)`; weight 1 = an ordinary card |

`st::CardView` (`ui/CardView.h`) draws the frame, name, power button, the heading (a chip with a menu or a toggle, and a
word beside it) and the knobs, and handles the mouse. The plug-in's class gives it `paintPicture (g, area, mode)` for the
three modes `small`, `normal` and `open`, `advance (dt)` (true when the picture has changed), `getHeading()`,
`getKnobs()` and, for things to drag or click in the picture of an open card, `getHandles (picture)`. The helpers in
`st::card::` draw what the family's cards share: frequency grid, curves and fills, pills, rings, text, and `Spectrum` /
`History` for live sound. Tests: `<st_shell/testing/st_cards.h>` has `checkCard (processor, report)` (every size, knobs,
handles, power button) and `shootCard (processor, file)` (a sheet with every size).

A card of this binary is the real component; a card of another binary is a remote view: its owner renders it off screen
into pixels and gets mouse events forwarded (no keyboard, menus open natively at the mouse). So never capture the mouse in
a card: a knob's `HeldPointer` only tells that it wants to, and the plug-in showing the card hides the pointer and brings it back. What kind
of wheel event it is (trackpad, after the fingers have left) goes along. A plug-in built with an older shell shows its old module, without a name for the tab or a power button here.

**Pins are shared** by every ST plug-in in the process
(`InstanceRegistry::get/isRowPinned / setRowPinned / unpinRows`, a second plain-C structure `st::shared::Pins` next to
the registry): pin a track in any plug-in's multiview and it's pinned in all of them. With `requiredKind`, a pinned
track without that kind isn't shown (it stays pinned for the others) and "Unpin All" unpins only the rows shown.
Pins live in memory, not in the session. Open it from `HeaderBar::setMultiViewCallback` (ST Sat)
or your own button (ST EQ's bottom bar). Tested across binaries in ST EQ's tests (they load the ST Sat AU) and in
`tests/Vst3HostTests.cpp` (any set of built VST3s, also on Windows and Linux).

## Brand — `core/Brand.h`

`st::kCompanyName` ("Stokarski Studios", = cmake `ST_COMPANY_NAME`) names the company in hosts and the folders the
plug-ins keep files in (`~/Library/Audio/Presets/<company>/`, `~/Library/Application Support/<company>/`). Use it,
never a literal. `adoptLegacyFolder (dir, legacy)` moves a folder from the old "ST Audio" location
(`kLegacyCompanyName`) on first use; PresetManager and the shared settings already do (ST Split for its plug-in cache).

## Platform — `core/Platform.h`

`st::platform::kCmdKey` / `kAltKey` ("Cmd" / "Option", on Windows "Ctrl" / "Alt") and `kShowInFileBrowser` for tooltips
and menu items. Never write a Mac key name in a string. More in [WINDOWS.md](WINDOWS.md).

## Adding a component

Put it in the right layer, register it in the aggregator, use theme tokens, add it to this table, and use it from a
plugin (or `examples/MinimalPlugin`) so it's compiled and seen.

## Per-user settings — `state/UserSettings.h`

`userSettings::getBool / setBool / getInt / setInt / getString / setString (key, ...)`: preferences of the person, shared by every instance and
never part of a session or preset (tooltips, frame rate cap, ST EQ's frequency scale view). `userSettings::addListener`
(a `Listener` with `userSettingsChanged()`, message thread) lets open editors follow a change at once: listeners hear
straight away when any instance of the same plug-in changes a setting, and within about half a second when another ST
plug-in or another process changes the file (it is watched while anyone listens).

## Update popup — `state/UpdateCheck.h`, `ui/UpdateNotice.h`

Every `EditorBase` has it; a plug-in does nothing. When a window is on screen, `UpdateOffer` lets `UpdateCheck` ask the website
(`https://www.stokarskistudios.com/api/versions`, at most every 6 hours for all ST plug-ins together, in the background) and shows
`UpdateNotice` if the plug-in is older. A click opens `https://www.stokarskistudios.com/download` in the browser. After one popup no
ST plug-in shows another for 24 hours. "Check for Updates" in the settings menu switches it off.

- The plug-in is found by its product name: "ST EQ" is `st-eq` on the website. One the website doesn't list never sees the popup.
- Tests and render tools never ask the website (their processor has no wrapper type). `EditorBase::showUpdateNotice ("9.9.9")`
  shows the popup for a snapshot (ST Sat: `30_update_popup`).
- To see it for real, build with a lower `VERSION` and remove `updatesCheckedAt` / `updateOfferedAt` from `settings.settings`.
