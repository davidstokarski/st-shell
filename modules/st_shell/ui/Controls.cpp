namespace st
{

// Silk style: footer text sizes
static juce::Font flatCaptionFont() { return Theme::get().isSilk() ? fonts::medium (14.0f) : fonts::medium (13.5f); }
static juce::Font flatValueFont()   { return Theme::get().isSilk() ? fonts::semibold (14.0f) : fonts::medium (13.5f); }

//==============================================================================
ToggleChip::ToggleChip (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& t, juce::Colour on)
    : ParameterControl (p, um), text (t), onColour (on.isTransparent() ? Theme::get().accent : on)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void ToggleChip::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool on = isOn();
    const bool over = isMouseOver();
    const float rad = juce::jmin (r.getHeight() * 0.5f, t.radius);

    if (flat && t.isSilk())
    {
        // a small light in front of the text
        g.setFont (flatValueFont());
        const float tw = fonts::stringWidth (g.getCurrentFont(), text);
        auto area = r.withSizeKeepingCentre (tw + 13.0f, r.getHeight());
        const auto dot = juce::Rectangle<float> (4.8f, 4.8f).withCentre ({ area.getX() + 2.4f, area.getCentreY() + 0.5f });
        if (on) { g.setColour (t.text); g.fillEllipse (dot); }
        else    { g.setColour (t.textFaint); g.drawEllipse (dot.reduced (0.5f), 1.0f); }
        g.setColour (on || over ? t.text : t.textFaint);
        g.drawText (text, area.withTrimmedLeft (13.0f).withRight (area.getRight() + 2.0f), juce::Justification::centredLeft, false);
        return;
    }

    if (flat)
    {
        g.setFont (fonts::medium (13.5f));
        const float tw = fonts::stringWidth (g.getCurrentFont(), text);
        auto area = r.withSizeKeepingCentre (tw + 14.0f, r.getHeight());
        g.setColour (on ? onColour : juce::Colours::black.withAlpha (0.6f));
        g.fillRoundedRectangle (juce::Rectangle<float> (16.0f, 3.0f).withCentre ({ area.getCentreX(), r.getY() + 3.0f }), 1.5f);
        if (on)
        {
            g.setColour (onColour.withAlpha (0.25f));
            g.fillRoundedRectangle (juce::Rectangle<float> (22.0f, 7.0f).withCentre ({ area.getCentreX(), r.getY() + 3.0f }), 3.0f);
        }
        g.setColour (over ? t.text : t.text.withAlpha (on ? 0.92f : 0.6f));
        g.drawText (text, area, juce::Justification::centred, false);
        return;
    }

    if (t.isSilk())
    {
        const auto c = onColour.isTransparent() ? t.accent : onColour;
        paint::liftedTab (g, r, 6.4f, over, on ? c : juce::Colour());
        const auto fg = on ? c.interpolatedWith (juce::Colours::white, 0.2f) : (over ? t.text : t.silkInkQuiet);
        if (icon.has_value() && text.isEmpty())
            icons::draw (g, *icon, r.withSizeKeepingCentre (14.0f, 14.0f), fg, 1.6f);
        else
        {
            g.setColour (fg);
            g.setFont (fonts::bold (juce::jlimit (10.5f, 12.8f, r.getHeight() * 0.58f)));
            g.drawText (text, r, juce::Justification::centred, false);
        }
        return;
    }

    if (grey)
    {
        paint::greyButton (g, r, t.radius - 1.0f, over, false);
        const auto fg = on ? onColour.brighter (0.3f) : (over ? t.text : t.text.withAlpha (0.8f));
        if (icon.has_value() && text.isEmpty())
            icons::draw (g, *icon, r.reduced (r.getHeight() * 0.22f), fg, 1.8f);
        else
        {
            g.setColour (fg);
            g.setFont (fonts::semibold (juce::jlimit (10.0f, 13.0f, r.getHeight() * 0.5f)));
            g.drawText (text, r, juce::Justification::centred, false);
        }
        if (on)
        {
            g.setColour (onColour.withAlpha (0.9f));
            g.fillRoundedRectangle (r.withTop (r.getBottom() - 2.5f).reduced (4.0f, 0.0f), 1.0f);
        }
        return;
    }

    if (on)
    {
        g.setColour (onColour.withAlpha (0.16f));
        g.fillRoundedRectangle (r, rad);
        g.setColour (onColour.withAlpha (0.75f));
        g.drawRoundedRectangle (r, rad, 1.0f);
    }
    else
    {
        g.setColour (over ? t.bg4 : t.bg3);
        g.fillRoundedRectangle (r, rad);
        g.setColour (t.stroke);
        g.drawRoundedRectangle (r, rad, 1.0f);
    }

    const auto fg = on ? onColour.brighter (0.2f) : (over ? t.text : t.textDim);

    if (icon.has_value() && text.isEmpty())
    {
        icons::draw (g, *icon, r.reduced (r.getHeight() * 0.18f), fg, 1.7f);
    }
    else
    {
        auto content = r.reduced (6.0f, 0.0f);
        if (icon.has_value())
        {
            icons::draw (g, *icon, content.removeFromLeft (r.getHeight() * 0.8f).reduced (2.0f), fg, 1.6f);
            content.removeFromLeft (2.0f);
        }
        g.setColour (fg);
        g.setFont (fonts::make (juce::jlimit (9.5f, 12.5f, r.getHeight() * 0.48f), fonts::Weight::semibold, 0.04f));
        g.drawText (text, content, icon.has_value() ? juce::Justification::centredLeft : juce::Justification::centred, false);
    }
}

