namespace st
{

CardView::CardView (ProcessorBase& p) : base (p)
{
    startTimerHz (30);     // (no size yet: laying out asks the subclass, which isn't there before its own constructor)
}

CardView::~CardView()
{
    stopTimer();
    endDrag();
}

int CardView::widthFor (int height, float weight, int numKnobs)
{
    if (height <= 122) return juce::roundToInt (250.0f * weight);
    return juce::roundToInt ((float) height * 2.2f + (float) numKnobs * knobStep + 2.0f * side);
}

juce::Rectangle<float> CardView::pictureArea() const
{
    auto r = getLocalBounds().toFloat();
    return getMode() == Mode::open ? r.withTrimmedRight (controlsWidth()) : r;
}

juce::Rectangle<float> CardView::headingArea() const
{
    // (the card's power button is at the right end)
    return juce::Rectangle<float> (pictureArea().getRight() + 14.0f, 8.0f, controlsWidth() - 14.0f - 34.0f, 22.0f);
}

//==============================================================================
void CardView::updateKnobs()
{
    if (dragged >= 0) return;
    for (auto& k : knobs) if (k->isMouseButtonDown()) return;   // never take a knob away from under the finger

    specs = getKnobs();
    std::vector<Shown> next;
    for (auto& s : specs) next.push_back ({ s.param, s.label });
    const auto heading = getHeading();
    if (next != shown)
    {
        shown = std::move (next);
        knobs.clear();
        for (auto& s : specs)
        {
            auto k = std::make_unique<Knob> (*s.param, &base.undoManager, s.label);
            k->setSize (Knob::Size::mini);
            k->setLook (Knob::Look::glass);   // on every card, also of a plug-in whose own window has other knobs
            k->setBipolar (s.bipolar);
            k->setTitle (s.label);
            k->getResetValue = s.resetValue;
            k->setLowerRange (s.lower);
            addChildComponent (*k);
            knobs.push_back (std::move (k));
        }
        headingColour = {};
        layoutKnobs();
        repaint();
    }
    if (heading.colour != headingColour)
    {
        headingColour = heading.colour;
        for (size_t i = 0; i < knobs.size(); ++i)
            knobs[i]->setColour (! specs[i].colour.isTransparent() ? specs[i].colour : heading.colour.isTransparent() ? Theme::get().curve : heading.colour);
        repaint();
    }
}

void CardView::layoutKnobs()
{
    const bool open = getMode() == Mode::open;
    // narrow cards keep a picture worth looking at and show the first knobs only
    const float room = (float) getWidth() - 2.0f * side;
    const int fits = juce::jmax (1, (int) ((room - 170.0f) / knobStep));
    visibleKnobs = ! open ? 0 : juce::jmin ((int) knobs.size(), fits, getWidth() < 600 ? 4 : 99);
    const float x0 = pictureArea().getRight() + side, cy = 0.5f * (float) getHeight() - 1.0f;
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        knobs[i]->setVisible ((int) i < visibleKnobs);
        knobs[i]->setBounds (juce::Rectangle<float> (44.0f, 44.0f).withCentre ({ x0 + knobStep * ((float) i + 0.5f), cy }).toNearestInt());
    }
}

void CardView::resized()
{
    hovered = -1;
    updateKnobs();
    layoutKnobs();
    updateValues();
}

void CardView::setValue (juce::RangedAudioParameter& p, float plain)
{
    base.undoManager.beginNewTransaction (p.getName (48));
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.convertTo0to1 (plain));
    p.endChangeGesture();
}

//==============================================================================
void CardView::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (! isVisible()) { lastTick = now; return; }
    // nobody looks (scrolled away, another multiview's card in the background): now and then is enough
    if (now - lastPaint > 0.6 && now - lastTick < 0.25) return;
    const double dt = lastTick > 0.0 ? juce::jlimit (0.0, 0.25, now - lastTick) : 1.0 / 30.0;
    lastTick = now;
    tick (dt);
    const int hz = getMode() == Mode::open ? 60 : 30;
    if (getTimerInterval() != 1000 / hz) startTimerHz (hz);
}

void CardView::tick (double dt)
{
    updateKnobs();
    bool changed = advance (dt);
    if (getMode() == Mode::open) changed = updateValues() || changed;
    if (changed) repaint();
}

