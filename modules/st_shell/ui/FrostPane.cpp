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

    // Only what is being repainted, with as much around it as the blur and the scaling reach (a control on the pane that
    // moves repaints its own few pixels, not all of the glass), but never more than the glass itself needs.
    constexpr int down = 4, spill = 12, reach = 28;
    const auto wanted = g.getClipBounds().expanded (reach - spill), visible = wanted.getIntersection (glass);

    // The area in the coordinates of `behind`, on a fixed grid of 4 so the blur does not shimmer while we move.
    auto onGrid = [] (juce::Rectangle<int> r)
    {
        const int x = (r.getX() - spill) & ~(down - 1), y = (r.getY() - spill) & ~(down - 1);
        return juce::Rectangle<int> (x, y, ((r.getRight() + spill - x + down - 1) / down) * down, ((r.getBottom() + spill - y + down - 1) / down) * down);
    };
    const auto here = behind->getLocalArea (this, visible);
    const auto area = onGrid (here);
    const int x0 = area.getX(), y0 = area.getY(), w = area.getWidth() / down, h = area.getHeight() / down;
    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
    auto draw = [&] (juce::Image& to, juce::Rectangle<int> r, auto&& paintIt)
    {
        ScaledDownContext context (to, scale);
        juce::Graphics ig (context);
        ig.addTransform (juce::AffineTransform::translation ((float) -r.getX(), (float) -r.getY()).scaled (1.0f / (float) down));
        ig.reduceClipRegion (r);
        paintIt (ig, r);
    };

    if (image.getWidth() != w || image.getHeight() != h)
        image = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    else
        image.clear (image.getBounds());
    if (paintBackdrop && backdropStill)
    {
        const auto all = onGrid (behind->getLocalArea (this, glass));
        if (backdrop.isNull() || all != backdropArea || std::abs (scale - backdropScale) > 0.001f)
        {
            backdropArea = all;
            backdropScale = scale;
            backdrop = juce::Image (juce::Image::ARGB, all.getWidth() / down, all.getHeight() / down, true, juce::SoftwareImageType());
            draw (backdrop, all, paintBackdrop);
        }
        const juce::Image::BitmapData from (backdrop, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData to (image, juce::Image::BitmapData::writeOnly);
        const int dx = (x0 - all.getX()) / down, dy = (y0 - all.getY()) / down;
        for (int y = 0; y < h; ++y) std::memcpy (to.getLinePointer (y), from.getPixelPointer (dx, dy + y), (size_t) (w * to.pixelStride));
    }
    draw (image, area, [this] (juce::Graphics& ig, juce::Rectangle<int> r)
    {
        if (paintBackdrop && ! backdropStill)
        {
            juce::Graphics::ScopedSaveState s (ig);
            paintBackdrop (ig, r);
        }
        if (paintBehind) paintBehind (ig);
        else behind->paint (ig);
    });
    trails_detail::boxBlur (image, 1, 2);

    juce::Path outline;
    outline.addRoundedRectangle (glass.toFloat(), sheet.radius);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    const auto placed = juce::AffineTransform::scale ((float) down)
                            .translated ((float) (visible.getX() + x0 - here.getX()), (float) (visible.getY() + y0 - here.getY()));
    if (visible == glass) { paint::fillPathWithImage (g, outline, image, placed); return; }
    // (not to `visible`: an edge of the glass between two pixels would be cut off twice, and come out too faint)
    const juce::Graphics::ScopedSaveState state (g);
    if (g.reduceClipRegion (wanted)) paint::fillPathWithImage (g, outline, image, placed);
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