void ToggleChip::mouseDown (const juce::MouseEvent& e)
{
    if (! pressAndHold || e.mods.isPopupMenu()) return;
    wasOn = isOn();
    pressedAt = juce::Time::getMillisecondCounterHiRes();
    beginEdit();                                      // one gesture from press to release
    setNormalisedDuringEdit (inverted ? 0.0f : 1.0f);
    StateUndoManager::writePastOf (undo, param);
}

/** Ends a press. Only a click that has changed something is a step of the history. */
void ToggleChip::letGo (bool on)
{
    if (! gestureActive) return;
    setNormalisedDuringEdit (on != inverted ? 1.0f : 0.0f);
    StateUndoManager::writePastOf (undo, param, on != wasOn ? std::optional<float> (param.convertFrom0to1 (wasOn != inverted ? 1.0f : 0.0f)) : std::nullopt);
    endEdit();
}

void ToggleChip::mouseUp (const juce::MouseEvent& e)
{
    if (gestureActive)
    {
        const bool held = juce::Time::getMillisecondCounterHiRes() - pressedAt > 350.0;
        letGo (! held && (getLocalBounds().contains (e.getPosition()) ? ! wasOn : wasOn));
        return;
    }
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    if (getLocalBounds().contains (e.getPosition()))
        setNormalisedAsGesture (normValue >= 0.5f ? 0.0f : 1.0f);
}

//==============================================================================
Segmented::Segmented (juce::RangedAudioParameter& p, juce::UndoManager* um, juce::StringArray overrideLabels)
    : ParameterControl (p, um), accent (Theme::get().accent)
{
    if (overrideLabels.size() > 0) labels = overrideLabels;
    else if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (&p)) labels = c->choices;
    else labels = { "Off", "On" };

    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

int Segmented::getIndex() const
{
    return juce::jlimit (0, getNumChoices() - 1, juce::roundToInt (normValue * (float) (getNumChoices() - 1)));
}

int Segmented::indexAt (juce::Point<float> p) const
{
    const float w = (float) getWidth() / (float) juce::jmax (1, getNumChoices());
    return juce::jlimit (0, getNumChoices() - 1, (int) (p.x / w));
}

void Segmented::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const float rad = juce::jmin (r.getHeight() * 0.5f, t.isSilk() ? 7.0f : t.radius);

    g.setColour (t.isSilk() ? t.silkWell.withAlpha (0.8f) : t.bg1);
    g.fillRoundedRectangle (r, rad);
    g.setColour (t.stroke);
    g.drawRoundedRectangle (r, rad, 1.0f);

    const int n = getNumChoices();
    const float w = r.getWidth() / (float) n;
    const int sel = getIndex();

    for (int i = 0; i < n; ++i)
    {
        auto seg = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight());

        if (i == sel)
        {
            auto pill = seg.reduced (2.0f);
            if (t.isSilk())
                paint::liftedTab (g, pill, rad - 2.0f, false, accent);
            else
            {
                g.setColour (t.bg4);
                g.fillRoundedRectangle (pill, rad - 2.0f);
                g.setColour (accent.withAlpha (0.55f));
                g.drawRoundedRectangle (pill, rad - 2.0f, 1.0f);
            }
        }

        g.setColour (i == sel ? t.text : (i == hoverIndex ? t.text.withAlpha (0.8f) : t.textDim));
        g.setFont (fonts::make (juce::jlimit (9.5f, 12.0f, r.getHeight() * 0.46f), fonts::Weight::semibold, 0.03f));
        g.drawText (labels[i], seg, juce::Justification::centred, false);
    }
}

