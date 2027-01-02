#pragma once

namespace st
{

/** An adaptive frequency ruler for a filter band: one ruler that changes its zoom and layers to suit what you do.

    It is drawn along the arched top edge of a floating panel (see setArch), the band's frequency always under the
    marker in the middle. Views (they ease into each other, nothing switches abruptly):
      range     at rest, and while Q or gain change: the audible range, the band's true width as a bracket whose
                two grips set Q
      fine      small moves: the ruler opens up around the marker, the readout gains a digit and shows the distance
      spectrum  sweeping or constant scrolling: the live spectrum stands on the ruler, the marker settles onto peaks
    plus, on top of any view: notes (a keyboard; the frequency snaps to semitones), listening (everything outside the
    band dims) and dynamics (the part of the sound the band reacts to lights up while its dynamics are edited).

    With Preference::automatic the view follows the user; the other preferences hold one view.

    Gestures: drag the ruler like a tape, wheel = frequency, drag / wheel a grip = Q, Shift = fine (and lands between
    notes), double-click types a value, Cmd- / Alt-click a grip resets Q, right-click = host menu. Which way the
    ruler's drag and the wheel go is the user's choice (Direction).

    The owner calls advance (dt) every frame (st::FrameClock) and reports edits made elsewhere (moved, edited). */
class FrequencyScale : public ParameterControl
{
public:
    enum class View { range, fine, spectrum };
    enum class Preference { automatic, range, fine, spectrum };
    enum class Edit { none, q, gain, dynamics };
    /** Which way dragging the ruler and the wheel move the frequency (the Q grips always follow the pointer).
        standard: the ruler is pulled like a tape (drag left = higher) and the wheel turns it up (wheel up = higher);
        reversed: both the other way round (drag right = higher, wheel down = higher). */
    enum class Direction { standard, reversed };

    FrequencyScale (juce::RangedAudioParameter& frequency, juce::RangedAudioParameter& q, juce::UndoManager* = nullptr);
    ~FrequencyScale() override;

    /** Geometry in design units (drawn at `scale`): the panel's half width, the radius of its arched top edge and the
        local x of the middle. The arch's highest point is at the component's top + `top` units. */
    void setArch (float halfWidth, float radius, float centreX, float top, float scale);
    void setColour (juce::Colour);

    void setPreference (Preference);
    Preference getPreference() const noexcept { return preference; }
    void setNotes (bool);
    bool hasNotes() const noexcept { return notes; }
    /** While sweeping, the frequency is drawn gently onto nearby spectrum peaks. */
    void setSettleOnPeaks (bool b) { settle = b; }
    bool settlesOnPeaks() const noexcept { return settle; }
    void setListening (bool);
    /** False hides the bracket and its grips (shapes without a Q). */
    void setQEnabled (bool);
    /** The spectrum to show (may return null: then the spectrum view is skipped). Points must be log-spaced. */
    std::function<const SpectrumAnalyzer*()> getSpectrum;
    /** The direction to use (unset = standard). Asked at the start of every drag or scroll on the ruler, so a setting
        shared by several instances (a user setting) applies to all of them as soon as one changes it. */
    std::function<Direction()> getDirection;
    /** What Cmd- / Alt-clicking a grip sets Q to (unset = the parameter's default), e.g. the shape's neutral Q. */
    std::function<float()> getDefaultQ;
    /** The number the readout shows for a Q (unset = the parameter's plain value), for a plug-in that counts Q differently for
        some shapes. Give the parameter's text the same number: that is what typing a value reads. */
    std::function<float (float plain)> getShownQ;

    /** The band's frequency was moved elsewhere (its dot in a display) by about `pixels` on screen. Call it with 0
        every frame while a drag is held still: the view then stays until it is released. */
    void frequencyMoved (float pixels);
    /** Another of the band's values is being edited: the ruler returns to its range view. */
    void edited (Edit);

    /** One frame. Returns true while something moves. */
    bool advance (double dt);
    /** Jumps to where the animation is heading (a new band, tests, snapshots). */
    void snapToTargets();

