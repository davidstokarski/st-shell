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
            if (betweenSteps > 0.0f && std::abs (scale - 1.0f) > 0.001f)
            {
                const juce::Graphics::ScopedSaveState state (g);
                g.addTransform (juce::AffineTransform::translation (betweenSteps / scale, betweenSteps / scale));
                paint (g);
            }
            else paint (g);
            return;
        }
        if (area.isEmpty()) return;
        if (image.isNull())
        {
            image = juce::Image (juce::Image::ARGB, (int) std::ceil ((float) area.getWidth() * scale + offset.x),
                                 (int) std::ceil ((float) area.getHeight() * scale + offset.y), true);
            juce::Graphics p (image);
            const float past = std::abs (scale - 1.0f) > 0.001f ? betweenSteps : 0.0f;
            p.addTransform (juce::AffineTransform::translation (-corner.x, -corner.y).scaled (scale).translated (offset.x + past, offset.y + past));
            paint (p);
        }
        g.setOpacity (1.0f);
        g.drawImageTransformed (image, juce::AffineTransform::translation (paint::pastThePixel - offset.x, paint::pastThePixel - offset.y).scaled (1.0f / scale).translated (corner));
    }

    /** Forgets the picture (a component that is hidden for long need not hold it). */
    void clear() { image = {}; known.reset(); }

private:
    /** Off the Mac shapes and lines of text are placed in steps of 1/256 of a pixel, texts on whole rows even. What lies exactly
        between two of them (a text centred on half a pixel) would go to one side here and to the other in the picture, whose
        coordinates are smaller: both are moved by the same hair, away from the steps. */
   #if JUCE_MAC
    static constexpr float betweenSteps = 0.0f;
   #else
    static constexpr float betweenSteps = 1.5f / 256.0f;
   #endif

    juce::Image image;
    std::optional<State> known;
    juce::Rectangle<int> keptArea;
    juce::Point<float> keptOffset;
    float keptScale = 0.0f;
};

} // namespace st