void Segmented::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    const int n = getNumChoices();
    if (n > 1)
        setNormalisedAsGesture ((float) indexAt (e.position) / (float) (n - 1));
}

void Segmented::mouseMove (const juce::MouseEvent& e)
{
    const int i = indexAt (e.position);
    if (i != hoverIndex) { hoverIndex = i; repaint(); }
}

//==============================================================================
Dropdown::Dropdown (juce::RangedAudioParameter& p, juce::UndoManager* um)
    : ParameterControl (p, um), accent (Theme::get().accent)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

int Dropdown::getNumChoices() const
{
    if (list.size > 0) return list.size;
    if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (&param)) return c->choices.size();
    return juce::jmax (2, param.getNumSteps());
}

int Dropdown::getIndex() const
{
    if (list.size > 0) return juce::jlimit (0, list.size - 1, list.current());
    return juce::jlimit (0, getNumChoices() - 1, juce::roundToInt (normValue * (float) (getNumChoices() - 1)));
}

juce::String Dropdown::getValueText() const { return list.size > 0 ? list.name (getIndex()) : param.getCurrentValueAsText(); }

void Dropdown::choose (int index)
{
    if (list.size > 0) { if (index != getIndex()) list.choose (index); repaint(); }
    else setNormalisedAsGesture ((float) index / (float) juce::jmax (1, getNumChoices() - 1));
}

juce::Rectangle<float> Dropdown::leftArrow() const
{
    auto r = getLocalBounds().toFloat();
    return r.removeFromLeft (r.getHeight() * 0.9f);
}

juce::Rectangle<float> Dropdown::rightArrow() const
{
    auto r = getLocalBounds().toFloat();
    return r.removeFromRight (r.getHeight() * 0.9f);
}

void Dropdown::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool over = isMouseOver (true);
    const float rad = juce::jmin (t.radius, r.getHeight() * 0.5f);

    if (flat)
    {
        g.setFont (flatCaptionFont());
        const auto value = getValueText();
        const float wc = caption.isNotEmpty() ? fonts::stringWidth (g.getCurrentFont(), caption + "  ") : 0.0f;
        const float wv = fonts::stringWidth (flatValueFont(), value) + (t.isSilk() ? 1.0f : 0.0f);
        auto area = r.withSizeKeepingCentre (wc + wv + 16.0f, r.getHeight());
        g.setColour (t.textFaint.brighter (over ? 0.3f : 0.0f));
        g.drawText (caption, area.removeFromLeft (wc), juce::Justification::centredLeft, false);
        g.setFont (flatValueFont());
        g.setColour (over || t.isSilk() ? t.text : t.text.withAlpha (0.85f));
        g.drawText (value, area.removeFromLeft (wv), juce::Justification::centredLeft, false);
        if (t.isSilk()) { paint::menuArrow (g, area.getCentre().translated (1.5f, 0.5f), over ? t.text : t.textDim, 7.6f); return; }
        juce::Path tri;
        const auto c = area.getCentre().translated (2.0f, 0.0f);
        tri.addTriangle (c.x - 4.0f, c.y - 2.0f, c.x + 4.0f, c.y - 2.0f, c.x, c.y + 3.0f);
        g.setColour (t.textDim);
        g.fillPath (tri);
        return;
    }

    if (t.isSilk() && ! arrows)
    {
        // a softly lifted tab: [glyph] text ... triangle
        paint::liftedTab (g, r, 6.4f, over && isEnabled());
        auto c = r.withTrimmedLeft (9.0f).withTrimmedRight (7.0f);
        const auto tri = c.removeFromRight (6.4f);
        c.removeFromRight (2.0f);
        paint::menuArrow (g, tri.getCentre().translated (0.0f, 0.3f), over ? t.text : t.textDim, 6.4f);
        if (glyph)
        {
            glyph (g, c.removeFromLeft (14.0f), accent);
            c.removeFromLeft (4.0f);
        }
        if (caption.isNotEmpty())
        {
            g.setFont (fonts::medium (juce::jmin (12.6f, r.getHeight() * 0.56f)));
            g.setColour (t.textFaint);
            g.drawText (caption, c.removeFromLeft (fonts::stringWidth (g.getCurrentFont(), caption) + 7.0f), juce::Justification::centredLeft, false);
        }
        g.setFont (fonts::semibold (juce::jmin (12.8f, r.getHeight() * 0.58f)));
        g.setColour (isEnabled() ? t.text : t.textFaint);
        g.drawText (getValueText(), c, juce::Justification::centredLeft, true);
        return;
    }

    if (grey)
        paint::greyButton (g, r, t.radius - 1.0f, over, false);
    else
    {
        g.setColour (over ? t.bg4 : t.bg3);
        g.fillRoundedRectangle (r, rad);
        g.setColour (t.stroke);
        g.drawRoundedRectangle (r, rad, 1.0f);
    }

    auto content = r.reduced (large ? 12.0f : 8.0f, 0.0f);

    if (arrows)
    {
        icons::draw (g, icons::Icon::chevronLeft, leftArrow().reduced (r.getHeight() * 0.28f), t.textDim, 1.8f);
        icons::draw (g, icons::Icon::chevronRight, rightArrow().reduced (r.getHeight() * 0.28f), t.textDim, 1.8f);
        content = r.reduced (r.getHeight() * 0.9f, 0.0f);
    }
    else
    {
        icons::draw (g, icons::Icon::chevronDown, content.removeFromRight (r.getHeight() * 0.5f).withSizeKeepingCentre (r.getHeight() * 0.42f, r.getHeight() * 0.42f),
                     over ? t.text : t.textDim, 1.8f);
    }

    if (caption.isNotEmpty())
    {
        auto capArea = content.removeFromLeft (fonts::stringWidth (fonts::caption (10.0f), caption.toUpperCase()) + 10.0f);
        paint::caption (g, caption, capArea, t.textFaint, juce::Justification::centredLeft, 10.0f);
    }

    const auto text = getValueText();
    g.setColour (t.text);
    g.setFont (large ? fonts::semibold (juce::jmin (17.0f, r.getHeight() * 0.5f)) : fonts::medium (juce::jmin (13.0f, r.getHeight() * 0.5f)));
    g.drawText (text, content, arrows ? juce::Justification::centred : juce::Justification::centredLeft, true);
}