bool CardView::updateValues()
{
    juce::StringArray next;
    for (auto& s : specs)
    {
        const auto& p = s.lower != nullptr && params::isInLowerRange (*s.param, *s.lower) ? *s.lower : *s.param;
        next.add (s.text ? s.text (p.convertFrom0to1 (p.getValue())) : p.getCurrentValueAsText());
    }
    const auto h = getHeading();
    if (next == values && headingText == h.chip + h.side) return false;
    values = next;
    headingText = h.chip + h.side;
    return true;
}

//==============================================================================
juce::Rectangle<float> CardView::chipArea (const Heading& h) const
{
    const auto a = headingArea();
    const float w = fonts::stringWidth (fonts::semibold (12.0f), h.chip) + (h.press ? 33.0f : 20.0f);
    return a.withWidth (juce::jmin (a.getWidth(), w));
}

void CardView::paintHeading (juce::Graphics& g, juce::Rectangle<float> area)
{
    const auto& t = Theme::get();
    const auto h = getHeading();
    if (h.chip.isEmpty()) return;
    const auto chip = chipArea (h);
    g.setColour (t.silkWell.withAlpha (0.65f));
    g.fillRoundedRectangle (chip, 7.0f);
    g.setColour (juce::Colours::white.withAlpha (0.12f));
    g.drawRoundedRectangle (chip.reduced (0.5f), 6.5f, 1.0f);
    const auto ink = juce::Colours::white.interpolatedWith (h.colour, 0.35f);
    g.setColour (ink);
    g.setFont (fonts::semibold (12.0f));
    g.drawText (h.chip, chip.withTrimmedLeft (10.0f).withTrimmedRight (h.press ? 21.0f : 4.0f), juce::Justification::centredLeft, true);
    if (h.press) paint::menuArrow (g, { chip.getRight() - 12.5f, chip.getCentreY() + 0.5f }, ink.withAlpha (0.75f));
    if (h.side.isNotEmpty())
    {
        const auto rest = area.withLeft (chip.getRight() + 9.0f);
        g.setFont (fonts::medium (11.5f));
        if (fonts::stringWidth (fonts::medium (11.5f), h.side) <= rest.getWidth())
        {
            g.setColour (t.silkInkQuiet);
            g.drawText (h.side, rest, juce::Justification::centredLeft, false);
        }
    }
}

void CardView::paint (juce::Graphics& g)
{
    lastPaint = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const auto mode = getMode();
    const auto picture = pictureArea();
    {
        const juce::Graphics::ScopedSaveState state (g);
        if (g.reduceClipRegion (picture.getSmallestIntegerContainer())) paintPicture (g, picture, mode);
    }
    if (mode != Mode::open) return;

    // the controls' side: the picture sinks into it, a line that fades at both ends
    const auto& t = Theme::get();
    const auto ground = t.bg1.interpolatedWith (t.bg2, 0.5f);
    const auto controls = getLocalBounds().toFloat().withLeft (picture.getRight());
    g.setColour (ground);
    g.fillRect (controls);
    g.setGradientFill (juce::ColourGradient (ground.withAlpha (0.0f), controls.getX() - 26.0f, 0.0f, ground, controls.getX() + 0.5f, 0.0f, false));
    g.fillRect (controls.withX (controls.getX() - 26.0f).withWidth (27.0f));
    paint::fadedLine (g, { controls.getX(), 0.0f }, { controls.getX(), controls.getBottom() }, juce::Colours::white.withAlpha (0.16f), 1.0f, 0.5f);

    paintHeading (g, headingArea());

    for (int i = 0; i < visibleKnobs; ++i)
    {
        const auto k = knobs[(size_t) i]->getBounds().toFloat();
        const bool touched = knobs[(size_t) i]->isShowingValue();
        const auto row = juce::Rectangle<float> (knobStep + 4.0f, 16.0f).withCentre ({ k.getCentreX(), k.getBottom() + 9.0f });
        g.setColour (t.text);
        g.setFont (fonts::semibold (11.5f));
        g.drawFittedText (specs[(size_t) i].label, row.toNearestInt(), juce::Justification::centred, 1, 0.8f);
        g.setColour (touched ? t.text : t.silkInkQuiet);
        g.setFont (fonts::medium (11.5f));
        g.drawFittedText (values[i], row.translated (0.0f, 16.0f).toNearestInt(), juce::Justification::centred, 1, 0.75f);
    }
}

