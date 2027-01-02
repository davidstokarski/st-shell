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

    bool isDecibels (const juce::RangedAudioParameter&);
    /** Pixels for the whole range of this parameter. */
    float pixelsFor (const juce::RangedAudioParameter&);

    /** What one event of the wheel is worth in notches, up = positive: a whole one per event of a wheel, parts of one on a
        trackpad, 0 once the fingers have left it. Shift makes it fine, and knows that a Mac turns the wheel sideways then. */
    float wheelSteps (const juce::MouseEvent&, const juce::MouseWheelDetails&);
    /** Where a parameter goes from `position` (0..1, not rounded) with so many notches. A whole notch always changes the value,
        also where the parameter's own steps are coarse. */
    float wheelTarget (const juce::RangedAudioParameter&, float position, float steps);
}

/** Hides the pointer during a drag and lets it travel on past the screen's edge; afterwards it is back where the drag began, on
    the control. Call end() last in mouseUp. Does nothing for touch, a pen or a component that is not on screen. */
class HeldPointer
{
public:
    void begin (juce::Component&, const juce::MouseEvent&);
    void end (const juce::MouseEvent&);

private:
    bool held = false;
    juce::Point<float> home;
};

/** A drag that turns a value: slow, even, Shift at any moment for fine moves, and the pointer comes back. It keeps the exact
    position, so a slow move over a value with coarse steps is not lost. */
class ValueDrag
{
public:
    enum class Axis { vertical, horizontal };

    /** `start` is where the value is (0..1), `pixels` the travel of the whole range (feel::pixelsFor). */
    void begin (juce::Component&, const juce::MouseEvent&, float start, float pixels, Axis = Axis::vertical, bool holdPointer = true);
    /** The new position, 0..1. */
    float move (const juce::MouseEvent&);
    /** How far the last move() went, not limited to the ends: for what is changed by differences. */
    float getLastStep() const noexcept { return step; }
    void end (const juce::MouseEvent&);

    bool isActive() const noexcept { return active; }
    float getPosition() const noexcept { return position; }

private:
    HeldPointer pointer;
    juce::Point<float> last;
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

/** The wheel over a parameter. All events of one turn are one undo step, until 600 ms pass or another control is used. Keep one
    per component. */
class WheelTurn
{
public:
    /** Turns the parameter, as a gesture of its own for the host. Returns false if the event changed nothing. */
    bool turn (juce::RangedAudioParameter&, juce::UndoManager*, const juce::MouseEvent&, const juce::MouseWheelDetails&);
    /** The same by notches (feel::wheelSteps) the caller has worked out. */
    bool turnBy (juce::RangedAudioParameter&, juce::UndoManager*, float steps);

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
    float position = 0.0f, parts = 0.0f;
};

} // namespace st
