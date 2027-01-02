#pragma once

namespace st
{

/** What a plug-in shows on its card in the multiview (ProcessorBase::createStripView). The multiview draws the card around it:
    face, glyph and name (top left), power button (top right), outline.

    One component, three pictures, told apart by the size it gets (modeFor), so it also works in the multiviews of older ST
    plug-ins and rendered off screen for another one:
      small   many plug-ins on the track: one glance, a number or a shape
      normal  the plug-in's display in small. Not touched: a click opens the card
      open    the picture with things to drag on the left, what it belongs to and its knobs on the right

    Subclasses draw the picture and name the knobs; the base lays out, moves the handles, shows values, animates. */
class CardView : public juce::Component, private juce::Timer
{
public:
    enum class Mode { small, normal, open };

    explicit CardView (ProcessorBase&);
    ~CardView() override;

    static constexpr int normalHeight = 116, smallHeight = 56, openHeight = 148;
    static Mode modeFor (int width, int height) noexcept { return height > 122 ? Mode::open : height <= 64 || width < 150 ? Mode::small : Mode::normal; }
    Mode getMode() const noexcept { return modeFor (getWidth(), getHeight()); }
    /** For ProcessorBase::getStripWidth. weight: how much of a track's room a closed card takes next to others (about 1). */
    static int widthFor (int height, float weight, int numKnobs);

    /** The line above the knobs: a chip (e.g. the band's shape, the style) and a few quiet words after it. */
    struct Heading
    {
        juce::String chip, side;
        juce::Colour colour;
        std::function<void()> press;   // opens a menu (st::showMenu with atMouse = true); null = not clickable
    };

    /** A thing to drag in the open picture. The values are the parameters' plain values where the pointer is. */
    struct Handle
    {
        juce::Rectangle<float> area;
        juce::String name;
        juce::RangedAudioParameter *x = nullptr, *y = nullptr;
        std::function<float (float)> xValue, yValue;
        std::function<void()> press;   // on mouse down (select the band, switch something)
    };

    struct KnobSpec
    {
        juce::RangedAudioParameter* param = nullptr;
        juce::String label;
        juce::Colour colour = {};                         // transparent = the heading's
        bool bipolar = false;
        std::function<juce::String (float)> text = {};    // plain value -> text (null = the parameter's own, shortened)
        std::function<float()> resetValue = {};           // plain value a reset goes to (null = the parameter's default)
        juce::RangedAudioParameter* lower = nullptr;      // continues it below its minimum (Knob::setLowerRange); `text` gets the value of both
    };

    int getNumKnobs() const noexcept { return (int) knobs.size(); }
    /** The knob, or null; not visible when the card has no room for it. */
    Knob* getKnob (int i) const noexcept { return juce::isPositiveAndBelow (i, (int) knobs.size()) ? knobs[(size_t) i].get() : nullptr; }
    /** The handles as laid out now (none unless open), the picture's and the heading's area. */
    std::vector<Handle> getHandlesNow() const { return getMode() == Mode::open ? getHandles (pictureArea()) : std::vector<Handle>(); }
    juce::Rectangle<float> pictureArea() const;
    juce::Rectangle<float> headingArea() const;
    /** One step of the animation (normally by its own timer). */
    void tick (double dt);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

protected:
    ProcessorBase& base;

    /** Draws the picture into `area`; its corners and the name's place (top left, about 70 x 26) are the card's. */
    virtual void paintPicture (juce::Graphics&, juce::Rectangle<float> area, Mode) = 0;
    /** Moves what is alive. True = draw again. */
    virtual bool advance (double dt) { juce::ignoreUnused (dt); return true; }
    virtual Heading getHeading() const { return {}; }
    virtual std::vector<Handle> getHandles (juce::Rectangle<float> picture) const { juce::ignoreUnused (picture); return {}; }
    /** The knobs of the open card, the most important first (narrow cards only show the first ones). Asked for on every tick:
        when it names other parameters, the knobs are made anew. */
    virtual std::vector<KnobSpec> getKnobs() const = 0;
    /** For something else than a chip above the knobs (then also handle clicks in headingPressed). */
    virtual void paintHeading (juce::Graphics&, juce::Rectangle<float> area);
    virtual bool headingPressed (juce::Point<float>, juce::Rectangle<float> area) { juce::ignoreUnused (area); return false; }

