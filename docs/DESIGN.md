# ST design language

The goal: plugins that feel expensive, dark and calm, and are unmistakably ours. Users of these plugins notice details,
so details are the job.

Reference: ST Sat (`../st-sat`, screenshot in its README). Compare every new UI against it.

## 1. Composition

- **The whole window is the display.** A warm, deep-red-to-near-black gradient fills the editor
  (`EditorBase::paintBackground`, cached). The main visualisation (spectrum, bands, curves) covers the
  full width behind everything; there are no boxed "cards" or section borders.
- **Header floats over the display**: small curved logo tab top-left ("ST" + product name), then text-only
  buttons: undo / redo icons, `A/B` (inactive letter dimmed), `Copy`, `‹ preset name ›`, `Save`, gear. No bar, no boxes.
  Provided by `st::HeaderBar` (part of `EditorBase`).
- **Controls float in a translucent bar** over the lower part of the display (ST Sat: `FloatingBandPanel`):
  a short rounded bar (`Theme::glassPanel`) with grey buttons sitting *on its top edge* and knobs *hanging*
  from it, captions below the bar. The bar glides to whatever it edits (selected band) with easing.
- **Detail lives in popovers**, opened from a small `•••` next to a control: `st::Popover`. Keep the main
  surface simple; put depth (thresholds, ratios, reverb shape) one click away.
- **Bottom**: modulation tiles (`st::ModulationStrip`), then a dark footer tray (`st::paint::tray`) with
  text-only settings on the left and master values (In / Mix / Out / Pan) on the right.

## 2. Colour (always via `st::Theme::get()`)

| Token | Use |
|---|---|
| `bg0..bg4` | near-black warm surfaces, darkest to lightest |
| `displayTop`, `displayGlow` | window gradient top; selected-band column light |
| `knobLight`, `knobDark`, `buttonTop`, `buttonBottom` | the "hardware" greys of knobs, buttons, handles |
| `glassPanel` | translucent control bar |
| `text`, `textDim`, `textFaint` | three text levels; captions use `text` at ~0.9 alpha |
| `accent` (red) / `accent2` (warm orange-red) | identity: rims, selection, curves |
| `spectrum` | warm analyser line |
| `series[8]` | modulation sources (green, cyan, blue, indigo, violet, magenta, orange, yellow) |

A new plugin may change `accent`/`accent2` (and `displayTop`/`displayGlow`) for its own identity — set them once
at startup. The red display haze is ST Sat's identity: ST EQ sets a neutral graphite display and neutral
surfaces (`bg0..bg4`, `glassPanel`, `spectrum`) in its processor constructor. Everything else stays shared.

### Silk style

`Theme::get().style = Theme::Style::silk` (opt-in, set once next to the colours; ST Sat `Source/ui/Look.cpp`) switches
every shared control to the quieter language: smoked glass panels, softly lifted tabs with small triangles, knobs as dark
discs with an open outline and a value arc, sentence-case captions, plain modulation tiles with thin trails. No red:
controls take the colour of the band they belong to, white is kept for values and their marks. Its inks and faces are the
`silk...` tokens. The default `classic` style is unchanged, so a shared control that gains a silk drawing must keep the
classic one. Section 4 describes the classic look.

## 3. Type

Inter (embedded). `st::fonts::caption()` for control captions: uppercase, semibold, tracked, ~11 px (silk style: as
written, semibold; pass the text through `fonts::captionText`).
Values and names: `fonts::medium` 11–14 px. Never use the system font directly.

## 4. Controls — the specific look

- **Knobs** (`st::Knob`): matte grey disc, soft drop shadow, a **white crescent pointer** at the rim with a fine
  dark tick (`paint::knobDisc`). Caption below; hovering/dragging swaps the caption for the value. A faint light ring
  on hover. **Hero controls** (Drive, Level...) use `Look::ringed`: a thick red rim with white index ticks; the rim
  is a real control (`setRimParameter`) — e.g. stereo spread or pan — with L/R markers. Modulation shows as a coloured
  arc outside the knob that can be dragged to change depth, plus a coloured dot after the caption.
- **Faders** (`st::Fader`): thin dark slot + grey **pill cap** with a centre dash (`paint::pillHandle`).
- **Buttons**: grey hardware faces (`paint::greyButton`) for things that sit on the control bar (power, style, S/M, ×);
  text-only `st::FlatButton` in header/footer; `•••` flat buttons open popovers.
