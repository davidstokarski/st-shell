namespace st
{

namespace
{
    /** Renders small but reports the window's pixel scale, so a component that keeps images for that scale uses the
        ones it has instead of rebuilding them for us and again for the window in every frame. */
    struct ScaledDownContext : public juce::LowLevelGraphicsSoftwareRenderer
    {
        ScaledDownContext (const juce::Image& im, float s) : juce::LowLevelGraphicsSoftwareRenderer (im), reported (s) {}
        float getPhysicalPixelScaleFactor() const override { return reported; }
        const float reported;
    };
}

FrostPane::FrostPane (juce::Component& c, std::function<void (juce::Graphics&, juce::Rectangle<int>)> bg)
    : behind (&c), paintBackdrop (std::move (bg))
{
    setInterceptsMouseClicks (false, false);
    sheet.setInterceptsMouseClicks (false, false);
    sheet.setBufferedToImage (true);
    addAndMakeVisible (sheet);
}

void FrostPane::setRadius (float r)
{
    sheet.radius = r;
    sheet.repaint();
    repaint();
}

void FrostPane::paint (juce::Graphics& g)
{
    const auto glass = getLocalBounds().reduced (margin);
    if (behind == nullptr || glass.getWidth() < 8 || glass.getHeight() < 8 || ! g.clipRegionIntersects (glass)) return;

    // The area in the coordinates of `behind`, on a fixed grid of 4 so the blur does not shimmer while we move.
    constexpr int down = 4, spill = 12;
    const auto here = behind->getLocalArea (this, glass);
    const int x0 = (here.getX() - spill) & ~(down - 1), y0 = (here.getY() - spill) & ~(down - 1);
    const int w = (here.getRight() + spill - x0 + down - 1) / down, h = (here.getBottom() + spill - y0 + down - 1) / down;
    const juce::Rectangle<int> area (x0, y0, w * down, h * down);

    if (image.getWidth() != w || image.getHeight() != h)
        image = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    else
        image.clear (image.getBounds());
    {
        ScaledDownContext context (image, g.getInternalContext().getPhysicalPixelScaleFactor());
        juce::Graphics ig (context);
        ig.addTransform (juce::AffineTransform::translation ((float) -x0, (float) -y0).scaled (1.0f / (float) down));
        ig.reduceClipRegion (area);
        if (paintBackdrop)
        {
            juce::Graphics::ScopedSaveState s (ig);
            paintBackdrop (ig, area);
        }
        if (paintBehind) paintBehind (ig);
        else behind->paint (ig);
    }
    trails_detail::boxBlur (image, 1, 2);

    juce::Path outline;
    outline.addRoundedRectangle (glass.toFloat(), sheet.radius);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.setFillType (juce::FillType (image, juce::AffineTransform::scale ((float) down)
                                              .translated ((float) (glass.getX() + x0 - here.getX()), (float) (glass.getY() + y0 - here.getY()))));
    g.fillPath (outline);
}

void FrostPane::Sheet::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().reduced (margin).toFloat();
    if (r.isEmpty()) return;
    const float top = r.getY(), bottom = r.getBottom();
    juce::Path outline;
    outline.addRoundedRectangle (r, radius);

    // soft shadow, only outside the glass
    {
        juce::Graphics::ScopedSaveState s (g);
        juce::Path outside;
        outside.addRectangle (getLocalBounds().toFloat());
        outside.addPath (outline);
        outside.setUsingNonZeroWinding (false);
        g.reduceClipRegion (outside);
        juce::DropShadow (juce::Colours::black.withAlpha (0.55f), 18, { 0, 6 }).drawForPath (g, outline);
    }

    // smoke: a lighter top, dark enough everywhere that controls stay easy to read
    juce::ColourGradient tint (juce::Colour (0xff4a4753).withAlpha (0.34f), 0.0f, top, juce::Colour (0xff141317).withAlpha (0.66f), 0.0f, bottom, false);
    tint.addColour (0.45, juce::Colour (0xff25232a).withAlpha (0.5f));
    g.setGradientFill (tint);
    g.fillPath (outline);
    g.setColour (juce::Colour (0xff151418).withAlpha (0.5f));
    g.fillPath (outline);

    juce::ColourGradient edge (juce::Colours::white.withAlpha (0.34f), 0.0f, top, juce::Colours::white.withAlpha (0.15f), 0.0f, bottom, false);
    edge.addColour (0.3, juce::Colours::white.withAlpha (0.12f));
    g.setGradientFill (edge);
    g.drawRoundedRectangle (r.reduced (0.45f), radius - 0.45f, 0.9f);
}

} // namespace st