    /** The handle under the pointer or being dragged, or -1. */
    int activeHandle() const noexcept { return dragged >= 0 ? dragged : hovered; }
    bool isDragging() const noexcept { return dragged >= 0; }
    /** Sets a parameter as one gesture and one undo step. */
    void setValue (juce::RangedAudioParameter&, float plain);

private:
    struct Shown { juce::RangedAudioParameter* param; juce::String label; bool operator== (const Shown&) const = default; };
    std::vector<KnobSpec> specs;
    std::vector<Shown> shown;
    std::vector<std::unique_ptr<Knob>> knobs;
    juce::StringArray values;
    juce::String headingText;
    juce::Colour headingColour;
    int visibleKnobs = 0, hovered = -1, dragged = -1;
    Handle drag;
    PointerTrail trail;
    double lastTick = 0.0, lastPaint = 0.0;

    static constexpr float knobStep = 57.0f, side = 11.0f;
    float controlsWidth() const { return (float) visibleKnobs * knobStep + 2.0f * side; }
    void updateKnobs();
    void layoutKnobs();
    bool updateValues();
    int handleAt (juce::Point<float>) const;
    void endDrag();
    juce::Rectangle<float> chipArea (const Heading&) const;
    void timerCallback() override;
};

//==============================================================================
/** The marks every card uses, so all of them speak the same language. */
namespace card
{
    /** 0..1 along 20 Hz .. 20 kHz, and back. */
    float positionOf (float hz) noexcept;
    float hzAt (float position) noexcept;

    /** A line through n + 1 points; `at` maps 0..1 to a point. */
    juce::Path line (int n, const std::function<juce::Point<float> (float)>& at);
    /** The same line closed down (or up) to `y`. */
    juce::Path filled (const juce::Path& line, float y);

    /** Faint frequency lines; with numbers in the open card. */
    void grid (juce::Graphics&, juce::Rectangle<float> area, bool numbers);
    /** A pill on a line: drag it. Lit = the selected one. */
    void pill (juce::Graphics&, juce::Point<float> centre, juce::Colour, bool lit, bool open, bool hover = false);
    /** A dial's track and value as an open ring on a dark disc. */
    void ring (juce::Graphics&, juce::Point<float> centre, float radius, float from, float to, juce::Colour, bool track = true);
    void text (juce::Graphics&, const juce::String&, float x, float baseline, float size, juce::Colour, juce::Justification = juce::Justification::left);
    /** The card's glyph (18 x 18 path) scaled into `area`. */
    void glyph (juce::Graphics&, const juce::Path&, juce::Rectangle<float> area, juce::Colour, float width = 1.7f);
    /** "+3.5", with a real minus sign; "0.0". */
    juce::String signedText (float value, int decimals = 1);
    juce::String hzText (float hz);

    /** The live spectrum behind a card. Never takes samples away from the window's analyser. */
    class Spectrum
    {
    public:
        explicit Spectrum (AnalyzerSource&, int points = 160);
        bool update (double dt) { return analyzer.update (dt); }
        /** Level 0..1 (-90..0 dB, a little tilted so that music lies level) at a position 0..1. */
        float at (float position) const noexcept;
        /** The line over `area`: silence at its bottom, full level at its top. */
        juce::Path line (juce::Rectangle<float> area) const;
    private:
        SpectrumAnalyzer analyzer;
    };

    /** Level and gain reduction of the last seconds (the compressors). */
    class History
    {
    public:
        explicit History (const LevelHistory&, double seconds = 3.0);
        bool update (double dt);
        /** The gain change right now, held and let go smoothly (dB, negative = less). */
        float gainDb() const noexcept { return gain; }
        /** Level as a soft body, what is taken away from the top in `live`. levelY / gainY map dB to y (gain as a positive number). */
        void draw (juce::Graphics&, juce::Rectangle<float> area, juce::Colour live, const std::function<float (float)>& levelY,
                   const std::function<float (float)>& gainY) const;
        /** Strongest level and gain change in each of n steps, oldest first (dB). */
        void steps (int n, std::vector<float>& level, std::vector<float>& gainChange) const;
    private:
        HistoryReader reader;
        SmoothScroll scroll;
        double seconds;
        float gain = 0.0f;
        mutable HistoryPaths paths;
    };
}

} // namespace st