//==============================================================================
int CardView::handleAt (juce::Point<float> p) const
{
    const auto handles = getHandlesNow();
    int best = -1;
    float nearest = 1.0e9f;
    for (int i = 0; i < (int) handles.size(); ++i)
        if (const auto& a = handles[(size_t) i].area; a.expanded (3.0f).contains (p) && a.getCentre().getDistanceFrom (p) < nearest)
        {
            best = i;
            nearest = a.getCentre().getDistanceFrom (p);
        }
    return best;
}

void CardView::mouseMove (const juce::MouseEvent& e)
{
    const int h = handleAt (e.position);
    const auto heading = getHeading();
    const bool chip = getMode() == Mode::open && heading.press && chipArea (heading).contains (e.position);
    setMouseCursor (h >= 0 || chip ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    if (h != hovered) { hovered = h; repaint(); }
}

void CardView::mouseExit (const juce::MouseEvent&)
{
    if (hovered >= 0) { hovered = -1; repaint(); }
}

void CardView::mouseDown (const juce::MouseEvent& e)
{
    if (getMode() != Mode::open || e.mods.isRightButtonDown()) return;
    if (headingArea().expanded (0.0f, 4.0f).contains (e.position) && headingPressed (e.position, headingArea())) { tick (0.0); return; }
    if (const auto heading = getHeading(); heading.press && chipArea (heading).contains (e.position)) { heading.press(); return; }

    const int i = handleAt (e.position);
    if (i < 0) return;
    drag = getHandlesNow()[(size_t) i];
    trail.begin (e);
    if (drag.press) { drag.press(); tick (0.0); }
    if (drag.x == nullptr && drag.y == nullptr) { repaint(); return; }
    dragged = i;
    base.undoManager.beginNewTransaction (drag.name);
    for (auto* p : { drag.x, drag.y }) if (p != nullptr) p->beginChangeGesture();
    repaint();
}

void CardView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragged < 0) return;
    const auto at = drag.area.getCentre() + trail.move (e);      // follows the pointer, with Shift a fifth of the way
    if (e.getDistanceFromDragStart() < 2) return;
    auto set = [] (juce::RangedAudioParameter* p, const std::function<float (float)>& value, float where)
    {
        if (p != nullptr && value) p->setValueNotifyingHost (p->convertTo0to1 (juce::jlimit (p->getNormalisableRange().start, p->getNormalisableRange().end, value (where))));
    };
    set (drag.x, drag.xValue, at.x);
    set (drag.y, drag.yValue, at.y);
    repaint();
}

void CardView::mouseUp (const juce::MouseEvent&)
{
    endDrag();
    repaint();
}

void CardView::endDrag()
{
    if (std::exchange (dragged, -1) < 0) return;
    for (auto* p : { drag.x, drag.y }) if (p != nullptr) p->endChangeGesture();
    StateUndoManager::takeValuesOf (&base.undoManager);
}

//==============================================================================
namespace card
{
    namespace { constexpr float octaves = 9.965784f; }
    float positionOf (float hz) noexcept { return std::log2 (juce::jmax (1.0f, hz) / 20.0f) / octaves; }
    float hzAt (float position) noexcept { return 20.0f * std::exp2 (octaves * position); }

    juce::Path line (int n, const std::function<juce::Point<float> (float)>& at)
    {
        juce::Path p;
        p.preallocateSpace (3 * n + 8);
        for (int i = 0; i <= n; ++i)
        {
            const auto q = at ((float) i / (float) n);
            if (i == 0) p.startNewSubPath (q); else p.lineTo (q);
        }
        return p;
    }

    juce::Path filled (const juce::Path& l, float y)
    {
        auto p = l;
        if (p.isEmpty()) return p;
        const auto b = l.getBounds();
        p.lineTo (b.getRight(), y);
        p.lineTo (b.getX(), y);
        p.closeSubPath();
        return p;
    }

