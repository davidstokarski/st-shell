namespace st
{

//==============================================================================
class ToneCurve::Handle : public ParameterControl, public juce::DragAndDropTarget, private juce::Timer
{
public:
    Handle (ToneCurve& o, const Point& p, juce::UndoManager* um, int i)
        : ParameterControl (*p.param, um), owner (o), index (i), name (p.name)
    {
        setTooltip (p.tooltip);
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    }

    ~Handle() override { stopTimer(); endEdit(); }

    ToneCurve& owner;
    const int index;
    const juce::String name;
    bool hovering = false, dragging = false, depthHover = false, depthDragging = false, dropHover = false, dropHint = false;
    juce::Colour dropColour;
    Binding binding;
    ModulationDisplay mod;

    bool inUse() const noexcept { return hovering || dragging || depthDragging; }
    void reset() { resetToDefault(); }
    void enter (const juce::String& text) { setNormalisedAsGesture (param.getValueForText (text)); }

    void setBinding (Binding b)
    {
        binding = std::move (b);
        if (binding.display) startTimerHz (30);
        else { stopTimer(); mod = {}; owner.repaint(); }
    }

    /** The modulation range beside the ring (owner coordinates). */
    juce::Line<float> rangeLine() const
    {
        const float x = owner.getPointPosition (index).x + 8.5f;
        return { x, owner.yFor (*this, mod.lo), x, owner.yFor (*this, mod.hi) };
    }

    void valueChanged() override { owner.repaint(); }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool d = onRange (e.position);
        if (d != depthHover || ! hovering) { depthHover = d; hovering = true; owner.repaint(); }
    }
    void mouseEnter (const juce::MouseEvent& e) override { mouseMove (e); }
    void mouseExit (const juce::MouseEvent&) override { hovering = depthHover = false; owner.repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            showContextMenuFor (param, [safe = juce::Component::SafePointer<ToneCurve> (&owner), i = index] (juce::PopupMenu& m)
            {
                m.addItem ("Enter value...", [safe, i] { if (safe != nullptr) safe->showTextEntry (i); });
            }, [this] (juce::PopupMenu& m)
            {
                if (extendContextMenu) extendContextMenu (m);
                if (binding.addMenuItems) binding.addMenuItems (m);
            }, [this] { resetToDefault(); });
            return;
        }
        if (e.mods.isAltDown()) { resetToDefault(); return; }
        if (e.mods.isCommandDown())
        {
            if (Knob::doubleClickEntersValue()) resetToDefault();
            else owner.showTextEntry (index);
            return;
        }

        lastY = e.position.y;
        if (onRange (e.position))
        {
            depthDragging = true;
            if (binding.depthBegin) binding.depthBegin();
        }
        else
        {
            dragging = true;
            beginEdit();
        }
        owner.repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging && ! depthDragging) return;
        const float span = juce::jmax (20.0f, owner.yFor (*this, 0.0f) - owner.yFor (*this, 1.0f));
        const float d = (lastY - e.position.y) / (e.mods.isShiftDown() ? span * 6.0f : span);
        lastY = e.position.y;
        if (depthDragging)
        {
            if (binding.depthDrag) binding.depthDrag (d);
            timerCallback();
            return;
        }
        normValue = juce::jlimit (0.0f, 1.0f, normValue + d);
        setNormalisedDuringEdit (normValue);
        owner.repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging) endEdit();
        dragging = depthDragging = false;
        owner.repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || onRange (e.position)) return;
        if (Knob::doubleClickEntersValue()) owner.showTextEntry (index);
        else resetToDefault();
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const float d = std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : -w.deltaX;
        if (d == 0.0f) return;
        setNormalisedAsGesture (normValue + d * (e.mods.isShiftDown() ? 0.05f : 0.2f) * (w.isReversed ? -1.0f : 1.0f));
    }

    bool isInterestedInDragSource (const SourceDetails& d) override
    {
        int i = 0;
        juce::Colour c;
        return binding.dropped != nullptr && isEnabled() && Knob::parseModulationDrag (d.description, i, c);
    }
    void itemDragEnter (const SourceDetails& d) override
    {
        int i = 0;
        juce::Colour c;
        if (Knob::parseModulationDrag (d.description, i, c)) dropColour = c;
        dropHover = true;
        owner.repaint();
    }
    void itemDragExit (const SourceDetails&) override { dropHover = false; owner.repaint(); }
    void itemDropped (const SourceDetails& d) override
    {
        dropHover = false;
        owner.repaint();
        int i = 0;
        juce::Colour c;
        if (Knob::parseModulationDrag (d.description, i, c))
            if (auto fn = binding.dropped) fn (i);
    }