    View getView() const noexcept { return view; }
    bool isDragging() const noexcept { return drag != Zone::none; }
    /** Where the bracket's grips are (local, for tests and tours): side -1 or 1. */
    juce::Point<float> getGripPosition (int side) const;
    /** Where the marker meets the ruler (local). */
    juce::Point<float> getMarkerPosition() const;

    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** Half the width of a filter with this Q, in octaves. */
    static float halfWidthOctaves (float q) noexcept;
    static float qForHalfWidth (float octaves) noexcept;

private:
    enum class Zone { none, ruler, qLow, qHigh };

    juce::RangedAudioParameter& qParam;
    juce::ParameterAttachment qAttachment;
    float qValue = 1.0f;
    juce::Colour colour;
    Preference preference = Preference::automatic;
    bool notes = false, settle = true, listening = false, qEnabled = true;

    // geometry (design units)
    float half = 318.0f, radius = 2119.0f, midX = 0.0f, topY = 0.0f, scale = 1.0f;

    // state: u = log2 (Hz). Every layer has an eased weight; the zoom eases with them.
    float u = 10.0f, raw = 10.0f, from = 1000.0f, q = 1.0f;
    float zoom = 66.0f, squeeze = 0.0f, keyWidth = 16.0f;
    float wRange = 1.0f, wFine = 0.0f, wSpec = 0.0f, wNotes = 0.0f, wDyn = 0.0f, wQ = 0.0f, wListen = 0.0f, wBracket = 1.0f;
    float gripHover = 0.0f;

    // which view fits what the user is doing
    View view = View::range;
    Edit edit = Edit::none;
    bool moving = false, internalChange = false, fineHeld = false;
    double now = 0.0, moveStart = 0.0, lastMove = 0.0, lastEdit = 0.0, specSince = 0.0;
    std::vector<std::pair<double, float>> travel;   // (time, pixels) over the last 0.7 s
    void chooseView();

    // editing
    Zone drag = Zone::none, hover = Zone::none;
    juce::Point<float> lastPos;
    float flip = 1.0f;   // -1 = Direction::reversed, read when a drag or scroll starts
    void readDirection();
    double wheelUntil = 0.0;
    Zone wheelZone = Zone::none, wheelOver = Zone::none;     // being turned; what the turn began on, also where a grip has moved away
    Zone zoneAt (juce::Point<float>) const;
    void nudge (float octaves, float pixels);
    void setQ (float newQ);
    float goal() const;
    void beginZone (Zone);
    void endZone (Zone);
    void endWheel();
    void showEntry (Zone);

    // ruler maths
    struct Label { float u; float priority; juce::String text; float weight = 0.0f; float target = 0.0f; };
    struct Tick { float u; int level; float spacing; };
    std::vector<Label> labels;
    std::vector<Tick> ticks;
    float xAt (float octave) const noexcept;
    float slopeAt (float octave) const noexcept;
    float octaveAt (float x) const noexcept;
    float bracketX (int side) const noexcept;
    float labelClearance (float side) const noexcept;
    void chooseLabels();
    juce::Point<float> place (float x, float depth) const noexcept;
    void addArc (juce::Path&, float x0, float x1, float depth, bool startNew) const;
    juce::Path ribbon (float x0, float x1, float d0, float d1) const;

    // spectrum
    struct Peak { float u; float weight; bool present; };
    std::vector<float> levels, steady;
    float specU0 = 3.0f, specStep = 0.03f, ceiling = -40.0f;
    std::vector<Peak> peaks;
    double peakClock = 0.0;
    bool hasSpectrum = false;
    void updateSpectrum (double dt);
    void findPeaks();
    float levelAt (float octave) const noexcept;   // 0..1
    const Peak* nearestPeak (float octave) const noexcept;

    void paintKeys (juce::Graphics&, float depth, float keyHeight, float top);
    void paintSpectrum (juce::Graphics&, float depth, float keyHeight, float top, float xl, float xr);
    void paintReadout (juce::Graphics&);
    void valueChanged() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FrequencyScale)
};

} // namespace st
