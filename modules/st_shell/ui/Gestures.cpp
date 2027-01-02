namespace st
{

/** A notch of a real wheel, not a small move of a trackpad. */
static bool isNotch (float steps) noexcept { const float a = std::abs (steps); return juce::exactlyEqual (a, 1.0f) || juce::exactlyEqual (a, feel::wheelFine); }

bool feel::isDecibels (const juce::RangedAudioParameter& p) { return p.getLabel().trim() == "dB"; }

float feel::pixelsFor (const juce::RangedAudioParameter& p)
{
    const auto& range = p.getNormalisableRange();
    const float size = range.end - range.start;
    const bool even = std::abs (range.convertFrom0to1 (0.5f) - (range.start + 0.5f * size)) < 0.01f * size;
    return isDecibels (p) && even ? juce::jlimit (travel, longestTravel, size / dbPerPixel) : travel;
}

float feel::wheelSteps (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (w.isInertial) return 0.0f;
    const bool shift = e.mods.isShiftDown();
    // a Mac reports a wheel that is turned with Shift as sideways, in the same direction; otherwise to the left is up
    float d = std::abs (w.deltaY) >= std::abs (w.deltaX) ? w.deltaY : shift ? w.deltaX : -w.deltaX;
    if (juce::exactlyEqual (d, 0.0f) || ! std::isfinite (d)) return 0.0f;
    if (w.isReversed) d = -d;
    const float steps = w.isSmooth ? juce::jlimit (-8.0f, 8.0f, d * 32.0f) : (d > 0.0f ? 1.0f : -1.0f);
    return steps * (shift ? wheelFine : 1.0f);
}

float feel::wheelTarget (const juce::RangedAudioParameter& p, float position, float steps)
{
    const auto& range = p.getNormalisableRange();
    const int entries = p.getNumSteps();
    if (entries > 1 && entries < 64)
        return juce::jlimit (0.0f, 1.0f, position + (isNotch (steps) ? std::copysign (1.0f, steps) : steps) / (float) (entries - 1));

    auto legal = [&p] (float n) { return p.convertFrom0to1 (n); };
    const float n = juce::jlimit (0.0f, 1.0f, isDecibels (p) ? p.convertTo0to1 (juce::jlimit (range.start, range.end, range.convertFrom0to1 (position) + steps * wheelDb))
                                                             : position + steps * wheelStep);
    const float before = legal (position);
    if (! isNotch (steps) || range.interval <= 0.0f || ! juce::approximatelyEqual (legal (n), before)) return n;
    return p.convertTo0to1 (juce::jlimit (range.start, range.end, before + (steps > 0.0f ? range.interval : -range.interval)));
}

//==============================================================================
void HeldPointer::begin (juce::Component& c, const juce::MouseEvent& e)
{
    held = c.getPeer() != nullptr && e.source.isMouse();        // (multiview modules are rendered off screen)
    if (! held) return;
    home = e.source.getLastMouseDownPosition();
    e.source.enableUnboundedMouseMovement (true, false);
}

void HeldPointer::end (const juce::MouseEvent& e)
{
    if (! std::exchange (held, false)) return;
    auto source = e.source;
    const bool real = source.isUnboundedMouseMovementEnabled();     // not for the made-up events of a test
    source.enableUnboundedMouseMovement (false, true);              // first: it may move the pointer itself
    if (real && e.getDistanceFromDragStart() > 0) source.setScreenPosition (home);
}

//==============================================================================
void ValueDrag::begin (juce::Component& c, const juce::MouseEvent& e, float start, float pixelsForAll, Axis a, bool holdPointer)
{
    active = true;
    holds = holdPointer;
    last = e.position;
    position = juce::jlimit (0.0f, 1.0f, start);
    pixels = juce::jmax (1.0f, pixelsForAll);
    axis = a;
    step = 0.0f;
    if (holds) pointer.begin (c, e);
}

float ValueDrag::move (const juce::MouseEvent& e)
{
    const auto by = e.position - last;
    last = e.position;
    step = (axis == Axis::vertical ? by.x * feel::sideways - by.y : by.x) * (e.mods.isShiftDown() ? feel::fine : 1.0f) / pixels;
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
    const double now = juce::Time::getMillisecondCounterHiRes();
    const bool same = current == this && subject == what && now - lastTime < 600.0;
    lastTime = now;
    current = this;
    subject = what;
    if (! same) parts = 0.0f;
    return ! same;
}

int WheelTurn::entries (const void* what, float steps)
{
    begins (what);
    if (isNotch (steps)) { parts = 0.0f; return steps > 0.0f ? 1 : -1; }
    parts += steps;
    const int whole = (int) parts;
    parts -= (float) whole;
    return whole;
}

bool WheelTurn::turn (juce::RangedAudioParameter& p, juce::UndoManager* undo, const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    return turnBy (p, undo, feel::wheelSteps (e, w));
}

bool WheelTurn::turnBy (juce::RangedAudioParameter& p, juce::UndoManager* undo, float steps)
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
    const float n = rounded (position);
    if (juce::approximatelyEqual (n, p.getValue())) return false;
    p.beginChangeGesture();
    p.setValueNotifyingHost (n);
    p.endChangeGesture();
    gesture::nameStep (p, undo);
    return true;
}

} // namespace st