private:
    float lastY = 0.0f;

    bool onRange (juce::Point<float> local) const
    {
        if (! mod.active || binding.depthDrag == nullptr) return false;
        const auto p = owner.getLocalPoint (this, local);
        const auto l = rangeLine();
        return p.x > l.getStartX() - 3.5f && p.y > juce::jmin (l.getStartY(), l.getEndY()) - 5.0f && p.y < juce::jmax (l.getStartY(), l.getEndY()) + 5.0f;
    }

    void timerCallback() override
    {
        if (! binding.display) return;
        const auto m = binding.display (normValue);
        if (m.active != mod.active || std::abs (m.current - mod.current) > 0.002f || std::abs (m.lo - mod.lo) > 0.001f
            || std::abs (m.hi - mod.hi) > 0.001f || m.colour != mod.colour)
        {
            mod = m;
            owner.repaint();
        }
    }
};

//==============================================================================
ToneCurve::ToneCurve (std::vector<Point> points, juce::UndoManager* um, const juce::String& cap)
    : caption (cap), colour (Theme::get().accent)
{
    for (auto& p : points)
    {
        jassert (p.param != nullptr);
        handles.push_back (std::make_unique<Handle> (*this, p, um, (int) handles.size()));
        addAndMakeVisible (*handles.back());
    }
}

ToneCurve::~ToneCurve() = default;

ParameterControl& ToneCurve::getPoint (int i) const { return *handles[(size_t) i]; }

juce::Rectangle<float> ToneCurve::getPlot() const
{
    auto r = getLocalBounds().toFloat();
    if (caption.isNotEmpty()) r.removeFromBottom (captionHeight);
    return r;
}

float ToneCurve::yFor (const Handle& h, float n) const
{
    const auto plot = getPlot();
    const float zero = juce::jlimit (0.05f, 0.95f, const_cast<Handle&> (h).getParameter().getDefaultValue());
    const float travel = plot.getHeight() * 0.5f - 11.2f;
    const float d = n >= zero ? (n - zero) / (1.0f - zero) : (n - zero) / zero;
    return plot.getCentreY() - juce::jlimit (-1.0f, 1.0f, d) * travel;
}

juce::Point<float> ToneCurve::getPointPosition (int i) const
{
    const auto plot = getPlot();
    const auto& h = *handles[(size_t) i];
    return { plot.getX() + plot.getWidth() * ((float) i + 0.5f) / (float) handles.size(), yFor (h, h.getNormalised()) };
}

void ToneCurve::resized()
{
    const auto plot = getPlot();
    const float w = plot.getWidth() / (float) juce::jmax ((size_t) 1, handles.size());
    for (size_t i = 0; i < handles.size(); ++i)
        handles[i]->setBounds (juce::Rectangle<float>::leftTopRightBottom (plot.getX() + w * (float) i, plot.getY(), plot.getX() + w * (float) (i + 1), plot.getBottom()).toNearestInt());
}

