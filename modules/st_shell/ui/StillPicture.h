#pragma once

namespace st
{

/** Keeps a picture of the part of a component that stands still while something else in it moves: a tile's frame, curve and
    text under a moving dot, the scale beside a meter.

    `State` holds everything the picture depends on (with operator==): there is nothing to invalidate by hand. While it
    changes, and in the first frame after that, the content is painted directly: a picture that is thrown away in the next
    frame costs more than it saves. The picture's pixels lie exactly on the window's, wherever the component is.

        still.draw (g, *this, getLocalBounds(), State { value, isMouseOver() }, [&] (juce::Graphics& p) { paintDial (p); }); */
template <typename State>
class StillPicture
{
public:
    /** `paint` draws the content in the coordinates of `c`, inside `area`. */
    template <typename Paint>
    void draw (juce::Graphics& g, const juce::Component& c, juce::Rectangle<int> area, const State& state, Paint&& paint)
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const auto* top = c.getTopLevelComponent();
        const auto corner = area.getPosition().toFloat(), a = top->getLocalPoint (&c, corner);
        const float perUnit = top->getLocalPoint (&c, corner.translated (100.0f, 0.0f)).getDistanceFrom (a) / 100.0f;
        const auto pixel = perUnit > 0.0f ? a * (scale / perUnit) : juce::Point<float>();
        // how far into a pixel of the window the corner lies
        auto within = [] (float v) { const float f = v - std::floor (v); return f > 0.99f ? 0.0f : f; };
        const juce::Point<float> offset (within (pixel.x), within (pixel.y));

        const bool same = known.has_value() && *known == state && area == keptArea && std::abs (scale - keptScale) < 0.001f
                          && offset.getDistanceFrom (keptOffset) < 0.02f;
        if (! same)
        {
            image = {};
            known = state;
            keptArea = area;
            keptScale = scale;
            keptOffset = offset;
            paint (g);
            return;
        }
        if (area.isEmpty()) return;
        if (image.isNull())
        {
            image = juce::Image (juce::Image::ARGB, (int) std::ceil ((float) area.getWidth() * scale + offset.x),
                                 (int) std::ceil ((float) area.getHeight() * scale + offset.y), true);
            juce::Graphics p (image);
            p.addTransform (juce::AffineTransform::translation (-corner.x, -corner.y).scaled (scale).translated (offset));
            paint (p);
        }
        g.setOpacity (1.0f);
        g.drawImageTransformed (image, juce::AffineTransform::translation (-offset.x, -offset.y).scaled (1.0f / scale).translated (corner));
    }

    /** Forgets the picture (a component that is hidden for long need not hold it). */
    void clear() { image = {}; known.reset(); }

private:
    juce::Image image;
    std::optional<State> known;
    juce::Rectangle<int> keptArea;
    juce::Point<float> keptOffset;
    float keptScale = 0.0f;
};

} // namespace st