    void grid (juce::Graphics& g, juce::Rectangle<float> a, bool numbers)
    {
        for (int hz : { 50, 100, 200, 500, 1000, 2000, 5000, 10000 })
        {
            const float x = a.getX() + a.getWidth() * positionOf ((float) hz);
            paint::fadedLine (g, { x, a.getY() }, { x, a.getBottom() }, juce::Colours::white.withAlpha (0.055f), 1.0f, 0.25f);
            if (numbers && x < a.getRight() - 24.0f)
                text (g, hz >= 1000 ? juce::String (hz / 1000) + "k" : juce::String (hz), x, a.getBottom() - 7.0f, 11.0f, Theme::get().textFaint, juce::Justification::horizontallyCentred);
        }
    }

    void pill (juce::Graphics& g, juce::Point<float> c, juce::Colour colour, bool lit, bool open, bool hover)
    {
        const auto r = juce::Rectangle<float> (open ? 34.0f : 26.0f, 15.0f).withCentre (c);
        const auto& t = Theme::get();
        g.setColour (t.bg1);
        g.fillRoundedRectangle (r, 7.5f);
        if (lit || hover) { g.setColour (colour.withAlpha (lit ? 0.4f : 0.2f)); g.fillRoundedRectangle (r, 7.5f); }
        g.setColour (colour);
        g.drawRoundedRectangle (r.reduced (0.75f), 6.75f, 1.5f);
        g.setColour (lit ? t.silkMark : colour);
        g.fillRoundedRectangle (juce::Rectangle<float> (10.0f, 1.8f).withCentre (c), 0.9f);
    }

    void ring (juce::Graphics& g, juce::Point<float> c, float radius, float from, float to, juce::Colour colour, bool track)
    {
        constexpr float travel = 2.36f;
        const juce::PathStrokeType stroke (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        auto arc = [&] (float a, float b)
        {
            juce::Path p;
            p.addCentredArc (c.x, c.y, radius - 2.0f, radius - 2.0f, 0.0f, -travel + 2.0f * travel * a, -travel + 2.0f * travel * b, true);
            g.strokePath (p, stroke);
        };
        if (track)
        {
            g.setColour (Theme::get().silkWell);
            g.fillEllipse (juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (c));
            g.setColour (juce::Colours::white.withAlpha (0.15f));
            arc (0.0f, 1.0f);
        }
        if (to - from < 0.002f) return;
        g.setColour (colour);
        arc (juce::jlimit (0.0f, 1.0f, from), juce::jlimit (0.0f, 1.0f, to));
    }

    void text (juce::Graphics& g, const juce::String& s, float x, float baseline, float size, juce::Colour colour, juce::Justification just)
    {
        const auto font = size > 11.5f || just != juce::Justification::horizontallyCentred ? fonts::semibold (size) : fonts::medium (size);
        const float w = fonts::stringWidth (font, s);
        g.setFont (font);
        g.setColour (colour);
        g.drawSingleLineText (s, juce::roundToInt (just.testFlags (juce::Justification::right) ? x - w : just.testFlags (juce::Justification::horizontallyCentred) ? x - 0.5f * w : x),
                              juce::roundToInt (baseline));
    }

    void glyph (juce::Graphics& g, const juce::Path& p, juce::Rectangle<float> area, juce::Colour colour, float width)
    {
        const float k = area.getWidth() / 18.0f;
        g.setColour (colour);
        g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                      juce::AffineTransform::scale (k).translated (area.getX(), area.getY()));
    }

    juce::String signedText (float v, int decimals)
    {
        const auto number = juce::String (std::abs (v), decimals);
        const bool zero = number.getFloatValue() == 0.0f;
        return (zero ? juce::String() : v > 0.0f ? juce::String ("+") : juce::String::charToString (0x2212)) + number;
    }

    juce::String hzText (float hz) { return hz >= 1000.0f ? juce::String (hz / 1000.0f, hz >= 9995.0f ? 1 : 2) + "k" : juce::String (juce::roundToInt (hz)) + " Hz"; }

    //==============================================================================
    namespace
    {
        SpectrumAnalyzer::Options spectrumOptions (int points)
        {
            SpectrumAnalyzer::Options o;
            o.fftOrder = 11;
            o.hopSize = 512;
            o.numDisplayPoints = points;
            o.minHz = 20.0f;
            o.maxHz = 20000.0f;
            o.nonConsuming = true;
            return o;
        }
    }

