#pragma once

namespace st
{

/** How every control of the family feels under the hand: the one place for its numbers. A knob, a number, a slider and a line in a
    display all move at these speeds, Shift is fine everywhere, and one notch of the wheel is the same small step everywhere. */
namespace feel
{
    constexpr float travel = 480.0f;            // pixels for the whole range of a control
    constexpr float dbPerPixel = 0.1f;          // decibels never move faster than this...
    constexpr float longestTravel = 640.0f;     // ...up to this much travel
    constexpr float pixelsPerOctave = 120.0f;   // a frequency or a Q beside its handle, where the whole range would be too coarse
    constexpr float fine = 0.2f;                // Shift, while dragging
    constexpr float wheelDb = 0.2f;             // one notch of the wheel, for decibels
    constexpr float wheelStep = 0.005f;         // ...and for everything else, of the whole range
    constexpr float wheelFine = 0.25f;          // Shift, on the wheel
    constexpr float sideways = 0.35f;           // how much a sideways move counts while dragging up and down
    constexpr float entryPixels = 24.0f;        // per entry, where a control only has a few: half the travel at least, all of it at most
    constexpr float leastEntryPixels = 6.0f;    // ...and never less than this where there are many (the 128 notes)...
    constexpr float longestList = 768.0f;       // ...up to this much travel

    /** By its label, or by its text where the label is empty. */
    bool isDecibels (const juce::RangedAudioParameter&);
    /** Pixels for the whole range of this parameter. */
    float pixelsFor (const juce::RangedAudioParameter&);

    /** What one event of the wheel is worth in notches, up = positive: a whole one per event of a wheel (wheelFine with Shift),
        parts of one on a trackpad (16 points of finger travel = one), 0 once the fingers have left it. Shift makes it fine, and a
        Mac turning the wheel sideways then is taken care of. Nothing else reads deltaX, deltaY or isReversed for a value. */
    float wheelSteps (const juce::MouseEvent&, const juce::MouseWheelDetails&);
    /** True for a result of wheelSteps that is a notch of a real wheel, not a move on a trackpad (those are never exactly one). */
    bool isNotch (float steps) noexcept;
    /** Where a parameter goes from `position` (0..1, not rounded) with so many notches. A whole notch always changes the value,
        also where the parameter's own steps are coarse. */
    float wheelTarget (const juce::RangedAudioParameter&, float position, float steps);
    /** One of the parameter's own steps further (the same place if it has none). */
    float nextValue (const juce::RangedAudioParameter&, float position, bool up);
}

/** Hides the pointer during a drag and lets it travel on past the screen's edge; afterwards it is back where the drag began, on
    the control, also if that has moved. Call end() last in mouseUp. Does nothing for touch, a pen or a made-up event. For a card
    drawn off screen for another plug-in's multiview the one that shows it holds the pointer (InstanceRegistry::wantsPointer). */
class HeldPointer
{
public:
    HeldPointer() = default;
    ~HeldPointer();             // (a control can go in the middle of a drag, with its window or alone)
    void begin (juce::Component&, const juce::MouseEvent&);
    void end (const juce::MouseEvent&);

    /** Puts the pointer somewhere on the screen. Only tests replace it, so that they leave the real one alone. */
    static inline std::function<void (juce::MouseInputSource, juce::Point<float>)> put = [] (juce::MouseInputSource s, juce::Point<float> p) { s.setScreenPosition (p); };

private:
    juce::Component::SafePointer<juce::Component> owner;    // set while held
    juce::Point<float> home, homeOnScreen;                  // in the owner, and where that was at the press
    JUCE_DECLARE_NON_COPYABLE (HeldPointer)
};

/** A drag that turns a value: slow, even, Shift at any moment for fine moves, and the pointer comes back. It keeps the exact
    position, so a slow move over a value with coarse steps is not lost. */
class ValueDrag
{
public:
    enum class Axis { vertical, horizontal, both };         // both: a bar that lies on its side, to the right or up = more