void Dropdown::step (int delta)
{
    const int n = getNumChoices();
    choose ((getIndex() + delta + n) % n);
}

void Dropdown::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }

    if (arrows)
    {
        if (leftArrow().contains (e.position))  { step (-1); return; }
        if (rightArrow().contains (e.position)) { step (+1); return; }
    }

    juce::PopupMenu menu;
    const int current = getIndex();

    if (buildMenu)
        menu = buildMenu (current);
    else if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (&param))
        for (int i = 0; i < c->choices.size(); ++i)
            menu.addItem (i + 1, c->choices[i], true, i == current);

    ::st::showMenu (menu, this, [safe = juce::Component::SafePointer<Dropdown> (this)] (int result)
                        {
                            if (safe != nullptr && result > 0) safe->choose (result - 1);
                        });
}

void Dropdown::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! wheel) return;
    const float steps = -feel::wheelSteps (e, w);                 // up = to the entry above
    if (list.size <= 0) { wheelTurn.turnBy (param, undo, steps); return; }
    if (const int by = wheelTurn.entries (this, steps); by != 0)
    {
        ValueEntry::closeAny();
        choose (juce::jlimit (0, list.size - 1, getIndex() + by));
    }
}

//==============================================================================
NumberBox::NumberBox (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& c)
    : ParameterControl (p, um), caption (c), accent (Theme::get().accent)
{
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

void NumberBox::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool over = isMouseOver() || drag.isActive();
    paintModulation (g);

    if (flat)
    {
        g.setFont (flatCaptionFont());
        const auto value = param.getCurrentValueAsText();
        const float wc = caption.isNotEmpty() ? fonts::stringWidth (g.getCurrentFont(), caption + " ") + (t.isSilk() ? 3.0f : 0.0f) : 0.0f;
        const float wv = fonts::stringWidth (flatValueFont(), value) + (t.isSilk() ? 1.0f : 0.0f);
        auto area = r.withSizeKeepingCentre (wc + wv, r.getHeight());
        g.setColour (t.textFaint);
        g.drawText (caption, area.removeFromLeft (wc), juce::Justification::centredLeft, false);
        g.setFont (flatValueFont());
        g.setColour (over || t.isSilk() ? t.text : t.text.withAlpha (0.85f));
        if (! valueEntry.isOpen()) g.drawText (value, area, juce::Justification::centredLeft, false);
        return;
    }

    g.setColour (over ? t.bg4 : t.bg3);
    g.fillRoundedRectangle (r, t.radiusSmall + 1.0f);
    g.setColour (drag.isActive() ? accent.withAlpha (0.6f) : t.stroke);
    g.drawRoundedRectangle (r, t.radiusSmall + 1.0f, 1.0f);

    auto content = r.reduced (8.0f, 0.0f);
    if (caption.isNotEmpty())
    {
        paint::caption (g, caption, content, t.textFaint, juce::Justification::centredLeft, 9.5f);
    }
    g.setColour (t.text);
    g.setFont (fonts::semibold (juce::jmin (12.5f, r.getHeight() * 0.52f)));
    g.drawText (param.getCurrentValueAsText(), content, caption.isNotEmpty() ? juce::Justification::centredRight : juce::Justification::centred, false);
}