    Spectrum::Spectrum (AnalyzerSource& s, int points) : analyzer (s, spectrumOptions (points)) {}

    float Spectrum::at (float position) const noexcept
    {
        const auto& l = analyzer.getLevelsDb();
        if (l.size() < 2) return 0.0f;
        const float x = juce::jlimit (0.0f, 1.0f, position) * (float) (l.size() - 1);
        const auto i = juce::jmin ((size_t) x, l.size() - 2);
        const float f = x - (float) i, db = l[i] + f * (l[i + 1] - l[i]);
        return juce::jlimit (0.0f, 1.0f, 1.0f + db / 90.0f);
    }

    juce::Path Spectrum::line (juce::Rectangle<float> a) const
    {
        const int n = juce::jlimit (20, 220, juce::roundToInt (a.getWidth() / 3.0f));
        return card::line (n, [&] (float x) { return juce::Point<float> (a.getX() + a.getWidth() * x, a.getBottom() - a.getHeight() * at (x)); });
    }

    //==============================================================================
    History::History (const LevelHistory& h, double s) : reader (h, 1024, 260.0f), seconds (s) {}

    bool History::update (double dt)
    {
        const int fresh = reader.update();
        const auto peak = reader.peakOfNewest (fresh);
        const auto before = scroll.getPosition();
        scroll.update (dt, reader.end(), reader.getFrameRate());
        const float target = fresh > 0 ? peak.grDb : gain, last = gain;
        gain = std::abs (target) > std::abs (gain) ? target : gain + (1.0f - (float) std::exp (-dt / 0.12)) * (target - gain);
        return fresh > 0 || std::abs (scroll.getPosition() - before) > 0.01 || std::abs (gain - last) > 0.01f;
    }

    void History::draw (juce::Graphics& g, juce::Rectangle<float> a, juce::Colour live, const std::function<float (float)>& levelY,
                        const std::function<float (float)>& gainY) const
    {
        const auto& t = Theme::get();
        const double fpp = seconds * reader.getFrameRate() / (double) juce::jmax (1.0f, a.getWidth());
        const float top = gainY (0.0f);
        paths.build (reader, scroll.getPosition(), a.getX() - 2.0f, a.getRight(), fpp, levelY, [&] (float db) { return gainY (std::abs (db)); }, a.getBottom(), top);
        if (! paths.any) return;
        const auto body = t.spectrum;
        g.setGradientFill (juce::ColourGradient (body.withAlpha (0.34f), 0.0f, a.getY() + 20.0f, body.withAlpha (0.02f), 0.0f, a.getBottom(), false));
        g.fillPath (paths.outFill);
        g.setColour (body.withAlpha (0.6f));
        g.strokePath (paths.outLine, juce::PathStrokeType (1.0f));
        g.setGradientFill (juce::ColourGradient (live.withAlpha (0.12f), 0.0f, top, live.withAlpha (0.7f), 0.0f, a.getBottom(), false));
        g.fillPath (paths.grFill);
        g.setColour (live);
        g.strokePath (paths.grLine, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    void History::steps (int n, std::vector<float>& level, std::vector<float>& change) const
    {
        level.assign ((size_t) n, -120.0f);
        change.assign ((size_t) n, 0.0f);
        if (reader.size() < 1) return;
        // steps are anchored to whole step numbers, so they move by one step instead of changing shape
        const double per = juce::jmax (1.0, seconds * reader.getFrameRate() / (double) n);
        const auto last = (int64_t) std::floor (scroll.getPosition() / per);
        for (int i = 0; i < n; ++i)
        {
            const double from = (double) (last - (n - 1 - i)) * per;
            for (auto f = (int64_t) std::ceil (from); f < (int64_t) std::ceil (from + per); ++f)
            {
                if (f < (int64_t) reader.begin() || f >= (int64_t) reader.end()) continue;
                const auto& x = reader.at ((uint32_t) f);
                level[(size_t) i] = juce::jmax (level[(size_t) i], x.outDb);
                change[(size_t) i] = LevelHistory::strongerGain (change[(size_t) i], x.grDb);
            }
        }
    }
}

} // namespace st