juce::Path ToneCurve::makeCurve (float amount) const
{
    const auto plot = getPlot();
    const int n = getNumPoints();
    std::vector<juce::Point<float>> p;
    for (int i = 0; i < n; ++i)
    {
        auto q = getPointPosition (i);
        q.y = plot.getCentreY() + (q.y - plot.getCentreY()) * amount;
        p.push_back (q);
    }

    // monotone cubic (Fritsch-Carlson, harmonic slopes, flat at the ends)
    std::vector<float> m ((size_t) n, 0.0f);
    for (int i = 1; i < n - 1; ++i)
    {
        const auto a = p[(size_t) i - 1], b = p[(size_t) i], c = p[(size_t) i + 1];
        const float s0 = (b.y - a.y) / (b.x - a.x), s1 = (c.y - b.y) / (c.x - b.x);
        m[(size_t) i] = s0 * s1 <= 0.0f ? 0.0f : 2.0f * s0 * s1 / (s0 + s1);
    }

    juce::Path path;
    const float step = plot.getWidth() / (float) n, over = step * 0.424f;
    path.startNewSubPath (p.front().x - over, p.front().y);
    path.lineTo (p.front());
    for (int i = 1; i < n; ++i)
    {
        const auto a = p[(size_t) i - 1], b = p[(size_t) i];
        const float h = (b.x - a.x) / 3.0f;
        path.cubicTo (a.x + h, a.y + m[(size_t) i - 1] * h, b.x - h, b.y - m[(size_t) i] * h, b.x, b.y);
    }
    path.lineTo (p.back().x + over, p.back().y);
    return path;
}

