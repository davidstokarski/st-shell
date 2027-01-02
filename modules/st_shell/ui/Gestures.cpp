namespace st
{

bool feel::isDecibels (const juce::RangedAudioParameter& p)
{
    if (const auto unit = p.getLabel().trim(); unit.isNotEmpty()) return unit == "dB";
    // a parameter may keep its unit in the text alone; what only reads like decibels (a level of 0..100) has another number at its top
    const auto top = p.getText (1.0f, 64);
    return top.trimEnd().endsWith ("dB") && std::abs (top.getFloatValue() - p.convertFrom0to1 (1.0f)) < 0.06f;
}

float feel::pixelsFor (const juce::RangedAudioParameter& p)
{
    const auto& range = p.getNormalisableRange();
    const int entries = p.getNumSteps();
    if (entries > 1 && entries < 64) return juce::jlimit (0.5f * travel, travel, entryPixels * (float) (entries - 1));
    // whole by their kind, such as notes; a pan or an angle that is only rounded to whole numbers moves like any other
    if (p.isDiscrete() || dynamic_cast<const juce::AudioParameterInt*> (&p) != nullptr) return juce::jlimit (travel, longestList, leastEntryPixels * (float) (entries - 1));
    const float size = range.end - range.start;
    const bool even = std::abs (range.convertFrom0to1 (0.5f) - (range.start + 0.5f * size)) < 0.01f * size;
    return isDecibels (p) && even ? juce::jlimit (travel, longestTravel, size / dbPerPixel) : travel;
}

bool feel::isNotch (float steps) noexcept { const float a = std::abs (steps); return juce::exactlyEqual (a, 1.0f) || juce::exactlyEqual (a, wheelFine); }

float feel::wheelSteps (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (w.isInertial) return 0.0f;
    const bool shift = e.mods.isShiftDown();
    // a Mac reports a wheel that is turned with Shift as sideways, in the same direction; otherwise to the left is up
    float d = std::abs (w.deltaY) >= std::abs (w.deltaX) ? w.deltaY : shift ? w.deltaX : -w.deltaX;
    if (juce::exactlyEqual (d, 0.0f) || ! std::isfinite (d)) return 0.0f;
    if (w.isReversed) d = -d;
    const float f = shift ? wheelFine : 1.0f;
   #if JUCE_WINDOWS
    constexpr float notch = 60.0f / 256.0f;       // a touchpad sends pieces of a notch there, and nothing says so
    const bool smooth = w.isSmooth || std::abs (d) < 0.85f * notch;
    const float steps = f * (w.isSmooth ? d * 32.0f : d / notch);
   #else
    const bool smooth = w.isSmooth;
    const float steps = f * d * 32.0f;
   #endif
    if (! smooth) return d > 0.0f ? f : -f;
    return juce::jlimit (-8.0f, 8.0f, isNotch (steps) ? steps * 1.001f : steps);
}

float feel::wheelTarget (const juce::RangedAudioParameter& p, float position, float steps)
{
    const auto& range = p.getNormalisableRange();
    const int entries = p.getNumSteps();
    if (entries > 1 && entries < 64)
        return juce::jlimit (0.0f, 1.0f, position + (isNotch (steps) ? std::copysign (1.0f, steps) : steps) / (float) (entries - 1));

    // (the range's own conversion: the parameter's would round to its steps and lose the small moves)
    const float n = juce::jlimit (0.0f, 1.0f, isDecibels (p) ? range.convertTo0to1 (juce::jlimit (range.start, range.end, range.convertFrom0to1 (position) + steps * wheelDb))
                                                             : position + steps * wheelStep);
    const float before = p.convertFrom0to1 (position);
    if (! isNotch (steps) || range.interval <= 0.0f || ! juce::approximatelyEqual (p.convertFrom0to1 (n), before)) return n;
    return nextValue (p, position, steps > 0.0f);
}

float feel::nextValue (const juce::RangedAudioParameter& p, float position, bool up)
{
    const auto& range = p.getNormalisableRange();
    return p.convertTo0to1 (juce::jlimit (range.start, range.end, p.convertFrom0to1 (position) + (up ? range.interval : -range.interval)));
}

//==============================================================================
void HeldPointer::begin (juce::Component& c, const juce::MouseEvent& e)
{
    owner = nullptr;
    if (! e.source.isMouse()) return;
    InstanceRegistry::wantsPointer = true;
    if (c.getPeer() == nullptr) return;
    owner = &c;
    home = c.getLocalPoint (e.eventComponent, e.mouseDownPosition);
    homeOnScreen = c.localPointToGlobal (home);
    e.source.enableUnboundedMouseMovement (true, false);
}

void HeldPointer::end (const juce::MouseEvent& e)
{
    const auto c = std::exchange (owner, nullptr);
    auto source = e.source;
    if (c == nullptr || ! source.isUnboundedMouseMovementEnabled()) return;     // (it never is for the made-up events of a test)
    source.enableUnboundedMouseMovement (false, true);                          // first: it may move the pointer itself
    if (source.hasMovedSignificantlySincePressed() || e.getDistanceFromDragStart() > 0) put (source, c->localPointToGlobal (home));
}

HeldPointer::~HeldPointer()
{
    if (owner == nullptr) return;
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    if (! source.isUnboundedMouseMovementEnabled()) return;
    source.enableUnboundedMouseMovement (false, true);
    if (source.hasMovedSignificantlySincePressed()) put (source, homeOnScreen);
}

//==============================================================================
void ValueDrag::begin (juce::Component& c, const juce::MouseEvent& e, float start, float pixelsForAll, Axis a, bool holdPointer)
{
    active = true;
    holds = holdPointer;
    last = e.position;
    origin = e.eventComponent->localPointToGlobal (juce::Point<float>());
    position = juce::jlimit (0.0f, 1.0f, start);
    pixels = juce::jmax (1.0f, pixelsForAll);
    axis = a;
    step = 0.0f;
    if (holds) pointer.begin (c, e);
}

float ValueDrag::move (const juce::MouseEvent& e)
{
    auto by = e.position - last;
    last = e.position;
    if (const auto now = e.eventComponent->localPointToGlobal (juce::Point<float>()); now != origin)
    {
        by -= e.eventComponent->getLocalPoint (nullptr, origin);
        origin = now;
    }
    step = ((axis == Axis::vertical ? feel::sideways * by.x : by.x) - (axis == Axis::horizontal ? 0.0f : by.y)) * (e.mods.isShiftDown() ? feel::fine : 1.0f) / pixels;
    return position = juce::jlimit (0.0f, 1.0f, position + step);
}

void ValueDrag::end (const juce::MouseEvent& e)
{
    if (! std::exchange (active, false)) return;
    if (holds) pointer.end (e);
}

//==============================================================================
bool WheelTurn::begins (const void* what)
{
    const bool same = isOn() && subject == what;
    lastTime = juce::Time::getMillisecondCounterHiRes();
    left = false;
    current = this;
    subject = what;
    if (! same) parts = 0.0f;
    return ! same;
}

bool WheelTurn::goesOn (const juce::MouseEvent& e)
{
    if (isResting (e)) return true;
    place = e.position;
    placeOnScreen = e.eventComponent->localPointToGlobal (e.position);
    stillOnScreen = placeOnScreen.getDistanceFrom (e.eventComponent->localPointToGlobal (e.position.translated (still, 0.0f)));    // (the window has a size of its own)
    left = true;
    return false;
}

bool WheelTurn::isResting (const juce::MouseEvent& e) const noexcept
{
    return ! left && isOn() && e.position.getDistanceFrom (place) < still;
}

bool WheelTurn::restsAt (const juce::Component& c, juce::Point<int> p)
{
    return current != nullptr && ! current->left && current->isOn()
        && ! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()        // (a click goes to what is seen there)
        && c.localPointToGlobal (p.toFloat()).getDistanceFrom (current->placeOnScreen) < current->stillOnScreen;
}

int WheelTurn::entries (const void* what, float steps)
{
    begins (what);
    if (feel::isNotch (steps)) { parts = 0.0f; return steps > 0.0f ? 1 : -1; }
    parts += steps;
    const int whole = (int) parts;
    parts -= (float) whole;
    return whole;
}

bool WheelTurn::turn (juce::RangedAudioParameter& p, juce::UndoManager* undo, const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    return turnBy (p, undo, feel::wheelSteps (e, w));
}

bool WheelTurn::turnBy (juce::RangedAudioParameter& p, juce::UndoManager* undo, float steps, std::optional<juce::Range<float>> limits)
{
    if (juce::exactlyEqual (steps, 0.0f)) return false;
    ValueEntry::closeAny();
    const bool first = begins (&p);
    auto rounded = [&p] (float n) { return p.convertTo0to1 (p.convertFrom0to1 (n)); };
    if (first || std::abs (rounded (position) - p.getValue()) > 1.0e-5f) position = p.getValue();      // moved by something else
    if (first)
    {
        StateUndoManager::takeValuesOf (undo);
        if (undo != nullptr) undo->beginNewTransaction();       // also when this first event is too small to change anything
    }
    position = feel::wheelTarget (p, position, steps);
    if (limits) position = juce::jlimit (p.convertTo0to1 (limits->getStart()), p.convertTo0to1 (limits->getEnd()), position);
    const float n = rounded (position);
    if (juce::approximatelyEqual (n, p.getValue())) return false;
    p.beginChangeGesture();
    p.setValueNotifyingHost (n);
    p.endChangeGesture();
    gesture::nameStep (p, undo);
    return true;
}

} // namespace st