void NumberBox::mouseDown (const juce::MouseEvent& e)
{
    if (e.getNumberOfClicks() < 3) ValueEntry::closeAny();     // what was typed comes before this gesture
    if (e.mods.isPopupMenu()) { showContextMenu (modulation.addMenuItems); return; }
    if (e.mods.isAltDown()) { resetToDefault(); return; }
    if (e.mods.isCommandDown())
    {
        if (Knob::doubleClickEntersValue()) resetToDefault();
        else showTextEntry();
        return;
    }
    if (overModulationBar (e.position))
    {
        // away from the value = more: a range to both sides is taken by either end
        const auto track = getModulationTrack();
        const bool left = e.position.x < track.getX() + normValue * track.getWidth();
        depthSign = mod.lo < normValue - 0.01f && mod.hi > normValue + 0.01f && left ? -1.0f : 1.0f;
        if (modulation.depthBegin) modulation.depthBegin();
        depthDrag.begin (*this, e, normValue, track.getWidth(), ValueDrag::Axis::horizontal, false);   // the bar's end follows the pointer
        repaint();
        return;
    }
    beginEdit();
    drag.begin (*this, e, normValue, feel::pixelsFor (param));
}

void NumberBox::mouseDrag (const juce::MouseEvent& e)
{
    if (depthDrag.isActive())
    {
        depthDrag.move (e);
        if (modulation.depthDrag) modulation.depthDrag (depthSign * depthDrag.getLastStep());
        updateModulation();
        return;
    }
    if (! drag.isActive()) return;
    const float to = drag.move (e);
    if (juce::exactlyEqual (drag.getLastStep(), 0.0f)) return;
    valueEntry = {};                                           // left open by the third press of a triple click: the drag counts
    setNormalisedDuringEdit (to);
    repaint();
}

void NumberBox::mouseUp (const juce::MouseEvent& e)
{
    if (depthDrag.isActive()) { depthDrag.end (e); mouseMove (e); repaint(); return; }
    if (! drag.isActive()) return;
    endEdit();
    repaint();
    drag.end (e);
}

void NumberBox::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) { turnWheel (param, e, w); }

void NumberBox::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu() || overModulationBar (e.position)) return;
    if (Knob::doubleClickEntersValue()) showTextEntry();
    else resetToDefault();
}

void NumberBox::showTextEntry()
{
    auto area = getLocalBounds();
    if (flat && caption.isNotEmpty())   // the caption stays, the field takes the value's place
    {
        const float wc = fonts::stringWidth (flatCaptionFont(), caption + " ") + 3.0f;
        const float wv = fonts::stringWidth (flatValueFont(), param.getCurrentValueAsText()) + 1.0f;
        const int left = juce::roundToInt (((float) getWidth() - wc - wv) * 0.5f + wc) - 4;
        area = area.withLeft (juce::jlimit (0, juce::jmax (0, getWidth() - 48), left));
    }
    openValueEntry (area.withSizeKeepingCentre (juce::jmin (area.getWidth(), 76), juce::jmin (area.getHeight(), 20)));
}

//==============================================================================
// The modulation of a number box
juce::Rectangle<float> NumberBox::getModulationTrack() const
{
    return getTextArea().reduced (6.0f, 0.0f).removeFromBottom (2.2f).translated (0.0f, (float) getHeight() > 28.0f ? 1.0f : -1.2f);
}

juce::Rectangle<float> NumberBox::getModulationBar() const
{
    if (! mod.active) return {};
    const auto track = getModulationTrack();
    return track.withX (track.getX() + mod.lo * track.getWidth()).withWidth (juce::jmax (track.getHeight(), (mod.hi - mod.lo) * track.getWidth()));
}

