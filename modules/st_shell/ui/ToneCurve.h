#pragma once

namespace st
{

/** A few bipolar parameters as points on one smooth curve (tone controls): small rings dragged up and down, a
    monotone line through them (it never overshoots a point), a soft fill down to the zero line.

    Each ring is a complete parameter control: drag (shift = fine), wheel, double-click / Cmd-click / alt-click like
    every st::Knob (Knob::setDoubleClickEntersValue), typed values, host menu, tooltip and modulation (drop a source
    on the ring's column; the range is drawn beside the ring and dragged to change the depth). Anywhere in a ring's
    column grabs that ring. The caption shows the name and value of the ring in use.

        st::ToneCurve tone { { { &low, "Low" }, { &mid, "Mid" }, { &high, "High" } }, &undo, "Tone" };

    Zero is the parameters' default. Suggested size: about 26 px per point x 88 (with the 16 px caption).
*/
class ToneCurve : public juce::Component, public ModulationZones
{
public:
    struct Point
    {
        juce::RangedAudioParameter* param = nullptr;
        juce::String name;       // short: shown with the value in the caption
        juce::String tooltip;
    };

    ToneCurve (std::vector<Point>, juce::UndoManager* = nullptr, const juce::String& caption = {});
    ~ToneCurve() override;

    void setColour (juce::Colour c) { colour = c; repaint(); }

    int getNumPoints() const noexcept { return (int) handles.size(); }
    /** The control of one point (tests, extra menu items through extendContextMenu). */
    ParameterControl& getPoint (int) const;
    /** Centre of a ring in local coordinates. */
    juce::Point<float> getPointPosition (int) const;
    /** Opens the typed-value box of one point. */
    void showTextEntry (int point);

    void paint (juce::Graphics&) override;
    void resized() override;

    int getNumModulationZones() const override { return getNumPoints(); }
    juce::RangedAudioParameter* getModulationZoneParameter (int) const override;
    void setModulationZoneBinding (int, Binding) override;
    void setModulationZoneHint (int, bool show, juce::Colour) override;
    juce::Point<float> getModulationZoneAnchor (int) const override;
    juce::Rectangle<float> getModulationZoneBounds (int) const override;

    static constexpr float captionHeight = 16.0f;

private:
    class Handle;
    std::vector<std::unique_ptr<Handle>> handles;
    juce::String caption;
    juce::Colour colour;
    std::unique_ptr<juce::TextEditor> textEntry;

    juce::Rectangle<float> getPlot() const;
    float yFor (const Handle&, float normalised) const;
    juce::Path makeCurve (float amount) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ToneCurve)
};

} // namespace st
