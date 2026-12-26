#pragma once

namespace st
{

/** A pane of smoked frosted glass to lay controls on: what lies behind it shows through softly blurred, under a dark
    tint, a hairline edge lit from above and a soft shadow.

    Put it between the component behind (a live display) and the controls. Only the blurred part is drawn when
    something below changes: the area is rendered at a quarter of the resolution, box-blurred and drawn back scaled
    up, so it costs a fraction of painting the display once. Tint, edge and shadow are a cached image.
    Mouse-transparent. The component is `margin` px larger than the glass on every side (room for the shadow).
*/
class FrostPane : public juce::Component
{
public:
    static constexpr int margin = 24;

    /** `behind` is painted through its own paint() (not its children). `paintBackdrop` fills in what is below that
        (the editor background); both use the coordinates of `behind`. */
    FrostPane (juce::Component& behind, std::function<void (juce::Graphics&, juce::Rectangle<int> area)> paintBackdrop = {});

    /** Draws the blurred content in place of behind.paint() (same coordinates), e.g. without handles or labels. */
    void setBehindPainter (std::function<void (juce::Graphics&)> fn) { paintBehind = std::move (fn); repaint(); }

    /** The backdrop (not `behind`) always looks the same: it is painted once for a place of the pane and kept. */
    void setBackdropStandsStill (bool b) { backdropStill = b; backdrop = {}; repaint(); }

    /** Places the glass itself (parent coordinates). */
    void setGlassBounds (juce::Rectangle<int> r) { setBounds (r.expanded (margin)); }
    juce::Rectangle<int> getGlassBounds() const { return getBounds().reduced (margin); }
    void setRadius (float);

    void paint (juce::Graphics&) override;
    void resized() override { sheet.setBounds (getLocalBounds()); }
    bool hitTest (int, int) override { return false; }

private:
    struct Sheet : public juce::Component
    {
        float radius = 16.0f;
        void paint (juce::Graphics&) override;
    };

    juce::Component::SafePointer<juce::Component> behind;
    std::function<void (juce::Graphics&, juce::Rectangle<int>)> paintBackdrop;
    std::function<void (juce::Graphics&)> paintBehind;
    juce::Image image, backdrop;
    juce::Rectangle<int> backdropArea;
    float backdropScale = 0.0f;
    bool backdropStill = false;
    Sheet sheet;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FrostPane)
};

} // namespace st