    /** `start` is where the value is (0..1), `pixels` the travel of the whole range (feel::pixelsFor). */
    void begin (juce::Component&, const juce::MouseEvent&, float start, float pixels, Axis = Axis::vertical, bool holdPointer = true);
    /** The new position, 0..1. A control that moves along with its value does not disturb it. */
    float move (const juce::MouseEvent&);
    /** How far the last move() went, not limited to the ends: for what is changed by differences. */
    float getLastStep() const noexcept { return step; }
    void end (const juce::MouseEvent&);

    bool isActive() const noexcept { return active; }
    float getPosition() const noexcept { return position; }

private:
    HeldPointer pointer;
    juce::Point<float> last, origin;                        // the component's own place on the screen
    float position = 0.0f, pixels = feel::travel, step = 0.0f;
    Axis axis = Axis::vertical;
    bool active = false, holds = false;
};

/** The distance a pointer has travelled, with the fine part for the time Shift was held: for handles in a display that follow the
    pointer. Shift can come and go during the drag without a jump. */
class PointerTrail
{
public:
    void begin (const juce::MouseEvent& e) noexcept { last = e.position; total = {}; }
    /** The whole way since begin(). */
    juce::Point<float> move (const juce::MouseEvent& e) noexcept
    {
        total += (e.position - last) * (e.mods.isShiftDown() ? feel::fine : 1.0f);
        last = e.position;
        return total;
    }

private:
    juce::Point<float> last, total;
};

/** The wheel over a parameter. All events of one turn are one undo step, until `pauseMs` pass or another control is used. Keep one
    per component. */
class WheelTurn
{
public:
    static constexpr int pauseMs = 600;

    ~WheelTurn() { if (current == this) current = nullptr; }

    /** Turns the parameter, as a gesture of its own for the host. Returns false if the event changed nothing. */
    bool turn (juce::RangedAudioParameter&, juce::UndoManager*, const juce::MouseEvent&, const juce::MouseWheelDetails&);
    /** The same by notches (feel::wheelSteps) the caller has worked out, and not past `limits` (plain values), if there are any. */
    bool turnBy (juce::RangedAudioParameter&, juce::UndoManager*, float steps, std::optional<juce::Range<float>> limits = {});

    /** True if this event belongs to the turn before it, with the pointer still in its place. A handle in a display moves away
        from under the pointer as it is turned: what is there is looked up only when this is false. Ask once per event, and
        keep what was found. Ask in mouseMove too: the resting mouse is reported again after every event of the wheel. Once the
        pointer has left its place it stays false, until something is turned again. */
    bool goesOn (const juce::MouseEvent&);
    /** For mouseMove, as often as you like: true while a turn goes on and the pointer rests where it began. JUCE reports the resting
        mouse after every event of the wheel; what is pointed at is still the handle that has moved away. */
    bool isResting (const juce::MouseEvent&) const noexcept;
    /** True from an event of the wheel until it has rested for pauseMs or something else is used. */
    bool isOn() const noexcept { return current == this && juce::Time::getMillisecondCounterHiRes() - lastTime < pauseMs; }
    /** True where the pointer rests while a handle that asks goesOn() is turned. A panel that moves along with such a handle slides
        under the pointer: its hitTest says no there, or it would take the wheel over. */
    static bool restsAt (const juce::Component&, juce::Point<int>);

    /** For values that are not one parameter: true for the first event of a turn, when a new undo step has to begin. */
    bool begins (const void* what);
    /** Whole entries of a list for the notches so far; small moves of a trackpad add up. */
    int entries (const void* what, float steps);

    /** Another gesture begins: the next event of any wheel is a turn of its own. */
    static void endAny() noexcept { current = nullptr; }

private:
    static inline const WheelTurn* current = nullptr;       // whose wheel is being turned (message thread)
    const void* subject = nullptr;
    double lastTime = 0.0;
    static constexpr float still = 4.0f;                    // pixels: nearer than this the pointer is still in its place
    juce::Point<float> place, placeOnScreen;                // of the pointer
    float stillOnScreen = 0.0f;
    float position = 0.0f, parts = 0.0f;
    bool left = false;                                      // the pointer has gone from there
};

} // namespace st