bool NumberBox::overModulationBar (juce::Point<float> p) const
{
    return mod.active && modulation.depthDrag != nullptr && getModulationBar().expanded (4.0f).contains (p);
}

void NumberBox::setModulationZoneBinding (int, Binding b)
{
    modulation = std::move (b);
    if (! modulation.display) { modClock.reset(); mod = {}; repaint(); }
    else if (modClock == nullptr) modClock = std::make_unique<FrameClock> (*this, [this] (double) { updateModulation(); }, 30.0);
}

void NumberBox::setModulationZoneHint (int, bool show, juce::Colour c)
{
    if (show == dropHint && (! show || c == dropColour)) return;
    dropHint = show;
    if (show) dropColour = c;
    repaint();
}

void NumberBox::updateModulation()
{
    if (! modulation.display) return;
    const auto m = modulation.display (normValue);
    if (m.active == mod.active && m.colour == mod.colour && std::abs (m.current - mod.current) < 0.002f
        && std::abs (m.lo - mod.lo) < 0.001f && std::abs (m.hi - mod.hi) < 0.001f) return;
    mod = m;
    repaint (getModulationTrack().expanded (6.0f, 3.0f).getSmallestIntegerContainer());
}

void NumberBox::paintModulation (juce::Graphics& g)
{
    const auto& t = Theme::get();
    if (dropHint || dropHover)
    {
        g.setColour ((dropColour.isTransparent() ? t.modulation : dropColour).withAlpha (dropHover ? 0.34f : 0.15f));
        g.fillRoundedRectangle (getTextArea().reduced (0.5f), t.radiusSmall + 1.0f);
    }
    if (! mod.active) return;

    const auto track = getModulationTrack(), bar = getModulationBar();
    const auto colour = mod.colour.isTransparent() ? t.modulation : mod.colour;
    const bool on = barHover || depthDrag.isActive();
    g.setColour (juce::Colours::white.withAlpha (0.09f));
    g.fillRoundedRectangle (track, track.getHeight() * 0.5f);
    if (on)
    {
        g.setColour (colour.withAlpha (0.28f));
        g.fillRoundedRectangle (bar.expanded (1.3f), 2.4f);
    }
    g.setColour (colour.withAlpha (on ? 1.0f : 0.8f));
    g.fillRoundedRectangle (bar, bar.getHeight() * 0.5f);
    g.setColour (t.silkMark);
    g.fillEllipse (juce::Rectangle<float> (4.4f, 4.4f).withCentre ({ track.getX() + juce::jlimit (0.0f, 1.0f, mod.current) * track.getWidth(), track.getCentreY() }));
}

void NumberBox::mouseMove (const juce::MouseEvent& e)
{
    const bool over = overModulationBar (e.position);
    if (over == barHover) return;
    barHover = over;
    setMouseCursor (over ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor);
    repaint();
}

bool NumberBox::isInterestedInDragSource (const SourceDetails& d)
{
    int i = 0;
    juce::Colour c;
    return modulation.dropped != nullptr && isEnabled() && Knob::parseModulationDrag (d.description, i, c);
}

void NumberBox::itemDragEnter (const SourceDetails& d)
{
    int i = 0;
    juce::Colour c;
    if (Knob::parseModulationDrag (d.description, i, c)) dropColour = c;
    dropHover = true;
    repaint();
}

void NumberBox::itemDropped (const SourceDetails& d)
{
    dropHover = false;
    repaint();
    int i = 0;
    juce::Colour c;
    if (Knob::parseModulationDrag (d.description, i, c))
        if (auto fn = modulation.dropped) fn (i);
}

