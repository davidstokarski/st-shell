namespace st
{

//==============================================================================
struct ValueEntry::Field : public juce::MouseListener, public std::enable_shared_from_this<Field>
{
    static inline Field* current = nullptr;      // the one that is open (message thread)

    juce::Component::SafePointer<juce::Component> owner;
    std::unique_ptr<juce::TextEditor> editor;
    juce::String before;
    std::function<void (const juce::String&)> onApply;
    bool done = false, applying = false;

    ~Field() override { finish (false); }

    /** The first call decides. */
    void finish (bool use)
    {
        if (done) return;
        done = true;
        if (current == this) current = nullptr;
        juce::Desktop::getInstance().removeGlobalMouseListener (this);
        const auto text = editor->getText();
        if (! use || text == before) return;     // only looked at, it changes nothing: the value may have moved on, and the text is rounded
        applying = true;
        onApply (text);
        applying = false;
    }

    void remove()
    {
        editor.reset();
        if (owner != nullptr) owner->repaint();
    }

    /** From the field's own callbacks: it can't go before they return. */
    static void leave (const std::weak_ptr<Field>& w, bool use)
    {
        if (const auto f = w.lock()) f->finish (use);
        juce::MessageManager::callAsync ([w] { if (const auto f = w.lock()) f->remove(); });
    }

    /** Any press in any window of the plug-in. The keyboard focus alone doesn't tell: most controls don't take it, and it stays
        with the field when the panel behind it is clicked. */
    void mouseDown (const juce::MouseEvent& e) override
    {
        auto over = [&] (const juce::Component* c) { return c != nullptr && (c == e.eventComponent || c->isParentOf (e.eventComponent)); };
        if (done || over (editor.get()) || editor->isCurrentlyBlockedByAnotherModalComponent()) return;    // (its own menu)
        if (e.getNumberOfClicks() >= 3 && over (owner)) return;                                            // the double click that opened it goes on
        const auto self = shared_from_this();
        finish (true);
        remove();
    }
};

juce::TextEditor& ValueEntry::open (juce::Component& owner, juce::Rectangle<int> area, const juce::String& text, std::function<void (const juce::String&)> apply)
{
    closeAny();
    field = std::make_shared<Field>();
    field->owner = &owner;
    field->before = text;
    field->onApply = std::move (apply);
    field->editor = std::make_unique<juce::TextEditor>();
    auto& ed = *field->editor;
    owner.addAndMakeVisible (ed);
    ed.setBounds (area);
    ed.setJustification (juce::Justification::centred);
    ed.setIndents (ed.getLeftIndent(), 0);              // (the usual 4 at the top would push the text 2 below the middle)
    ed.setFont (fonts::semibold (juce::jmin (12.0f, (float) area.getHeight() * 0.66f)));
    ed.setText (text, false);
    ed.selectAll();
    ed.setSelectAllWhenFocused (true);

    const std::weak_ptr<Field> w = field;
    ed.onReturnKey = [w] { Field::leave (w, true); };
    ed.onEscapeKey = [w] { Field::leave (w, false); };
    ed.onFocusLost = [w] { Field::leave (w, true); };
    Field::current = field.get();
    juce::Desktop::getInstance().addGlobalMouseListener (field.get());
    ed.grabKeyboardFocus();
    return ed;
}

bool ValueEntry::isOpen() const noexcept { return field != nullptr && field->editor != nullptr; }

void ValueEntry::close()
{
    if (field == nullptr || field->applying) return;
    const auto f = std::move (field);
    f->finish (true);
}

void ValueEntry::closeAny (const juce::Component* notOf)
{
    if (Field::current == nullptr) return;
    const auto f = Field::current->shared_from_this();
    if (notOf != nullptr && f->owner != nullptr && (f->owner == notOf || f->owner->isParentOf (notOf))) return;
    f->finish (true);
    f->remove();
}

//==============================================================================
/** Adds the parameter's label where its text doesn't bring a unit of its own ("1.20 s" of a time in ms does). */
static juce::String withUnit (const juce::RangedAudioParameter& p, const juce::String& text)
{
    const auto label = p.getLabel();
    return label.isEmpty() || text.endsWith (label) || (label == "ms" && text.endsWith (" s")) ? text : text + " " + label;
}

void gesture::begin (juce::ParameterAttachment& a, juce::UndoManager* undo)
{
    StateUndoManager::takeValuesOf (undo);       // what changed until now belongs to the step before
    a.beginGesture();
}

void gesture::end (juce::RangedAudioParameter& p, juce::ParameterAttachment& a, juce::UndoManager* undo)
{
    a.endGesture();
    nameStep (p, undo);
}

bool gesture::set (juce::RangedAudioParameter& p, juce::ParameterAttachment& a, juce::UndoManager* undo, float n)
{
    if (! std::isfinite (n)) return false;
    const float plain = p.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, n));
    if (juce::approximatelyEqual (p.convertTo0to1 (plain), p.getValue())) return false;
    StateUndoManager::takeValuesOf (undo);
    a.setValueAsCompleteGesture (plain);
    nameStep (p, undo);
    return true;
}

void gesture::nameStep (juce::RangedAudioParameter& p, juce::UndoManager* undo, juce::RangedAudioParameter* shown)
{
    if (undo == nullptr) return;
    StateUndoManager::takeValuesOf (undo);
    if (dynamic_cast<StateUndoManager*> (undo) != nullptr && undo->getNumActionsInCurrentTransaction() == 0) return;      // a click that changed nothing
    const auto& of = shown != nullptr ? *shown : p;
    undo->setCurrentTransactionName (p.getName (48) + "  " + withUnit (of, of.getCurrentValueAsText()));
}

//==============================================================================
ParameterControl::ParameterControl (juce::RangedAudioParameter& p, juce::UndoManager* um)
    : param (p), undo (um),
      attachment (p, [this] (float plain)
      {
          normValue = param.convertTo0to1 (plain);
          valueChanged();
      }, um)
{
    attachment.sendInitialUpdate();
    setRepaintsOnMouseActivity (false);
}

void ParameterControl::beginEdit()
{
    WheelTurn::endAny();
    if (! gestureActive)
    {
        ValueEntry::closeAny (this);
        gesture::begin (attachment, undo);
        gestureActive = true;
    }
}

void ParameterControl::setNormalisedDuringEdit (float n)
{
    n = juce::jlimit (0.0f, 1.0f, n);
    if (aboutToSet (n)) attachment.setValueAsPartOfGesture (param.convertFrom0to1 (n));
}

void ParameterControl::endEdit()
{
    if (gestureActive)
    {
        gestureActive = false;
        gesture::end (param, attachment, undo);
    }
}

void ParameterControl::setNormalisedAsGesture (float n)
{
    WheelTurn::endAny();
    ValueEntry::closeAny (this);
    if (aboutToSet (n)) gesture::set (param, attachment, undo, n);
}

bool ParameterControl::turnWheel (juce::RangedAudioParameter& p, const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    return ! gestureActive && wheelTurn.turn (p, undo, e, w);
}

void ParameterControl::nameUndoStep() { nameUndoStep (param); }

void ParameterControl::nameUndoStep (juce::RangedAudioParameter& p) { gesture::nameStep (p, undo); }

void ParameterControl::resetToDefault()
{
    setNormalisedAsGesture (getResetValue != nullptr ? param.convertTo0to1 (getResetValue()) : param.getDefaultValue());
}

void ParameterControl::openValueEntry (juce::Rectangle<int> area)
{
    valueEntry.open (*this, area, param.getText (normValue, 32), [this] (const juce::String& text)
    {
        if (const auto v = params::readValue (param, text)) setNormalisedAsGesture (*v);
    });
    repaint();
}

void ParameterControl::showContextMenu (std::function<void (juce::PopupMenu&)> addOwnItems)
{
    showContextMenuFor (param, std::move (addOwnItems), extendContextMenu, [this] { resetToDefault(); });
}

void ParameterControl::showContextMenuFor (juce::RangedAudioParameter& p, std::function<void (juce::PopupMenu&)> addOwnItems,
                                           std::function<void (juce::PopupMenu&)> extend, std::function<void()> reset)
{
    showParameterMenu (*this, p, std::move (reset), [&] (juce::PopupMenu& menu)
    {
        if (addOwnItems) addOwnItems (menu);
        if (extend) extend (menu);
    });
}

void showParameterMenu (juce::Component& over, juce::RangedAudioParameter& p, std::function<void()> reset, const std::function<void (juce::PopupMenu&)>& addItems)
{
    juce::PopupMenu menu;
    menu.addSectionHeader (p.getName (64));
    if (addItems) addItems (menu);
    menu.addItem ("Reset to default", [safe = juce::Component::SafePointer<juce::Component> (&over), reset]
    {
        if (safe != nullptr && reset) reset();
    });

    if (auto* editor = over.findParentComponentOfClass<juce::AudioProcessorEditor>())
    {
        if (auto* ctx = editor->getHostContext())
        {
            if (auto hostMenu = ctx->getContextMenuForParameter (&p))
            {
                auto hm = hostMenu->getEquivalentPopupMenu();
                if (hm.getNumItems() > 0)
                {
                    menu.addSeparator();
                    menu.addSubMenu ("Host", hm);
                }
            }
        }
    }

    showMenu (menu, &over, {}, true);
}