- **Band island** (EQ-style plugins, ST EQ `BandIsland`): a floating panel of smoked glass with a gently arched top
  edge. The arch carries the frequency ruler (`st::FrequencyScale`), which changes view with what the user does;
  below it a recessed hero knob and smaller ones (`Look::glass`), plain rounded menus and a row of quiet icons.
  Everything takes the band's colour; white is kept for values, the ruler's grips and the hero knob's range marker.
  Secondary features expand *in place* (ST EQ: dynamics widen the island) rather than opening a popover.
- **Display handles**: the same pill caps for draggable band handles; crossovers are dashed lines with small dark
  grip buttons (tent glyph).
- **Dropdowns**: grey style on the bar, flat "Caption Value ▾" style in the footer. Menus are **native** (`st::showMenu`).

## 5. Lines, light and depth

- **Lines fade at their ends.** Dividers, level lines, crossover lines, tray edges: use `paint::fadedLine` or a
  gradient. A line that stops abruptly looks cheap.
- **Highlights are tapered**: edge lights brightest in the middle, fading to the corners.
- **Shadows stay inside bounds.** Give floating components a margin (`st::Popover::margin`) so soft shadows don't get
  clipped into dark rectangles. Grey buttons keep their 1.5 px shadow inside the component.
- **Glows are subtle**: modulation trails (`ModulationTrails`) are soft pooled light, never neon.
- **Selected things are lit, not boxed**: a selected band gets light pouring down its column with soft inner edges.

## 6. Motion

- Everything eases with `st::Animated` (exponential approach) on a `st::FrameClock`: in step with the monitor (60 / 120 /
  144 Hz), analysers compute a fresh FFT on every frame, meters move on every frame. Settings > "Cap Frame Rate (60 fps)"
  (shared by every ST plug-in) trades that for power on high-refresh screens; the speed of motion is the same either way.
- Panels glide to their target; replaced panels cross-fade; popovers fade + slide up ~10 px.
- No motion without purpose; nothing bounces.

## 7. Interaction conventions

- Drag vertical to change, **shift = fine**, **double-click = type a value**, **cmd-click (ctrl on Windows) or alt-click = reset**,
  mouse wheel nudges, right-click = native context menu (with host automation items).
- **Weight**: controls move slowly and evenly, as if the dials had weight, and the same everywhere. `ui/Gestures.h` (`st::feel`) is the one
  place for the numbers; no plug-in has its own, and nothing accelerates with the hand or glides after it:
  - a drag over the whole range is **480 px**; decibels never move faster than 0.1 dB per pixel (60 dB = 600 px, 640 px at most). Lists of
    a few entries need 24 px per entry, at least 240 px in all; whole numbers of which there are many, such as notes, never less than 6 px
    each, up to 768 px in all.
  - **Shift** is a fifth of that in every drag, and can come and go during it without a jump.
  - one **notch of the wheel** is 0.2 dB, or 0.5 % of the range, with Shift a quarter of it; it always changes the value, also where the
    parameter's own steps are coarser. In a list it is one entry. A trackpad moves by the same amounts smoothly, and nothing moves
    after the fingers have left it. One turn is one undo step.
  - while a knob, number or slider turns, the pointer is hidden, and afterwards it is back where the drag began.
- Display: handles lie under the pointer and stay there (1:1, visible pointer; only Shift slows them down). Drag them vertically (ST Sat:
  band level), crossovers horizontally, double-click empty space to add.
- A handle or line in a display answers like a knob: double-click types its value (in place, `ValueEntry`), cmd-click or alt-click resets
  it, right-click opens the parameter's menu (`st::showParameterMenu`), the wheel turns it. A threshold line can be taken anywhere along it.
  Exceptions: in an EQ alt-click on a dot bypasses the band, shift-cmd-click inverts its gain, and where several bands can be selected
  cmd-click selects. A handle that moves in two directions has nothing to type: there a double-click resets.
- A menu whose choice changes the latency ignores the wheel (`Dropdown::setTakesWheel (false)`), and switches never answer to it.
- **Delta**: a click switches it, press and hold listens while held (`ToggleChip::setPressAndHold`). Presets and A/B leave Delta and Bypass
  as they are.
- Esc / × / click-outside closes popovers. Cmd-Z / Cmd-Shift-Z undo/redo everywhere.
- Tooltips on everything non-obvious (one plain sentence).

## 8. Checklist for any UI change

- [ ] Uses Theme tokens, `fonts::`, `icons::`; no hard-coded colours.
- [ ] No hard line ends; no clipped shadows; no overlapping controls at 100% and 75% scale.
- [ ] Hover, drag, disabled and modulated states look right.
- [ ] Menus via `st::showMenu`.
- [ ] Snapshot rendered and inspected (QUALITY.md), including popovers.