//==============================================================================
IconButton::IconButton (icons::Icon i, const juce::String& tip) : juce::Button (tip), icon (i), onColour (Theme::get().accent)
{
    setTooltip (tip);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void IconButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& t = Theme::get();
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool on = getToggleState();

    if (t.isSilk() && ! minimal && (drawBackground || over || on))
        paint::liftedTab (g, r, 6.4f, over, on ? onColour : juce::Colour());
    else if (! minimal && (drawBackground || over || on))
    {
        g.setColour (on ? onColour.withAlpha (0.16f) : (down ? t.bg4.brighter (0.05f) : over ? t.bg4 : t.bg3));
        g.fillRoundedRectangle (r, t.radius - 2.0f);
        if (drawBackground || on)
        {
            g.setColour (on ? onColour.withAlpha (0.6f) : t.stroke);
            g.drawRoundedRectangle (r, t.radius - 2.0f, 1.0f);
        }
    }

    auto fg = ! isEnabled() ? t.textFaint : on ? onColour : (over ? t.text : t.textDim);
    if (minimal && isEnabled() && ! on) fg = over ? t.text : t.text.withAlpha (0.78f);

    if (text.isEmpty())
    {
        icons::draw (g, icon, r.reduced (juce::jmax (3.0f, r.getHeight() * 0.2f)), fg, 1.7f);
    }
    else
    {
        auto c = r.reduced (8.0f, 0.0f);
        icons::draw (g, icon, c.removeFromLeft (r.getHeight() * 0.62f).reduced (1.0f), fg, 1.7f);
        g.setColour (fg);
        g.setFont (fonts::semibold (12.0f));
        g.drawText (text, c.withTrimmedLeft (5.0f), juce::Justification::centredLeft, false);
    }
}

//==============================================================================
void PillButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& t = Theme::get();
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool on = getToggleState();
    const auto oc = onColour.isTransparent() ? t.accent : onColour;
    const float rad = juce::jmin (t.radius - 1.0f, r.getHeight() * 0.5f);

    if (t.isSilk())
    {
        paint::liftedTab (g, r, 6.4f, over, on ? oc : juce::Colour());
        g.setColour (on || over ? t.text : t.silkInkQuiet);
        g.setFont (fonts::semibold (juce::jlimit (10.5f, 12.8f, r.getHeight() * 0.52f)));
        g.drawText (getButtonText(), r, juce::Justification::centred, false);
        return;
    }

    g.setColour (on ? oc.withAlpha (0.18f) : (down ? t.bg4.brighter (0.05f) : over ? t.bg4 : t.bg3));
    g.fillRoundedRectangle (r, rad);
    g.setColour (on ? oc.withAlpha (0.7f) : t.stroke);
    g.drawRoundedRectangle (r, rad, 1.0f);

    g.setColour (on ? oc.brighter (0.25f) : (over ? t.text : t.textDim));
    g.setFont (fonts::make (juce::jlimit (9.5f, 12.5f, r.getHeight() * 0.48f), fonts::Weight::semibold, 0.04f));
    g.drawText (getButtonText(), r, juce::Justification::centred, false);
}

//==============================================================================
Fader::Fader (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& c)
    : ParameterControl (p, um), caption (c)
{
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

juce::Rectangle<float> Fader::getTrack() const
{
    auto r = getLocalBounds().toFloat();
    if (caption.isNotEmpty()) r.removeFromBottom (14.0f);
    return r.reduced (0.0f, 11.0f);
}

juce::Rectangle<float> Fader::getCapBounds() const
{
    auto tr = getTrack();
    const float y = tr.getBottom() - normValue * tr.getHeight();
    const float w = juce::jmin ((float) getWidth() - 2.0f, 26.0f);
    return juce::Rectangle<float> (w, 15.0f).withCentre ({ tr.getCentreX(), y });
}

void Fader::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    auto tr = getTrack();

    // slot
    auto slot = tr.withSizeKeepingCentre (4.0f, tr.getHeight() + 6.0f);
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRoundedRectangle (slot, 2.0f);
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.drawLine (slot.getX(), slot.getBottom() + 0.5f, slot.getRight(), slot.getBottom() + 0.5f, 1.0f);

    // centre detent mark for bipolar ranges
    const float def = param.getDefaultValue();
    if (def > 0.05f && def < 0.95f)
    {
        const float y = tr.getBottom() - def * tr.getHeight();
        g.setColour (juce::Colours::white.withAlpha (0.18f));
        g.fillRect (tr.getCentreX() - 7.0f, y - 0.5f, 14.0f, 1.0f);
    }

    if (t.isSilk())
        paint::silkCap (g, getCapBounds().withSizeKeepingCentre (juce::jmin (22.0f, getCapBounds().getWidth()), 8.0f), isMouseOver() || drag.isActive());
    else
        paint::pillHandle (g, getCapBounds(), isMouseOver() || drag.isActive(), drag.isActive());

    if (caption.isNotEmpty())
    {
        auto cap = getLocalBounds().toFloat().removeFromBottom (14.0f);
        if (drag.isActive() || isMouseOver())
        {
            g.setColour (t.text);
            g.setFont (fonts::semibold (10.0f));
            g.drawText (param.getCurrentValueAsText(), cap.expanded (16.0f, 0.0f), juce::Justification::centred, false);
        }
        else
            paint::caption (g, caption, cap, t.textDim, juce::Justification::centred, 9.0f);
    }
}