//==============================================================================
Knob::Knob (juce::RangedAudioParameter& p, juce::UndoManager* um, const juce::String& l)
    : ParameterControl (p, um), label (l.isNotEmpty() ? l : p.getName (32)), colour (Theme::get().accent)
{
    setWantsKeyboardFocus (false);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

Knob::~Knob()
{
    liveClock.reset();
    endEdit();
    endBoth();
    if (dragging && dragZone == Zone::rim && rimAttachment != nullptr) gesture::end (*rimParam, *rimAttachment, undo);
}

void Knob::setModulationSource (std::function<ModulationDisplay()> fn)
{
    modSource = std::move (fn);
    if (! modSource) { modState = {}; repaint(); }
    updateLiveClock();
}

void Knob::updateLiveClock()
{
    if (! (modSource || rimActivity || rimBinding.display)) liveClock.reset();
    else if (liveClock == nullptr) liveClock = std::make_unique<FrameClock> (*this, [this] (double) { updateLive(); }, 30.0);
}

void Knob::setRimActivitySource (std::function<float()> fn)
{
    rimActivity = std::move (fn);
    if (! rimActivity) { rimActivityValue = 0.0f; repaint(); }
    updateLiveClock();
}

void Knob::setModulationDropHint (bool show, juce::Colour c)
{
    if (show == modDropHint && (c == modDropColour || ! show)) return;
    modDropHint = show;
    if (show) modDropColour = c;
    repaint();
}

juce::String Knob::makeModulationDragDescription (int sourceIndex, juce::Colour c)
{
    return "stmod:" + juce::String (sourceIndex) + ":" + c.toString();
}

bool Knob::parseModulationDrag (const juce::var& desc, int& sourceIndex, juce::Colour& c)
{
    if (! desc.isString()) return false;
    const auto s = desc.toString();
    if (! s.startsWith ("stmod:")) return false;

    juce::StringArray parts;
    parts.addTokens (s.fromFirstOccurrenceOf ("stmod:", false, false), ":", {});
    if (parts.isEmpty() || ! parts[0].containsOnly ("0123456789") || parts[0].isEmpty()) return false;

    sourceIndex = parts[0].getIntValue();
    c = parts.size() > 1 ? juce::Colour::fromString (parts[1]) : juce::Colour();
    return true;
}

bool Knob::isInterestedInDragSource (const SourceDetails& d)
{
    int index = 0;
    juce::Colour c;
    return (onModulationDropped != nullptr || rimBinding.dropped != nullptr) && isEnabled() && parseModulationDrag (d.description, index, c);
}

void Knob::itemDragEnter (const SourceDetails& d)
{
    int index = 0;
    juce::Colour c;
    if (parseModulationDrag (d.description, index, c))
        modDropColour = c;
    modDropHover = true;
    itemDragMove (d);
    repaint();
}

void Knob::itemDragMove (const SourceDetails& d)
{
    // a dial takes the source with the part under the pointer
    const bool onRim = rimBinding.dropped != nullptr
                    && (onModulationDropped == nullptr || isRimZone (zoneAt (d.localPosition.toFloat())));
    if (onRim != rimDropHover) { rimDropHover = onRim; repaint(); }
}

void Knob::itemDragExit (const SourceDetails&)
{
    modDropHover = rimDropHover = false;
    repaint();
}

void Knob::itemDropped (const SourceDetails& d)
{
    itemDragMove (d);
    const bool onRim = rimDropHover;
    modDropHover = rimDropHover = false;
    repaint();

    int index = 0;
    juce::Colour c;
    if (! parseModulationDrag (d.description, index, c)) return;
    if (onRim) { if (auto fn = rimBinding.dropped) fn (index); }
    else if (onModulationDropped) onModulationDropped (index);
}

void Knob::setModulationZoneBinding (int, Binding b)
{
    rimBinding = std::move (b);
    if (! rimBinding.display) { rimModState = {}; repaint(); }
    updateLiveClock();
}

void Knob::setModulationZoneHint (int, bool show, juce::Colour c)
{
    if (show == rimDropHint && (c == modDropColour || ! show)) return;
    rimDropHint = show;
    if (show) modDropColour = c;
    repaint();
}

juce::Point<float> Knob::getModulationZoneAnchor (int) const
{
    return getModulationAnchor().translated (modState.active ? 9.0f : 0.0f, 0.0f);   // next to the middle's dot
}

void Knob::updateLive()
{
    if (rimActivity)
    {
        const float v = rimActivity();
        if (std::abs (v - rimActivityValue) > 0.01f) { rimActivityValue = v; repaint(); }
    }
    if (rimBinding.display)
    {
        const auto m = rimBinding.display (rimNorm);
        if (m.active != rimModState.active || std::abs (m.current - rimModState.current) > 0.001f || m.colour != rimModState.colour
            || std::abs (m.lo - rimModState.lo) > 0.001f || std::abs (m.hi - rimModState.hi) > 0.001f)
        {
            rimModState = m;
            repaint();
        }
    }
    if (! modSource) return;
    auto m = modSource();
    if (m.active != modState.active || std::abs (m.current - modState.current) > 0.001f
        || std::abs (m.lo - modState.lo) > 0.001f || std::abs (m.hi - modState.hi) > 0.001f)
    {
        modState = m;
        repaint();
    }
}

juce::String Knob::getValueText() const
{
    if (valueToText) return valueToText (getPlainValue());
    const auto& p = paramInUse();
    return withUnit (p, p.getText (inLowerRange() ? p.getValue() : normValue, 32));
}

//==============================================================================
void Knob::setLowerRange (juce::RangedAudioParameter* low, float share)
{
    endBoth();
    lowerAttachment.reset();
    lowerParam = low;
    lowerShare = juce::jlimit (0.02f, 0.5f, share);
    const auto& range = param.getNormalisableRange();
    lowerEnd = juce::jlimit (0.0f, 0.5f, range.convertTo0to1 (range.start + 0.5f * range.interval));
    if (low != nullptr) lowerAttachment = std::make_unique<juce::ParameterAttachment> (*low, [this] (float) { valueChanged(); });
    valueChanged();
}

bool Knob::inLowerRange() const { return lowerParam != nullptr && params::isInLowerRange (param, *lowerParam); }

float Knob::getPlainValue() const { return lowerParam != nullptr ? params::joinedValue (param, *lowerParam) : param.convertFrom0to1 (normValue); }

float Knob::getDialPosition() const { return inLowerRange() ? lowerShare * lowerParam->getValue() : dialPositionOf (normValue); }

std::pair<float, float> Knob::bothAt (float n) const
{
    if (n <= lowerShare) return { 0.0f, n / lowerShare };
    return { lowerEnd + (1.0f - lowerEnd) * (n - lowerShare) / (1.0f - lowerShare), 1.0f };
}

float Knob::dialPositionOf (float n) const noexcept
{
    return lowerParam == nullptr ? n : lowerShare + (1.0f - lowerShare) * juce::jmax (0.0f, n - lowerEnd) / (1.0f - lowerEnd);
}

void Knob::beginBoth()
{
    WheelTurn::endAny();
    ValueEntry::closeAny (this);
    StateUndoManager::takeValuesOf (undo);
    if (undo != nullptr) undo->beginNewTransaction();
    (inLowerRange() ? lowerHeld : mainHeld) = true;
    paramInUse().beginChangeGesture();
}

/** Inside a gesture; the host hears of one only for a parameter that changes. */
void Knob::setBoth (std::pair<float, float> to)
{
    auto set = [] (juce::RangedAudioParameter& p, bool& held, float n)
    {
        n = p.convertTo0to1 (p.convertFrom0to1 (n));
        if (juce::approximatelyEqual (n, p.getValue())) return;
        if (! std::exchange (held, true)) p.beginChangeGesture();
        p.setValueNotifyingHost (n);
    };
    // through the joint in order, so that the value of both never jumps: up, the lower one is full before the main one leaves its minimum
    const bool up = to.first > 0.0f;
    if (up) set (*lowerParam, lowerHeld, to.second);
    set (param, mainHeld, to.first);
    if (! up) set (*lowerParam, lowerHeld, to.second);
}

void Knob::endBoth()
{
    if (! mainHeld && ! lowerHeld) return;
    if (std::exchange (mainHeld, false)) param.endChangeGesture();
    if (std::exchange (lowerHeld, false)) lowerParam->endChangeGesture();
    gesture::nameStep (param, undo, &paramInUse());
}

void Knob::setBothAsGesture (std::pair<float, float> to)
{
    WheelTurn::endAny();
    ValueEntry::closeAny (this);
    StateUndoManager::takeValuesOf (undo);
    if (undo != nullptr) undo->beginNewTransaction();
    setBoth (to);
    endBoth();
}

/** The wheel over both: as WheelTurn::turnBy, along the whole travel. */
void Knob::turnBoth (float steps)
{
    if (juce::exactlyEqual (steps, 0.0f)) return;
    ValueEntry::closeAny();
    auto rounded = [this] (float n)
    {
        const auto to = bothAt (n);
        const float main = param.convertTo0to1 (param.convertFrom0to1 (to.first)), low = lowerParam->convertTo0to1 (lowerParam->convertFrom0to1 (to.second));
        return main < 1.0e-6f && low < 1.0f - 1.0e-6f ? lowerShare * low : dialPositionOf (main);
    };
    const float now = getDialPosition();
    const bool first = wheelTurn.begins (this);
    if (first || std::abs (rounded (wheelAt) - now) > 1.0e-5f) wheelAt = now;      // moved by something else
    if (first)
    {
        StateUndoManager::takeValuesOf (undo);
        if (undo != nullptr) undo->beginNewTransaction();
    }
    wheelAt = juce::jlimit (0.0f, 1.0f, wheelAt + steps * feel::wheelStep);
    if (feel::isNotch (steps) && std::abs (rounded (wheelAt) - now) < 1.0e-6f)
    {
        // a notch always changes something: the next step of the one it is about to move
        const bool up = steps > 0.0f, low = up ? inLowerRange() : normValue < 1.0e-6f;
        const float n = feel::nextValue (low ? *lowerParam : param, low ? lowerParam->getValue() : normValue, up);
        wheelAt = low ? lowerShare * n : dialPositionOf (n);
    }
    setBoth (bothAt (wheelAt));
    endBoth();
}

void Knob::resetToDefault()
{
    if (lowerParam == nullptr) { ParameterControl::resetToDefault(); return; }
    if (getResetValue == nullptr) { setBothAsGesture ({ param.getDefaultValue(), lowerParam->getDefaultValue() }); return; }
    const float plain = getResetValue();
    setBothAsGesture ({ param.convertTo0to1 (plain), plain < param.getNormalisableRange().start ? lowerParam->convertTo0to1 (plain) : 1.0f });
}

float Knob::getCaptionHeight() const noexcept
{
    return size == Size::mini ? 0.0f : (size == Size::small ? 16.0f : 20.0f);
}

juce::Rectangle<float> Knob::getDialBounds() const
{
    auto r = getLocalBounds().toFloat();
    r.removeFromBottom (getCaptionHeight() - captionOverlap);
    const float d = juce::jmin (r.getWidth(), r.getHeight(), dialSize > 0.0f ? dialSize : 1.0e6f);
    return r.withSizeKeepingCentre (d, d);
}

juce::Point<float> Knob::getModulationAnchor() const
{
    auto textArea = getLocalBounds().toFloat().removeFromBottom (juce::jmax (12.0f, getCaptionHeight()));
    if (isDial() && rimParam != nullptr)
        return { captionSplit().getEnd() + fonts::stringWidth (fonts::caption (captionFontHeight()), rimLabel) + 9.0f, textArea.getCentreY() };
    const float w = fonts::stringWidth (fonts::caption (captionFontHeight()), fonts::captionText (label));
    return { textArea.getCentreX() + w * 0.5f + 8.0f, textArea.getCentreY() };
}

Knob::Geometry Knob::geometry() const
{
    auto dial = getDialBounds();
    Geometry gm;
    gm.centre = dial.getCentre();
    gm.R = dial.getWidth() * 0.5f;
    gm.modW = juce::jmax (2.0f, gm.R * 0.07f);
    gm.outerR = gm.R - gm.modW - 1.5f;
    gm.rimW = look == Look::ringed ? gm.outerR * 0.17f : 0.0f;
    gm.discR = gm.outerR - gm.rimW - (look == Look::ringed ? 1.0f : 0.0f);
    if (look == Look::arc || look == Look::flat || look == Look::glass)
    {
        gm.discR = recessed ? gm.outerR * 0.74f : gm.outerR * 0.96f;
        gm.rimW = gm.outerR - gm.discR;
    }
    else if (look == Look::dial)
    {
        // face, well with the ring in it, the ring's modulation arc, the middle's modulation arc
        gm.discR = gm.R * (rimStyle == RimStyle::ticks ? 0.6f : 0.576f);
        gm.outerR = gm.R * (rimStyle == RimStyle::ticks ? 0.8133f : 0.8f);
        gm.rimW = gm.outerR - gm.discR;
        gm.rimModR = gm.R * 0.866f;
        gm.modR = gm.R * 0.9333f;
        gm.modW = juce::jmax (1.8f, gm.R * 0.0375f);
    }
    return gm;
}

void Knob::paintFlat (juce::Graphics& g, const Geometry& gm, float valueA, bool rimActive)
{
    const auto& t = Theme::get();
    const bool enabled = isEnabled();
    const auto centre = gm.centre;
    const float discR = gm.discR, outerR = gm.outerR;
    constexpr float startA = -2.45f, endA = 2.45f;

    // well (recessed): darker than the glass around it, with a faint edge
    if (recessed)
    {
        const auto well = juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre);
        g.setColour (juce::Colours::black.withAlpha (0.2f));
        g.fillEllipse (well);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.drawEllipse (well.reduced (0.5f), 1.0f);
    }

    // disc: flat and dark, only a hint lighter at the top; lifts a little on hover
    const auto disc = juce::Rectangle<float> (discR * 2.0f, discR * 2.0f).withCentre (centre);
    const float lift = (hovering || dragging) && hoverZone == Zone::value && enabled ? (dragging ? 0.09f : 0.06f) : 0.0f;
    const auto base = t.bg2.interpolatedWith (t.bg3, 0.4f).brighter (lift);
    g.setGradientFill (juce::ColourGradient (base.brighter (0.06f), centre.x, disc.getY(), base.darker (0.04f), centre.x, disc.getBottom(), false));
    g.fillEllipse (disc);

    // track: a thin light ring along the travel, open at the bottom
    {
        const float tr = discR - 0.6f;
        juce::Path track;
        track.addCentredArc (centre.x, centre.y, tr, tr, 0.0f, startA, endA, true);
        g.setColour (juce::Colours::white.withAlpha (enabled ? 0.3f : 0.13f));
        g.strokePath (track, juce::PathStrokeType (1.15f));
    }

    // value arc just inside the track (bipolar: from twelve o'clock); at the centre a short dash
    const auto arcCol = enabled ? colour : t.textFaint;
    const float ar = discR * 0.845f;
    const float aw = juce::jmax (1.6f, discR * 0.075f);
    const float from = bipolar ? 0.0f : startA;
    const float minSpan = (aw * 1.4f) / juce::jmax (1.0f, ar);
    const float a0 = std::abs (valueA - from) > minSpan ? juce::jmin (from, valueA) : valueA - minSpan;
    const float a1 = std::abs (valueA - from) > minSpan ? juce::jmax (from, valueA) : valueA + minSpan;
    juce::Path arc;
    arc.addCentredArc (centre.x, centre.y, ar, ar, 0.0f, a0, a1, true);
    g.setColour (arcCol);
    g.strokePath (arc, juce::PathStrokeType (aw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // range rim (recessed): a dim red span across the gap from the value to value + offset, a bright red block at
    // its end, live activity in the warning colour
    if (recessed && rimParam != nullptr && rimStyle == RimStyle::range)
    {
        const float plain = param.convertFrom0to1 (normValue);
        auto angleFor = [&] (float off)
        {
            const auto& r = param.getNormalisableRange();
            return startA + (endA - startA) * dialPositionOf (param.convertTo0to1 (juce::jlimit (r.start, r.end, plain + off)));
        };
        const float rr = (discR + outerR) * 0.5f;
        const float rw = juce::jmax (3.0f, outerR - discR - 2.0f);
        const float aEnd = angleFor (rimParam->convertFrom0to1 (rimNorm));
        if (std::abs (aEnd - valueA) > 0.005f)
        {
            juce::Path span;
            span.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, juce::jmin (valueA, aEnd), juce::jmax (valueA, aEnd), true);
            g.setColour (t.accent.withAlpha (rimActive ? 0.36f : 0.24f));
            g.strokePath (span, juce::PathStrokeType (rw, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
            const float blockLen = juce::jmin (0.2f, std::abs (aEnd - valueA));
            const float b0 = aEnd > valueA ? aEnd - blockLen : aEnd, b1 = aEnd > valueA ? aEnd : aEnd + blockLen;
            juce::Path block;
            block.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, b0, b1, true);
            g.setColour (t.accent.brighter (rimActive ? 0.3f : 0.1f));
            g.strokePath (block, juce::PathStrokeType (rw, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
        }
        else if (rimActive)
        {
            juce::Path track;
            track.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, startA, endA, true);
            g.setColour (t.accent.withAlpha (0.16f));
            g.strokePath (track, juce::PathStrokeType (rw, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
        }
        if (rimActivity && std::abs (rimActivityValue) > 0.02f)
        {
            const float aAct = angleFor (rimActivityValue);
            juce::Path act;
            act.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, juce::jmin (valueA, aAct), juce::jmax (valueA, aAct), true);
            g.setColour (t.warning);
            g.strokePath (act, juce::PathStrokeType (rw * 0.7f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
        }
    }
}

void Knob::paintGlass (juce::Graphics& g, const Geometry& gm, float valueA, bool rimActive)
{
    const auto& t = Theme::get();
    const bool enabled = isEnabled();
    const auto centre = gm.centre;
    const float discR = gm.discR, outerR = gm.outerR, unit = discR / 34.0f;
    constexpr float startA = -2.45f, endA = 2.45f;
    const bool hot = enabled && (hovering || dragging) && ! rimActive;
    const auto col = enabled ? colour : t.textFaint;
    auto arc = [&g, centre] (float r, float a0, float a1, float width, juce::PathStrokeType::EndCapStyle cap = juce::PathStrokeType::rounded)
    {
        juce::Path p;
        p.addCentredArc (centre.x, centre.y, r, r, 0.0f, juce::jmin (a0, a1), juce::jmax (a0, a1), true);
        g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, cap));
    };
    auto circle = [centre] (float r) { return juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (centre); };

    if (recessed)
    {
        g.setColour (juce::Colour (0xff121114).withAlpha (0.62f));
        g.fillEllipse (circle (outerR));
        g.setColour (juce::Colours::white.withAlpha (0.1f));
        g.drawEllipse (circle (outerR - 0.4f), 0.9f);

        if (rimParam != nullptr && rimStyle == RimStyle::range)
        {
            const float plain = param.convertFrom0to1 (normValue);
            auto angleFor = [&] (float off)
            {
                const auto& r = param.getNormalisableRange();
                return startA + (endA - startA) * dialPositionOf (param.convertTo0to1 (juce::jlimit (r.start, r.end, plain + off)));
            };
            const float rr = (discR + outerR) * 0.5f, rw = juce::jmax (2.5f, (outerR - discR) * 0.54f);
            const float aEnd = angleFor (rimParam->convertFrom0to1 (rimNorm));
            if (rimActive) { g.setColour (juce::Colours::white.withAlpha (0.07f)); arc (rr, startA, endA, rw); }
            if (std::abs (aEnd - valueA) > 0.005f)
            {
                g.setColour (col.interpolatedWith (juce::Colour (0xff19181c), rimActive ? 0.32f : 0.45f));
                arc (rr, valueA, aEnd, rw);
            }
            if (rimActivity && std::abs (rimActivityValue) > 0.02f)
            {
                g.setColour (col.interpolatedWith (juce::Colours::white, 0.45f));
                arc (rr, valueA, angleFor (rimActivityValue), rw * 0.45f);
            }
            if (std::abs (aEnd - valueA) > 0.005f)
            {
                // the end of the range: the one white mark on the knob
                const float s = std::sin (aEnd), c = -std::cos (aEnd), r0 = rr - rw * 0.5f + 0.4f, r1 = rr + rw * 0.5f - 0.4f;
                juce::Path m;
                m.startNewSubPath (centre.x + r0 * s, centre.y + r0 * c);
                m.lineTo (centre.x + r1 * s, centre.y + r1 * c);
                g.setColour (juce::Colour (0xfff1eef6));
                g.strokePath (m, juce::PathStrokeType (2.4f * unit, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        }
    }

    // face, outline along the travel, value arc just inside it
    const auto lift = juce::Colours::white.withAlpha (hot ? (dragging ? 0.07f : 0.045f) : 0.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2c2a31).withAlpha (0.94f).overlaidWith (lift), centre.x, centre.y - discR,
                                             juce::Colour (0xff19181c).withAlpha (0.94f).overlaidWith (lift), centre.x, centre.y + discR, false));
    g.fillEllipse (circle (discR));
    g.setColour ((t.isSilk() ? t.silkOutline : juce::Colour (0xff77757f)).withAlpha (enabled ? 1.0f : 0.45f));
    arc (discR - 0.5f, startA, endA, t.isSilk() ? 1.04f : 1.6f * 0.8f);
    g.setColour (col);
    const float vr = discR - 6.0f * juce::jmax (0.62f, unit), vw = juce::jmax (1.8f, 3.0f * unit);
    const float start = bipolar ? 0.0f : startA;
    const float least = 0.35f / juce::jmax (1.0f, vr);   // a dot at the resting value
    arc (vr, start, std::abs (valueA - start) < least ? start + least : valueA, vw);
}

//==============================================================================
// Look::dial
static constexpr float dialTravel = 140.0f * juce::MathConstants<float>::pi / 180.0f;

float Knob::captionFontHeight() const noexcept
{
    if (Theme::get().isSilk()) return 11.5f;   // fonts::caption adds .6
    return size == Size::small ? 10.0f : 11.5f;
}

float Knob::rimAngle (float n) const
{
    if (! hasRimCentre || rimParam == nullptr) return dialTravel * (2.0f * n - 1.0f);
    const auto& r = rimParam->getNormalisableRange();
    const float v = rimParam->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, n));
    return v >= rimCentre ? dialTravel * (v - rimCentre) / juce::jmax (1.0e-6f, r.end - rimCentre)
                          : -dialTravel * (rimCentre - v) / juce::jmax (1.0e-6f, rimCentre - r.start);
}

juce::Range<float> Knob::captionSplit() const
{
    const auto bold = fonts::caption (captionFontHeight()), light = fonts::medium (captionFontHeight() + 0.6f);
    const float a = fonts::stringWidth (bold, label), s = fonts::stringWidth (light, " / "), b = fonts::stringWidth (light, rimLabel);
    const float x = ((float) getWidth() - a - s - b) * 0.5f;
    return { x + a, x + a + s };
}

void Knob::setRimAsGesture (float n)
{
    if (! hasRimControl()) return;
    WheelTurn::endAny();
    ValueEntry::closeAny (this);
    gesture::set (*rimParam, *rimAttachment, undo, n);
}

void Knob::resetRim()
{
    if (hasRimControl()) setRimAsGesture (rimParam->getDefaultValue());
}

bool Knob::hitTest (int x, int y)
{
    if (! isDial()) return true;
    const juce::Point<float> p ((float) x, (float) y);
    return (size != Size::mini && p.y > (float) getHeight() - getCaptionHeight())
        || p.getDistanceFrom (getDialBounds().getCentre()) <= getDialBounds().getWidth() * 0.5f + 2.0f;
}

void Knob::paintDial (juce::Graphics& g, const Geometry& gm, float)
{
    const auto& t = Theme::get();
    const bool enabled = isEnabled();
    const auto centre = gm.centre;
    const float u = gm.R / 75.0f;                     // the dial was drawn at a radius of 75
    const auto col = enabled ? colour : t.textFaint;
    const auto zone = dragging ? dragZone : hoverZone;
    const bool live = enabled && (hovering || dragging);
    const bool overRim = live && zone == Zone::rim, overFace = live && zone == Zone::value;
    const float valueA = dialTravel * (2.0f * getDialPosition() - 1.0f);
    const float rimA = rimParam != nullptr ? rimAngle (rimNorm) : 0.0f;

    auto circle = [centre] (float r) { return juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (centre); };
    auto arc = [&g, centre] (float r, float a0, float a1, float width, juce::PathStrokeType::EndCapStyle cap = juce::PathStrokeType::rounded)
    {
        juce::Path p;
        p.addCentredArc (centre.x, centre.y, r, r, 0.0f, juce::jmin (a0, a1), juce::jmax (a0, a1), true);
        g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, cap));
    };
    auto radial = [centre] (juce::Path& p, float r0, float r1, float a)
    {
        p.startNewSubPath (centre.getPointOnCircumference (r0, a));
        p.lineTo (centre.getPointOnCircumference (r1, a));
    };

    // drop hints: the part that would take the source lights up
    const auto dropCol = modDropColour.isTransparent() ? t.modulation : modDropColour;
    const bool dropFace = modDropHover && ! rimDropHover, dropRim = modDropHover && rimDropHover;

    // well of the ring
    g.setColour (t.silkWell.withAlpha (0.8f));
    g.fillEllipse (circle (gm.outerR));
    if (rimDropHint || dropRim)
    {
        g.setColour (dropCol.withAlpha (dropRim ? 0.4f : 0.13f));
        arc ((gm.outerR + gm.discR) * 0.5f, 0.0f, juce::MathConstants<float>::twoPi, gm.outerR - gm.discR - 1.0f, juce::PathStrokeType::butt);
    }
    g.setColour (juce::Colours::white.withAlpha (overRim ? 0.18f : 0.1f));
    g.drawEllipse (circle (gm.outerR - 0.4f), 0.8f);

    if (rimParam != nullptr && rimStyle == RimStyle::ticks)
    {
        juce::Path on, off;
        const float r0 = gm.discR + 3.0f * u;
        for (int i = 0; i < 57; ++i)
        {
            const float a = juce::degreesToRadians (-140.0f + 5.0f * (float) i);
            const float len = 3.0f + 9.0f * std::exp (-0.028f * (float) i) * (i % 7 == 0 ? 1.0f : i % 7 == 3 ? 0.55f : 0.2f);
            radial (a <= rimA + 0.0002f ? on : off, r0, r0 + len * u, a);
        }
        const juce::PathStrokeType st (1.9f * u, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        g.setColour (overRim ? t.silkTick.brighter (0.25f) : t.silkTick);
        g.strokePath (off, st);
        g.setColour (overRim ? col.interpolatedWith (juce::Colours::white, 0.12f) : col.interpolatedWith (t.silkFace, 0.12f));
        g.strokePath (on, st);

        juce::Path mark;
        radial (mark, gm.discR + 3.4f * u, gm.discR + 13.0f * u, rimA);
        g.setColour (t.silkMark);
        g.strokePath (mark, juce::PathStrokeType (2.6f * u, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    else if (rimParam != nullptr)
    {
        const float rr = (gm.discR + gm.outerR) * 0.5f, w = juce::jmax (3.2f, (gm.outerR - gm.discR) * 0.43f);
        g.setColour (juce::Colours::white.withAlpha (overRim ? 0.11f : 0.055f));
        arc (rr, -dialTravel, dialTravel, w);
        if (std::abs (rimA) > 0.1f)
        {
            g.setColour (col.interpolatedWith (t.silkFace, overRim ? 0.28f : 0.42f));
            arc (rr, 0.0f, rimA + (rimA > 0.0f ? -0.06f : 0.06f), w);
        }
        juce::Path mark;
        radial (mark, rr - w * 0.62f, rr + w * 0.62f, rimA);
        g.setColour (t.silkMark);
        g.strokePath (mark, juce::PathStrokeType (juce::jmax (1.9f, 2.6f * 0.8f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (rimLR)
        {
            g.setFont (fonts::semibold (11.1f));
            g.setColour (overRim ? t.text : t.silkInkQuiet);
            const float clear = modState.active || rimModState.active ? 6.0f : 0.0f;   // step aside for the modulation arcs
            const float dx = gm.outerR * 0.951f + 0.2f + clear, dy = gm.outerR * 0.975f - 4.2f * 0.8f;
            for (int k = 0; k < 2; ++k)
                g.drawText (k == 0 ? "L" : "R", juce::Rectangle<float> (14.0f, 12.0f).withCentre ({ centre.x + (k == 0 ? -dx : dx), centre.y + dy }),
                            juce::Justification::centred, false);
        }
    }

    // face
    const auto lift = juce::Colours::white.withAlpha (overFace ? (dragging ? 0.07f : 0.045f) : 0.0f);
    g.setGradientFill (juce::ColourGradient (t.silkFaceTop.withAlpha (0.96f).overlaidWith (lift), centre.x, centre.y - gm.discR,
                                             t.silkFace.withAlpha (0.96f).overlaidWith (lift), centre.x, centre.y + gm.discR, false));
    g.fillEllipse (circle (gm.discR));
    if (modDropHint || dropFace)
    {
        g.setColour (dropCol.withAlpha (dropFace ? 0.4f : 0.13f));
        g.fillEllipse (circle (gm.discR - 1.0f));
    }
    g.setColour (t.silkOutline.withAlpha (enabled ? 1.0f : 0.45f));
    arc (gm.discR, -dialTravel - 0.02f, dialTravel + 0.02f, 1.04f);

    {
        const bool big = rimStyle == RimStyle::ticks;
        const float vr = big ? gm.discR - 6.5f * u : gm.discR * 0.8136f, vw = big ? 3.8f * u : juce::jmax (1.9f, 2.8f * 0.8f);
        const float start = bipolar ? 0.0f : -dialTravel, least = 0.35f / juce::jmax (1.0f, vr);
        g.setColour (col);
        arc (vr, start, std::abs (valueA - start) < least ? start + least : valueA, vw);
    }

    if (centreReadout)
    {
        // number over unit; the ring's value with its name while the ring is in use
        const bool showRim = rimParam != nullptr && (live && (zone == Zone::rim || zone == Zone::rimModDepth));
        auto text = showRim ? rimParam->getCurrentValueAsText() : getValueText();
        auto unit = text.fromLastOccurrenceOf (" ", false, false);
        auto number = text.upToLastOccurrenceOf (" ", false, false);
        if (number.isEmpty()) { number = text; unit = {}; }
        if (showRim) unit = rimLabel + (unit.isNotEmpty() ? " " + unit : juce::String());

        auto font = fonts::semibold (23.0f * 1.21f * u);
        const float room = (gm.discR - 10.0f * u) * 1.9f, w = fonts::stringWidth (font, number);
        if (w > room) font = font.withHeight (font.getHeight() * room / w);
        g.setFont (font);
        g.setColour (enabled ? t.text : t.textFaint);
        g.drawText (number, juce::Rectangle<float> (gm.discR * 2.0f, 30.0f * u).withCentre ({ centre.x, centre.y - 1.4f * u }), juce::Justification::centred, false);
        g.setFont (fonts::medium (juce::jmax (9.6f, 10.5f * 1.21f * u)));
        g.setColour (showRim ? t.silkInk : t.textDim);
        g.drawText (unit, juce::Rectangle<float> (gm.discR * 2.0f, 16.0f * u).withCentre ({ centre.x, centre.y + 18.2f * u }), juce::Justification::centred, false);
    }

    // modulation: the outer arc belongs to the middle, the inner one to the ring
    auto modArc = [&] (const ModulationDisplay& m, float r, bool active, std::function<float (float)> angleOf)
    {
        const auto mc = m.colour.isTransparent() ? t.modulation : m.colour;
        g.setColour (juce::Colours::white.withAlpha (active ? 0.14f : 0.06f));
        arc (r, -dialTravel - 0.02f, dialTravel + 0.02f, 2.4f * 0.8f);
        const float a0 = angleOf (juce::jmin (m.lo, m.hi)), a1 = angleOf (juce::jmax (m.lo, m.hi));
        if (active) { g.setColour (mc.withAlpha (0.28f)); arc (r, a0, a1 + 0.001f, 6.0f * 0.8f); }
        g.setColour (mc);
        arc (r, a0, a1 + 0.001f, 2.8f * 0.8f);
        g.setColour (t.silkMark);
        g.fillEllipse (juce::Rectangle<float> (5.3f, 5.3f).withCentre (centre.getPointOnCircumference (r, angleOf (m.current))));
    };
    if (rimBinding.display && rimModState.active)
        modArc (rimModState, gm.rimModR, live && zone == Zone::rimModDepth, [this] (float n) { return rimAngle (n); });
    if (modSource && modState.active)
        modArc (modState, gm.modR, live && zone == Zone::modDepth, [this] (float n) { return dialTravel * (2.0f * dialPositionOf (juce::jlimit (0.0f, 1.0f, n)) - 1.0f); });
}

void Knob::drawCaptionValue (juce::Graphics& g, const juce::String& text, juce::Colour c)
{
    const auto area = getLocalBounds().toFloat().removeFromBottom (getCaptionHeight());
    const auto font = fonts::caption (captionFontHeight());
    const float w = fonts::stringWidth (font, text) + 1.0f;
    float x = area.getCentreX() - w * 0.5f;
    if ((modSource && modState.active) || (rimBinding.display && rimModState.active))
        x = juce::jmin (x, getModulationAnchor().x - 7.0f - w);
    g.setFont (font);
    g.setColour (c);
    g.drawText (text, juce::Rectangle<float> (juce::jmax (0.0f, x), area.getY(), w + 2.0f, area.getHeight()), juce::Justification::centredLeft, false);
}

void Knob::paintDialCaption (juce::Graphics& g)
{
    if (size == Size::mini) return;
    const auto& t = Theme::get();
    const float h = captionFontHeight();
    const auto area = getLocalBounds().toFloat().removeFromBottom (getCaptionHeight());
    const auto zone = dragging ? dragZone : hoverZone;
    const bool live = isEnabled() && (hovering || dragging);
    const auto bold = fonts::caption (h), light = fonts::medium (h + 0.6f);

    if (modDropHover)
    {
        g.setColour (modDropColour.isTransparent() ? t.modulation : modDropColour);
        g.setFont (bold);
        g.drawText ("Modulate " + (rimDropHover ? rimLabel : label), area.expanded (20.0f, 0.0f), juce::Justification::centred, false);
        return;
    }
    if (live && (zone == Zone::modDepth || zone == Zone::rimModDepth))
    {
        const auto& m = zone == Zone::modDepth ? modState : rimModState;
        drawCaptionValue (g, (zone == Zone::modDepth ? label : rimLabel) + " depth " + juce::String (juce::roundToInt ((m.hi - m.lo) * 100.0f)) + "%",
                          m.colour.isTransparent() ? t.modulation : m.colour);
        return;
    }
    if ((live || showValueAlways) && ! centreReadout)
    {
        const bool rim = live && zone == Zone::rim && rimParam != nullptr;
        drawCaptionValue (g, (rim ? rimLabel : label) + " " + (rim ? rimParam->getCurrentValueAsText() : getValueText()), t.text);
        return;
    }

    // "Middle / Ring", the part in use brighter
    const bool rimHot = live && zone == Zone::rim;
    const auto split = captionSplit();
    const auto ink = isEnabled() ? t.silkInk : t.textFaint, quiet = t.textFaint;
    g.setFont (bold);
    g.setColour (rimHot ? quiet : ink);
    g.drawText (label, area.withRight (split.getStart()).withLeft (0.0f), juce::Justification::centredRight, false);
    if (rimParam != nullptr)
    {
        g.setFont (light);
        g.setColour (quiet);
        g.drawText (" / ", juce::Rectangle<float> (split.getStart(), area.getY(), split.getLength(), area.getHeight()), juce::Justification::centred, false);
        g.setColour (rimHot ? t.text : quiet);
        g.drawText (rimLabel, area.withLeft (split.getEnd()).withRight ((float) getWidth() + 20.0f), juce::Justification::centredLeft, false);
    }

    auto dot = [&g] (juce::Point<float> c, juce::Colour dc) { g.setColour (dc); g.fillEllipse (juce::Rectangle<float> (5.4f, 5.4f).withCentre (c)); };
    if (modSource && modState.active) dot (getModulationAnchor(), modState.colour.isTransparent() ? t.modulation : modState.colour);
    if (rimBinding.display && rimModState.active) dot (getModulationZoneAnchor (0), rimModState.colour.isTransparent() ? t.modulation : rimModState.colour);
}

Knob::Zone Knob::zoneAt (juce::Point<float> p) const
{
    const auto gm = geometry();
    const float d = p.getDistanceFrom (gm.centre);
    if (isDial())
    {
        const bool rim = hasRimControl();
        if (size != Size::mini && p.y > (float) getHeight() - getCaptionHeight())
            return rim && p.x > captionSplit().getStart() + 2.0f ? Zone::rim : Zone::value;
        if (d <= gm.discR + 1.0f) return Zone::value;

        const bool arc = modSource && modState.active && onModulationDepthDrag != nullptr;
        const bool rimArc = rim && rimModState.active && rimBinding.depthDrag != nullptr;
        if (arc && d >= (rimArc ? (gm.modR + gm.rimModR) * 0.5f : gm.modR - gm.modW * 0.5f - 2.0f)) return Zone::modDepth;
        if (rimArc && d >= gm.rimModR - gm.modW * 0.5f - 1.0f) return Zone::rimModDepth;
        return rim ? Zone::rim : Zone::value;
    }
    if (modSource && modState.active && onModulationDepthDrag && d >= gm.outerR - 0.5f && d <= gm.R + 4.0f)
        return Zone::modDepth;
    if ((look == Look::ringed || ((look == Look::arc || look == Look::flat || look == Look::glass) && recessed)) && rimParam != nullptr && d >= gm.discR - 1.0f && d < gm.outerR + (modState.active ? -0.5f : 4.0f))
        return Zone::rim;
    return Zone::value;
}

void Knob::setRimParameter (juce::RangedAudioParameter* p, const juce::String& rimText, bool showLR)
{
    rimAttachment.reset();
    rimParam = p;
    rimLabel = rimText;
    rimLR = showLR;
    if (p != nullptr)
    {
        rimAttachment = std::make_unique<juce::ParameterAttachment> (*p, [this] (float plain)
        {
            rimNorm = rimParam->convertTo0to1 (plain);
            repaint();
        }, undo);
        rimAttachment->sendInitialUpdate();
    }
    repaint();
}

void Knob::mouseMove (const juce::MouseEvent& e)
{
    const auto z = zoneAt (e.position);
    if (z != hoverZone)
    {
        hoverZone = z;
        setMouseCursor (z == Zone::value ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::UpDownLeftRightResizeCursor);
        repaint();
    }
}

void Knob::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    const bool enabled = isEnabled();
    const auto gm = geometry();
    const auto centre = gm.centre;
    const float R = gm.R;

    constexpr float startA = -2.45f, endA = 2.45f;   // radians from 12 o'clock
    const float valueA = startA + (endA - startA) * getDialPosition();

    const float modW = gm.modW;
    const float outerR = gm.outerR;
    const bool ringed = look == Look::ringed;
    const float rimW = gm.rimW;
    const float discR = gm.discR;
    const bool rimActive = rimParam != nullptr && ((hovering && hoverZone == Zone::rim) || (dragging && dragZone == Zone::rim));
    const bool modActive = (hovering && hoverZone == Zone::modDepth) || (dragging && dragZone == Zone::modDepth);

    if (look == Look::dial)
    {
        paintDial (g, gm, valueA);
        paintDialCaption (g);
        return;
    }

    // Modulation-drop hint
    if (modDropHint || modDropHover)
    {
        const auto c = modDropColour.isTransparent() ? t.modulation : modDropColour;
        g.setColour (c.withAlpha (modDropHover ? 0.35f : 0.12f));
        g.fillEllipse (juce::Rectangle<float> ((R + 2.0f) * 2.0f, (R + 2.0f) * 2.0f).withCentre (centre));
    }

    // Red rim (big knobs): a thick ring with a light index at 12 o'clock and the value position marked white.
    if (ringed)
    {
        const float rr = outerR - rimW * 0.5f;
        juce::Path rim;
        rim.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, 0.0f, juce::MathConstants<float>::twoPi, true);

        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f + 2.0f, outerR * 2.0f + 2.0f).withCentre (centre.translated (0.0f, 1.5f)));

        const auto rimCol = (enabled ? colour : t.textFaint).brighter (rimActive ? 0.3f : 0.0f);
        g.setGradientFill (juce::ColourGradient (rimCol.brighter (0.25f), centre.x, centre.y - outerR,
                                                 rimCol.darker (0.45f), centre.x, centre.y + outerR, false));
        g.strokePath (rim, juce::PathStrokeType (rimW));

        // inner + outer edges of the rim
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre), 0.8f);

        // scale ticks: start, centre, end
        for (float a : { startA, 0.0f, endA })
        {
            const auto p0 = centre.getPointOnCircumference (outerR - rimW + 1.5f, a);
            const auto p1 = centre.getPointOnCircumference (outerR - 1.0f, a);
            g.setColour (juce::Colours::white.withAlpha (a == 0.0f ? 0.95f : 0.6f));
            g.drawLine ({ p0, p1 }, a == 0.0f ? 2.0f : 1.2f);
        }

        // white "lit" segment from the start of the travel to the current value
        juce::Path lit;
        lit.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, startA, valueA, true);
        g.setColour (juce::Colours::white.withAlpha (0.22f));
        g.strokePath (lit, juce::PathStrokeType (rimW * 0.55f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));

        // Rim control (range style): span from the value to value + offset, live activity on top
        if (rimParam != nullptr && rimStyle == RimStyle::range)
        {
            const float plain = param.convertFrom0to1 (normValue);
            const float offset = rimParam->convertFrom0to1 (rimNorm);
            auto angleFor = [&] (float off)
            {
                const auto& r = param.getNormalisableRange();
                return startA + (endA - startA) * dialPositionOf (param.convertTo0to1 (juce::jlimit (r.start, r.end, plain + off)));
            };
            const float aEnd = angleFor (offset);
            if (std::abs (aEnd - valueA) > 0.005f)
            {
                juce::Path span;
                span.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, juce::jmin (valueA, aEnd), juce::jmax (valueA, aEnd), true);
                g.setColour (juce::Colours::white.withAlpha (rimActive ? 0.8f : 0.6f));
                g.strokePath (span, juce::PathStrokeType (rimW * 0.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                const auto p0 = centre.getPointOnCircumference (outerR - rimW + 1.0f, aEnd);
                const auto p1 = centre.getPointOnCircumference (outerR - 0.5f, aEnd);
                g.setColour (juce::Colours::white);
                g.drawLine ({ p0, p1 }, 2.2f);
            }
            if (rimActivity && std::abs (rimActivityValue) > 0.02f)
            {
                const float aAct = angleFor (rimActivityValue);
                juce::Path act;
                act.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, juce::jmin (valueA, aAct), juce::jmax (valueA, aAct), true);
                g.setColour (t.warning);
                g.strokePath (act, juce::PathStrokeType (rimW * 0.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        }

        // Rim control: L / R markers spread around the value
        if (rimParam != nullptr && rimStyle == RimStyle::spread)
        {
            const float s = (rimNorm - 0.5f) * 2.0f;                    // -1..1
            const float spread = s * 0.55f;                              // radians
            const float aL = juce::jlimit (startA, endA, valueA - spread);
            const float aR = juce::jlimit (startA, endA, valueA + spread);

            if (std::abs (s) > 0.01f)
            {
                juce::Path span;
                span.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, juce::jmin (aL, aR), juce::jmax (aL, aR), true);
                g.setColour (juce::Colours::white.withAlpha (0.55f));
                g.strokePath (span, juce::PathStrokeType (rimW * 0.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            for (int k = 0; k < 2; ++k)
            {
                const float a = k == 0 ? aL : aR;
                const auto p0 = centre.getPointOnCircumference (outerR - rimW + 1.0f, a);
                const auto p1 = centre.getPointOnCircumference (outerR - 0.5f, a);
                g.setColour (juce::Colours::white);
                g.drawLine ({ p0, p1 }, 2.2f);

                if (rimLR && (rimActive || std::abs (s) > 0.01f))
                {
                    const auto lp = centre.getPointOnCircumference (outerR + 7.0f, a);
                    g.setFont (fonts::semibold (8.5f));
                    g.setColour (t.text.withAlpha (0.9f));
                    g.drawText (k == 0 ? "L" : "R", juce::Rectangle<float> (10.0f, 10.0f).withCentre (lp), juce::Justification::centred, false);
                }
            }
        }

        if (rimParam != nullptr && rimLR && rimStyle == RimStyle::spread)
        {
            // Static L / R hint at the bottom corners, like a stereo knob
            g.setFont (fonts::semibold (10.0f));
            g.setColour (t.text.withAlpha (rimActive ? 0.9f : 0.55f));
            g.drawText ("L", juce::Rectangle<float> (12.0f, 12.0f).withCentre (centre.getPointOnCircumference (R + 2.0f, startA - 0.25f)), juce::Justification::centred, false);
            g.drawText ("R", juce::Rectangle<float> (12.0f, 12.0f).withCentre (centre.getPointOnCircumference (R + 2.0f, endA + 0.25f)), juce::Justification::centred, false);
        }
    }

    if (look == Look::glass)
        paintGlass (g, gm, valueA, rimActive);
    else if (look == Look::flat)
        paintFlat (g, gm, valueA, rimActive);
    else if (look == Look::arc)
    {
        // Dark well (recessed hero knob)
        if (recessed)
        {
            g.setColour (juce::Colours::black.withAlpha (0.2f));
            g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.drawEllipse (juce::Rectangle<float> (outerR * 2.0f - 1.0f, outerR * 2.0f - 1.0f).withCentre (centre), 1.0f);
            juce::ColourGradient lip (juce::Colours::black.withAlpha (0.35f), centre.x, centre.y - outerR,
                                      juce::Colours::white.withAlpha (0.07f), centre.x, centre.y + outerR, false);
            g.setGradientFill (lip);
            g.drawEllipse (juce::Rectangle<float> (outerR * 2.0f - 1.0f, outerR * 2.0f - 1.0f).withCentre (centre), 1.0f);
        }

        // Disc: dark, soft shadow, faint top light, hairline edge
        const auto disc = juce::Rectangle<float> (discR * 2.0f, discR * 2.0f).withCentre (centre);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillEllipse (disc.translated (0.0f, 1.5f).expanded (0.5f));
        g.setGradientFill (juce::ColourGradient (t.bg4.brighter (hovering || dragging ? 0.12f : 0.0f), centre.x, disc.getY(),
                                                 t.bg2, centre.x, disc.getBottom(), false));
        g.fillEllipse (disc);
        g.setColour (juce::Colours::white.withAlpha (0.27f));
        g.drawEllipse (disc.reduced (0.75f), 1.5f);

        // Value arc: inside the disc edge, or in the gap of the well when recessed
        const auto arcCol = enabled ? colour : t.textFaint;
        const float ar = discR - juce::jmax (3.0f, discR * 0.155f);
        const float aw = juce::jmax (1.7f, discR * 0.064f);
        const float from = bipolar ? 0.0f : startA;
        if (std::abs (valueA - from) > 0.01f)
        {
            juce::Path arc;
            arc.addCentredArc (centre.x, centre.y, ar, ar, 0.0f, juce::jmin (from, valueA), juce::jmax (from, valueA), true);
            g.setColour (arcCol);
            g.strokePath (arc, juce::PathStrokeType (aw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        else
        {
            g.setColour (arcCol);
            g.drawLine (juce::Line<float> (centre.getPointOnCircumference (ar - aw, valueA), centre.getPointOnCircumference (ar + aw, valueA)), aw);
        }

        // Range rim (recessed): red span from the value to value + offset, live activity in the warning colour
        if (recessed && rimParam != nullptr && rimStyle == RimStyle::range)
        {
            const float plain = param.convertFrom0to1 (normValue);
            auto angleFor = [&] (float off)
            {
                const auto& r = param.getNormalisableRange();
                return startA + (endA - startA) * dialPositionOf (param.convertTo0to1 (juce::jlimit (r.start, r.end, plain + off)));
            };
            const float rr = discR + rimW * 0.5f;
            const float rw = juce::jmax (3.0f, rimW * 0.72f);
            const float aEnd = angleFor (rimParam->convertFrom0to1 (rimNorm));
            if (std::abs (aEnd - valueA) > 0.005f)
            {
                // the range: a dim red span across the gap, and a bright red block at its end
                juce::Path span;
                span.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, juce::jmin (valueA, aEnd), juce::jmax (valueA, aEnd), true);
                g.setColour (t.accent.withAlpha (rimActive ? 0.42f : 0.28f));
                g.strokePath (span, juce::PathStrokeType (rw, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
                const float blockLen = juce::jmin (0.2f, std::abs (aEnd - valueA));
                const float b0 = aEnd > valueA ? aEnd - blockLen : aEnd, b1 = aEnd > valueA ? aEnd : aEnd + blockLen;
                juce::Path block;
                block.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, b0, b1, true);
                g.setColour (t.accent.brighter (rimActive ? 0.3f : 0.1f));
                g.strokePath (block, juce::PathStrokeType (rw, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
            }
            else if (rimActive)
            {
                juce::Path track;
                track.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, startA, endA, true);
                g.setColour (t.accent.withAlpha (0.18f));
                g.strokePath (track, juce::PathStrokeType (rw, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
            }
            if (rimActivity && std::abs (rimActivityValue) > 0.02f)
            {
                const float aAct = angleFor (rimActivityValue);
                juce::Path act;
                act.addCentredArc (centre.x, centre.y, rr, rr, 0.0f, juce::jmin (valueA, aAct), juce::jmax (valueA, aAct), true);
                g.setColour (t.warning);
                g.strokePath (act, juce::PathStrokeType (rw * 0.8f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
            }
        }
    }
    else
        paint::knobDisc (g, centre, discR, valueA, hovering || dragging);

    // Hover: a faint light ring around the disc
    if ((hovering || dragging) && hoverZone == Zone::value && enabled && look != Look::flat && look != Look::glass)
    {
        g.setColour (juce::Colours::white.withAlpha (dragging ? 0.10f : 0.06f));
        g.drawEllipse (juce::Rectangle<float> ((discR + 2.5f) * 2.0f, (discR + 2.5f) * 2.0f).withCentre (centre), 1.2f);
    }

    // Modulation range arc (outside the knob) + live position
    if (modSource && modState.active)
    {
        const auto mc = modState.colour.isTransparent() ? t.modulation : modState.colour;
        const float mr = R - modW * 0.5f - 0.5f;
        const float a0 = startA + (endA - startA) * dialPositionOf (juce::jlimit (0.0f, 1.0f, juce::jmin (modState.lo, modState.hi)));
        const float a1 = startA + (endA - startA) * dialPositionOf (juce::jlimit (0.0f, 1.0f, juce::jmax (modState.lo, modState.hi)));

        juce::Path arc;
        arc.addCentredArc (centre.x, centre.y, mr, mr, 0.0f, a0, a1 + 0.0001f, true);
        // faint full-travel track so the arc reads as a grabbable ring
        juce::Path track;
        track.addCentredArc (centre.x, centre.y, mr, mr, 0.0f, startA, endA, true);
        g.setColour (mc.withAlpha (modActive ? 0.18f : 0.07f));
        g.strokePath (track, juce::PathStrokeType (modW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setColour (mc.withAlpha (modActive ? 0.45f : 0.25f));
        g.strokePath (arc, juce::PathStrokeType (modW + (modActive ? 4.0f : 2.0f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (mc);
        g.strokePath (arc, juce::PathStrokeType (modW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const float ca = startA + (endA - startA) * dialPositionOf (juce::jlimit (0.0f, 1.0f, modState.current));
        g.setColour (juce::Colours::white);
        g.fillEllipse (juce::Rectangle<float> (modW * 1.3f, modW * 1.3f).withCentre (centre.getPointOnCircumference (mr, ca)));
    }

    // Caption / value
    if (size != Size::mini)
    {
        auto textArea = getLocalBounds().toFloat().removeFromBottom (getCaptionHeight());
        const bool showValue = dragging || hovering || showValueAlways || valueEntry.isOpen();
        const float h = captionFontHeight();

        if (modDropHover)
        {
            paint::caption (g, "+ Modulate", textArea, modDropColour.isTransparent() ? t.modulation : modDropColour,
                            juce::Justification::centred, h);
        }
        else if (rimActive && rimParam != nullptr)
        {
            g.setColour (t.text);
            g.setFont (fonts::semibold (h + 1.0f));
            g.drawText (rimLabel + " " + rimParam->getCurrentValueAsText(), textArea.expanded (20.0f, 0.0f), juce::Justification::centred, false);
        }
        else if (t.isSilk() && (modActive || showValue))
        {
            drawCaptionValue (g, modActive ? "Depth " + juce::String (juce::roundToInt ((modState.hi - modState.lo) * 100.0f)) + "%" : getValueText(),
                              ! modActive ? t.text : modState.colour.isTransparent() ? t.modulation : modState.colour);
        }
        else if (modActive)
        {
            const auto mc = modState.colour.isTransparent() ? t.modulation : modState.colour;
            g.setColour (mc);
            g.setFont (fonts::semibold (h + 1.0f));
            g.drawText ("Depth " + juce::String (juce::roundToInt ((modState.hi - modState.lo) * 100.0f)) + "%", textArea.expanded (20.0f, 0.0f),
                        juce::Justification::centred, false);
        }
        else if (showValue)
        {
            g.setColour (t.text);
            g.setFont (fonts::semibold (h + 1.0f));
            g.drawText (getValueText(), textArea, juce::Justification::centred, false);
        }
        else
        {
            paint::caption (g, label, textArea, enabled ? (t.isSilk() ? t.silkInk : t.text.withAlpha (0.92f)) : t.textFaint, juce::Justification::centred, h);

            if (modSource && modState.active)
            {
                const auto mc = modState.colour.isTransparent() ? t.modulation : modState.colour;
                const auto a = getModulationAnchor();
                g.setColour (mc);
                g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (a));
            }
        }
    }
}

void Knob::mouseDown (const juce::MouseEvent& e)
{
    // what was typed in a field comes before this gesture (the third click of a triple click leaves it open)
    if (e.getNumberOfClicks() < 3) ValueEntry::closeAny();
    WheelTurn::endAny();

    const auto zone = zoneAt (e.position);
    if (isRimZone (zone))
    {
        // the ring of a dial: the same gestures, on its own parameter
        if (e.mods.isPopupMenu())
        {
            showContextMenuFor (*rimParam, [safe = juce::Component::SafePointer<Knob> (this)] (juce::PopupMenu& m)
            {
                m.addItem ("Enter value...", [safe] { if (safe != nullptr) safe->openTextEntry (true); });
            }, rimBinding.addMenuItems, [this] { resetRim(); });
            return;
        }
        if (e.mods.isAltDown()) { resetRim(); return; }
        if (e.mods.isCommandDown())
        {
            if (doubleClickEntersValue()) resetRim();
            else openTextEntry (true);
            return;
        }
    }

    if (e.mods.isPopupMenu())
    {
        showContextMenu ([this] (juce::PopupMenu& m)
        {
            m.addItem ("Enter value...", [safe = juce::Component::SafePointer<Knob> (this)] { if (safe) safe->showTextEntry(); });
        });
        return;
    }

    if (zone == Zone::rim && hasRimControl() && (e.mods.isAltDown() || e.mods.isCommandDown()))
    {
        if (e.mods.isAltDown() || doubleClickEntersValue()) resetRim();
        else openTextEntry (true);
        return;
    }

    if (e.mods.isAltDown())
    {
        resetToDefault();
        return;
    }

    if (e.mods.isCommandDown())
    {
        if (doubleClickEntersValue()) resetToDefault();
        else showTextEntry();
        return;
    }

    dragging = true;
    dragZone = hoverZone = zone;

    float from = 0.0f, pixels = feel::travel;
    if (dragZone == Zone::rim && rimAttachment != nullptr)
    {
        gesture::begin (*rimAttachment, undo);
        from = rimNorm;
        pixels = feel::pixelsFor (*rimParam);
    }
    else if (dragZone == Zone::modDepth)
    {
        if (onModulationDepthBegin) onModulationDepthBegin();
    }
    else if (dragZone == Zone::rimModDepth)
    {
        if (rimBinding.depthBegin) rimBinding.depthBegin();
    }
    else
    {
        if (lowerParam != nullptr) beginBoth();
        else beginEdit();
        from = getDialPosition();
        pixels = feel::pixelsFor (param);
    }

    drag.begin (*this, e, from, pixels);
    repaint();
}

void Knob::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;

    const float to = drag.move (e), d = drag.getLastStep();
    if (juce::exactlyEqual (d, 0.0f)) return;
    valueEntry = {};                                          // left open by the third press of a triple click: the drag counts

    if (dragZone == Zone::rim && rimAttachment != nullptr)
        rimAttachment->setValueAsPartOfGesture (rimParam->convertFrom0to1 (to));
    else if (dragZone == Zone::modDepth)
    {
        if (onModulationDepthDrag) onModulationDepthDrag (d);
    }
    else if (dragZone == Zone::rimModDepth)
    {
        if (rimBinding.depthDrag) rimBinding.depthDrag (d);
    }
    else if (lowerParam != nullptr)
        setBoth (bothAt (to));
    else
        setNormalisedDuringEdit (to);
    repaint();
}

void Knob::mouseUp (const juce::MouseEvent& e)
{
    if (! dragging) return;
    dragging = false;

    if (dragZone == Zone::rim && rimAttachment != nullptr)
        gesture::end (*rimParam, *rimAttachment, undo);
    else if (dragZone == Zone::modDepth)
    {
        if (onModulationDepthEnd) onModulationDepthEnd();
    }
    else if (dragZone == Zone::rimModDepth) {}
    else if (lowerParam != nullptr)
        endBoth();
    else
        endEdit();

    dragZone = Zone::value;
    repaint();
    drag.end (e);
}

void Knob::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu()) return;

    if (isDial() && hasRimControl())
    {
        const auto zone = zoneAt (e.position);
        if (zone == Zone::modDepth || zone == Zone::rimModDepth) return;   // a depth has no default to go back to
        if (zone == Zone::rim)
        {
            if (doubleClickEntersValue()) openTextEntry (true);
            else resetRim();
            return;
        }
    }

    if (zoneAt (e.position) == Zone::rim && hasRimControl())
    {
        if (doubleClickEntersValue()) openTextEntry (true);
        else resetRim();
    }
    else if (doubleClickEntersValue())
        showTextEntry();
    else
        resetToDefault();
}

void Knob::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const auto zone = zoneAt (e.position);
    if (dragging) return;
    if (hasRimControl() && (zone == Zone::rim || zone == Zone::rimModDepth)) turnWheel (*rimParam, e, w);
    else if (lowerParam != nullptr) turnBoth (feel::wheelSteps (e, w));
    else turnWheel (param, e, w);
}

void Knob::showTextEntry() { openTextEntry (false); }

void Knob::openTextEntry (bool forRim)
{
    const bool rim = forRim && hasRimControl();
    const auto area = getLocalBounds().toFloat().removeFromBottom (size == Size::small ? 16.0f : 20.0f).toNearestInt();
    auto& ed = valueEntry.open (*this, area.withSizeKeepingCentre (juce::jmax (56, getWidth() - 4), area.getHeight()),
                                rim ? rimParam->getText (rimNorm, 32) : paramInUse().getText (paramInUse().getValue(), 32), [this, rim] (const juce::String& text)
    {
        if (rim && ! hasRimControl()) return;
        if (! rim && lowerParam != nullptr)
        {
            // what is at or below the main one's minimum is the lower one's to read
            const auto main = params::readValue (param, text), lower = params::readValue (*lowerParam, text);
            if (main.has_value() || lower.has_value()) setBothAsGesture ({ main.value_or (0.0f), main.value_or (0.0f) > 0.0f ? 1.0f : lower.value_or (1.0f) });
            return;
        }
        if (const auto v = params::readValue (rim ? *rimParam : param, text))
        {
            if (rim) setRimAsGesture (*v);
            else setNormalisedAsGesture (*v);
        }
    });
    ed.applyFontToAllText (fonts::semibold (12.0f));
    repaint();
}

} // namespace st