void ToneCurve::paint (juce::Graphics& g)
{
    if (handles.empty()) return;
    const auto& t = Theme::get();
    const auto plot = getPlot();
    const float zero = plot.getCentreY();
    const auto col = isEnabled() ? colour : t.textFaint;
    auto circle = [] (juce::Point<float> c, float r) { return juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (c); };

    // guides, with the drop hint of each column
    for (auto& h : handles)
    {
        const float x = getPointPosition (h->index).x;
        if (h->dropHint || h->dropHover)
        {
            g.setColour ((h->dropColour.isTransparent() ? t.modulation : h->dropColour).withAlpha (h->dropHover ? 0.34f : 0.11f));
            g.fillRoundedRectangle (h->getBounds().toFloat().reduced (1.5f, 3.0f), 6.0f);
        }
        g.setColour (juce::Colours::white.withAlpha (h->inUse() ? 0.2f : 0.1f));
        g.fillRect (juce::Rectangle<float> (0.8f, plot.getHeight() - 10.0f).withCentre ({ x, zero }));
    }

    const auto line = makeCurve (1.0f);
    const auto lb = line.getBounds();
    paint::fadedLine (g, { lb.getX(), zero }, { lb.getRight(), zero }, juce::Colours::white.withAlpha (0.12f), 0.8f);

    auto fill = line;
    fill.lineTo (lb.getRight(), zero);
    fill.lineTo (lb.getX(), zero);
    fill.closeSubPath();
    g.setColour (col.withAlpha (0.13f));
    g.fillPath (fill);

    g.setColour (col.withAlpha (0.2f));
    for (int k = 1; k < 4; ++k)
        g.strokePath (makeCurve ((float) k * 0.25f), juce::PathStrokeType (0.8f));
    g.setColour (col);
    g.strokePath (line, juce::PathStrokeType (1.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const Handle* used = nullptr;
    const Handle* dropped = nullptr;
    for (auto& h : handles)
    {
        const auto c = getPointPosition (h->index);
        const bool hot = isEnabled() && h->inUse() && ! h->depthHover && ! h->depthDragging;
        if (h->inUse() && (used == nullptr || h->dragging || h->depthDragging)) used = h.get();
        if (h->dropHover) dropped = h.get();

        if (h->mod.active)
        {
            const auto mc = h->mod.colour.isTransparent() ? t.modulation : h->mod.colour;
            const auto r = h->rangeLine();
            juce::Path track, span;
            track.startNewSubPath (r.getStartX(), yFor (*h, 0.0f)); track.lineTo (r.getStartX(), yFor (*h, 1.0f));
            span.startNewSubPath (r.getStart()); span.lineTo (r.getEnd().translated (0.0f, 0.01f));
            const bool on = h->depthHover || h->depthDragging;
            g.setColour (juce::Colours::white.withAlpha (on ? 0.14f : 0.06f));
            g.strokePath (track, juce::PathStrokeType (1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (on) { g.setColour (mc.withAlpha (0.28f)); g.strokePath (span, juce::PathStrokeType (4.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)); }
            g.setColour (mc);
            g.strokePath (span, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (t.silkMark);
            g.fillEllipse (circle ({ r.getStartX(), yFor (*h, h->mod.current) }, 2.2f));
        }

        g.setColour (t.silkFace);
        g.fillEllipse (circle (c, hot ? 6.2f : 5.3f));
        if (hot) { g.setColour (col.withAlpha (h->dragging ? 0.5f : 0.3f)); g.fillEllipse (circle (c, 4.6f)); }
        g.setColour (col.interpolatedWith (juce::Colours::white, hot ? 0.55f : 0.25f));
        g.drawEllipse (circle (c, hot ? 4.6f : 3.85f), 1.6f);
    }

    if (caption.isEmpty()) return;
    const auto area = getLocalBounds().toFloat().removeFromBottom (captionHeight);
    g.setFont (fonts::caption (11.6f));
    if (dropped != nullptr)
    {
        g.setColour (dropped->dropColour.isTransparent() ? t.modulation : dropped->dropColour);
        g.drawText ("Modulate " + dropped->name, area, juce::Justification::centred, false);
    }
    else if (used != nullptr && (used->depthHover || used->depthDragging))
    {
        g.setColour (used->mod.colour.isTransparent() ? t.modulation : used->mod.colour);
        g.drawText (used->name + " depth " + juce::String (juce::roundToInt ((used->mod.hi - used->mod.lo) * 100.0f)) + "%", area, juce::Justification::centred, false);
    }
    else if (used != nullptr)
    {
        g.setColour (t.text);
        g.drawText (used->name + " " + const_cast<Handle*> (used)->getParameter().getCurrentValueAsText(), area, juce::Justification::centred, false);
    }
    else
    {
        g.setColour (isEnabled() ? t.silkInk : t.textFaint);
        g.drawText (fonts::captionText (caption), area, juce::Justification::centred, false);
    }
}

void ToneCurve::showTextEntry (int i)
{
    if (! juce::isPositiveAndBelow (i, getNumPoints())) return;
    textEntry = std::make_unique<juce::TextEditor>();
    auto& ed = *textEntry;
    addAndMakeVisible (ed);
    const int h = juce::roundToInt (captionHeight);
    ed.setBounds (getLocalBounds().removeFromBottom (h).withSizeKeepingCentre (juce::jmin (getWidth(), 64), h));
    ed.setJustification (juce::Justification::centred);
    ed.setFont (fonts::semibold (12.0f));
    ed.setText (handles[(size_t) i]->getParameter().getCurrentValueAsText(), false);
    ed.selectAll();
    ed.setSelectAllWhenFocused (true);

    auto finish = [this, i] (bool apply)
    {
        if (textEntry == nullptr) return;
        if (apply) handles[(size_t) i]->enter (textEntry->getText());
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ToneCurve> (this)]
        {
            if (safe != nullptr) { safe->textEntry.reset(); safe->repaint(); }
        });
    };
    ed.onReturnKey = [finish] { finish (true); };
    ed.onEscapeKey = [finish] { finish (false); };
    ed.onFocusLost = [finish] { finish (true); };
    ed.grabKeyboardFocus();
}

//==============================================================================
juce::RangedAudioParameter* ToneCurve::getModulationZoneParameter (int i) const { return &handles[(size_t) i]->getParameter(); }
void ToneCurve::setModulationZoneBinding (int i, Binding b) { handles[(size_t) i]->setBinding (std::move (b)); }

void ToneCurve::setModulationZoneHint (int i, bool show, juce::Colour c)
{
    auto& h = *handles[(size_t) i];
    if (show == h.dropHint && (! show || c == h.dropColour)) return;
    h.dropHint = show;
    if (show) h.dropColour = c;
    repaint();
}

juce::Point<float> ToneCurve::getModulationZoneAnchor (int i) const
{
    return { getPointPosition (i).x, getPlot().getBottom() - 2.0f };
}

juce::Rectangle<float> ToneCurve::getModulationZoneBounds (int i) const { return handles[(size_t) i]->getBounds().toFloat(); }

} // namespace st