void Fader::mouseDown (const juce::MouseEvent& e)
{
    if (e.getNumberOfClicks() < 3) ValueEntry::closeAny();     // (as in NumberBox)
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    if (e.mods.isAltDown()) { resetToDefault(); return; }
    if (e.mods.isCommandDown())
    {
        if (Knob::doubleClickEntersValue()) resetToDefault();
        else showTextEntry();
        return;
    }
    beginEdit();
    drag.begin (*this, e, normValue, feel::pixelsFor (param));
    repaint();
}

void Fader::mouseDrag (const juce::MouseEvent& e)
{
    if (! drag.isActive()) return;
    const float to = drag.move (e);
    if (juce::exactlyEqual (drag.getLastStep(), 0.0f)) return;
    valueEntry = {};
    setNormalisedDuringEdit (to);
    repaint();
}

void Fader::mouseUp (const juce::MouseEvent& e)
{
    if (! drag.isActive()) return;
    endEdit();
    repaint();
    drag.end (e);
}

void Fader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu()) return;
    if (Knob::doubleClickEntersValue()) showTextEntry();
    else resetToDefault();
}

void Fader::showTextEntry()
{
    openValueEntry (getLocalBounds().removeFromBottom (16).withSizeKeepingCentre (juce::jmin (getWidth(), 56), 16));
}

void Fader::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) { turnWheel (param, e, w); }

//==============================================================================
FlatButton::FlatButton (const juce::String& text, const juce::String& tip) : juce::Button (text)
{
    setTooltip (tip);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void FlatButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto& t = Theme::get();
    auto r = getLocalBounds().toFloat();
    const bool on = getToggleState();
    auto col = ! isEnabled() ? t.textFaint : (on ? t.text : (over ? t.text : t.text.withAlpha (0.78f)));
    if (down) col = col.withMultipliedAlpha (0.8f);

    // silk: the value is semibold where it stands next to dimmed text
    const bool split = t.isSilk() && (dimPrefix.isNotEmpty() || dimSuffix.isNotEmpty());
    const auto f = fonts::medium (t.isSilk() && juce::exactlyEqual (fontHeight, 13.5f) ? 14.0f : fontHeight);
    const auto ft = split ? fonts::semibold (f.getHeight()) : f;
    if (split && isEnabled()) col = t.text;
    g.setFont (f);
    const auto txt = getButtonText();
    const float wp = fonts::stringWidth (f, dimPrefix), wt = fonts::stringWidth (ft, txt) + (split ? 1.0f : 0.0f), ws = fonts::stringWidth (f, dimSuffix);
    const float arrowW = arrow ? 14.0f : 0.0f;

    // Everything is laid out as one centred run: [prefix][text][suffix][arrow]
    auto area = r.withSizeKeepingCentre (juce::jmin (r.getWidth(), wp + wt + ws + arrowW), r.getHeight());

    if (wp > 0.0f)
    {
        g.setColour (t.textFaint);
        g.drawText (dimPrefix, area.removeFromLeft (wp), juce::Justification::centredLeft, false);
    }

    g.setColour (col);
    auto textArea = area.removeFromLeft (wt);
    g.setFont (ft);
    g.drawText (txt, textArea, juce::Justification::centredLeft, false);
    g.setFont (f);

    if (ws > 0.0f)
    {
        g.setColour (t.textFaint);
        g.drawText (dimSuffix, area.removeFromLeft (ws), juce::Justification::centredLeft, false);
    }

    if (arrow)
    {
        const auto c = area.removeFromLeft (arrowW).getCentre().translated (2.0f, 0.0f);
        if (t.isSilk()) { paint::menuArrow (g, c.translated (0.5f, 0.5f), over ? t.text : t.textDim, 7.6f); return; }
        juce::Path tri;
        tri.addTriangle (c.x - 3.5f, c.y - 1.5f, c.x + 3.5f, c.y - 1.5f, c.x, c.y + 2.5f);
        g.setColour (col.withMultipliedAlpha (0.8f));
        g.fillPath (tri);
    }

    if (on)
    {
        g.setColour (t.accent);
        g.fillRoundedRectangle (juce::Rectangle<float> (14.0f, 2.0f).withCentre ({ textArea.getCentreX(), r.getBottom() - 2.0f }), 1.0f);
    }
}

} // namespace st
