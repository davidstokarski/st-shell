namespace st
{

//==============================================================================
/** Small chrome button for the window header (paints its own glyph). */
class MultiView::HeaderButton : public juce::Button
{
public:
    enum class Glyph { dots, sidebar, close, clear, pin };
    HeaderButton (Glyph g, const juce::String& tip) : juce::Button (tip), glyph (g) { setTooltip (tip); setMouseCursor (juce::MouseCursor::PointingHandCursor); }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto& t = st::Theme::get();
        auto r = getLocalBounds().toFloat().withSizeKeepingCentre (14.0f, 14.0f);
        const auto col = getToggleState() ? t.curve : (over || down ? t.text : t.textDim);
        g.setColour (col);
        switch (glyph)
        {
            case Glyph::dots:
                for (int i = -1; i <= 1; ++i) g.fillEllipse (juce::Rectangle<float> (3.0f, 3.0f).withCentre (r.getCentre().translated (0.0f, 5.0f * (float) i)));
                break;
            case Glyph::sidebar:
                g.drawRoundedRectangle (r.reduced (0.5f, 1.5f), 2.0f, 1.3f);
                g.fillRect (r.reduced (0.5f, 1.5f).removeFromRight (5.0f));
                break;
            case Glyph::close:
                st::icons::draw (g, st::icons::Icon::close, r.expanded (2.0f), col, 1.5f);
                break;
            case Glyph::clear:
                st::icons::draw (g, st::icons::Icon::close, r.reduced (0.5f), col, 1.5f);
                break;
            case Glyph::pin:
            {
                // a push pin, tilted
                juce::Path p;
                p.addRoundedRectangle (-2.5f, -6.0f, 5.0f, 6.0f, 1.0f);
                p.startNewSubPath (-4.5f, 0.0f); p.lineTo (4.5f, 0.0f);
                p.startNewSubPath (0.0f, 0.0f); p.lineTo (0.0f, 6.0f);
                p.applyTransform (juce::AffineTransform::rotation (0.6f).translated (r.getCentre()));
                g.strokePath (p, juce::PathStrokeType (1.2f));
                break;
            }
        }
    }

private:
    Glyph glyph;
};

//==============================================================================
/** A card of another ST plug-in (another binary): rendered by its owner into pixels, mouse forwarded. */
class MultiView::RemoteView : public juce::Component, private juce::Timer
{
public:
    explicit RemoteView (const InstanceRegistry::Info& info) : uid (info.uid), api (info.api)
    {
        if (api != nullptr && api->createView != nullptr) view = api->createView (info.ctx);
        startTimerHz (30);
    }
    ~RemoteView() override
    {
        stopTimer();
        if (usable()) api->destroyView (view);
    }
    bool isValid() const noexcept { return view != 0; }
    void kill() noexcept { dead = true; stopTimer(); }
    /** The open card moves at 60 fps, the others at 30. */
    void setLively (bool b) { if (! dead) startTimerHz (b ? 60 : 30); }
    int preferredWidth (int h) const { return usable() ? api->preferredWidth (view, h) : h * 2; }

    void resized() override
    {
        if (usable()) api->setViewSize (view, getWidth(), getHeight());
        renderNow();
    }
    void paint (juce::Graphics& g) override
    {
        if (image.isValid()) g.drawImage (image, getLocalBounds().toFloat());
    }

    void mouseMove (const juce::MouseEvent& e) override        { send (shared::mouseMove, e); }
    void mouseEnter (const juce::MouseEvent& e) override       { send (shared::mouseMove, e); }
    void mouseExit (const juce::MouseEvent& e) override        { send (shared::mouseExit, e); }
    void mouseDown (const juce::MouseEvent& e) override        { send (shared::mouseDown, e); }
    void mouseDrag (const juce::MouseEvent& e) override        { send (shared::mouseDrag, e); }
    void mouseUp (const juce::MouseEvent& e) override          { send (shared::mouseUp, e); pointer.end (e); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { send (shared::mouseDoubleClick, e); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        // the module didn't use it (no band under the mouse...): scroll the list
        const float turned = w.isReversed ? -1.0f : 1.0f;
        if (send (shared::mouseWheel, e, w.deltaX * turned, w.deltaY * turned, (w.isSmooth ? shared::modSmooth : 0u) | (w.isInertial ? shared::modInertial : 0u)) == 0)
            juce::Component::mouseWheelMove (e, w);
    }

private:
    uint64_t uid;
    const shared::InstanceApi* api;
    uint64_t view = 0;
    bool dead = false;
    juce::Image image;
    HeldPointer pointer;

    bool usable() const { return ! dead && view != 0 && api != nullptr && InstanceRegistry::get().isAlive (uid); }

    static uint32_t modsOf (const juce::ModifierKeys& m)
    {
        uint32_t r = 0;
        if (m.isShiftDown())   r |= shared::modShift;
        if (m.isCtrlDown())    r |= shared::modCtrl;
        if (m.isAltDown())     r |= shared::modAlt;
        if (m.isCommandDown()) r |= shared::modCmd;
        if (m.isLeftButtonDown())  r |= shared::modLeft;
        if (m.isRightButtonDown()) r |= shared::modRight;
        return r;
    }

    int send (int type, const juce::MouseEvent& e, float wx = 0.0f, float wy = 0.0f, uint32_t wheelBits = 0)
    {
        if (! usable()) return 0;
        const int r = api->mouse (view, type, e.position.x, e.position.y, modsOf (e.mods) | wheelBits, wx, wy, e.getNumberOfClicks());
        if (r == shared::kHoldPointer) pointer.begin (*this, e);
        renderNow();
        return r;
    }

    float renderScale() const
    {
        float s = juce::Component::getApproximateScaleFactorForComponent (const_cast<RemoteView*> (this));
        if (auto* peer = getPeer()) s *= (float) peer->getPlatformScaleFactor();
        else s *= 2.0f;
        return juce::jlimit (1.0f, 4.0f, s);
    }

    bool inView() const
    {
        if (! isVisible()) return false;
        if (auto* vp = findParentComponentOfClass<juce::Viewport>())
            if (auto* viewed = vp->getViewedComponent())
                return viewed->getLocalArea (this, getLocalBounds()).intersects (vp->getViewArea());
        return true;
    }

    void renderNow()
    {
        if (! usable() || getWidth() <= 0 || getHeight() <= 0) return;
        const float scale = renderScale();
        const int pw = juce::roundToInt ((float) getWidth() * scale), ph = juce::roundToInt ((float) getHeight() * scale);
        if (! image.isValid() || image.getWidth() != pw || image.getHeight() != ph)
            image = juce::Image (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
        {
            juce::Image::BitmapData bd (image, juce::Image::BitmapData::writeOnly);
            api->render (view, reinterpret_cast<uint32_t*> (bd.data), pw, ph, bd.lineStride, scale);
        }
        repaint();
    }

    void timerCallback() override { if (inView()) renderNow(); }
};

//==============================================================================
/** Header: every card small, or as large as there is room. */
class MultiView::SizeSwitch : public juce::Component, public juce::SettableTooltipClient
{
public:
    std::function<void (bool small)> onChange;
    bool small = false;
    SizeSwitch() { setTooltip ("Auto: cards as large as the track has room for. Small: more tracks at once."); setMouseCursor (juce::MouseCursor::PointingHandCursor); setTitle ("Card size"); }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto r = getLocalBounds().toFloat();
        g.setColour (t.silkWell);
        g.fillRoundedRectangle (r, 9.0f);
        const auto half = r.reduced (2.0f);
        g.setColour (t.silkCap.brighter (0.05f));
        g.fillRoundedRectangle (half.withWidth (half.getWidth() * 0.5f).translated (half.getWidth() * 0.5f * lit.current, 0.0f), 7.0f);
        g.setFont (fonts::semibold (12.0f));
        for (int i = 0; i < 2; ++i)
        {
            g.setColour ((i == 1) == small ? juce::Colours::white : t.textDim);
            g.drawText (i == 0 ? "Auto" : "Small", half.withWidth (half.getWidth() * 0.5f).translated (half.getWidth() * 0.5f * (float) i, 0.0f), juce::Justification::centred, false);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const bool next = e.position.x > (float) getWidth() * 0.5f;
        if (next != small && onChange) onChange (next);
    }
    void set (bool s) { small = s; lit.setTarget (s ? 1.0f : 0.0f); repaint(); }
    void tick (double dt) { if (lit.tick (dt, 18.0f)) repaint(); }

private:
    Animated lit;
};

//==============================================================================
/** One plug-in instance on its track. Draws the card around the plug-in's own picture: face, name, power button, outline, and
    the narrow tab it folds to while another card of the row is open. */
class MultiView::Module : public juce::Component
{
public:
    Module (MultiView& o, const InstanceRegistry::Info& i) : info (i), owner (o)
    {
        if (info.local != nullptr) content = info.local->createStripView();
        else
        {
            auto rv = std::make_unique<RemoteView> (info);
            if (rv->isValid()) { remote = rv.get(); content = std::move (rv); }
        }
        if (content != nullptr) addAndMakeVisible (*content);
        power.onClick = [this] { InstanceRegistry::get().setBypass (info, bypass != 1); refreshCard(); };
        addChildComponent (power);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        refreshCard();
        if (content != nullptr)
        {
            const float w = (float) (info.local != nullptr ? info.local->getStripWidth (CardView::normalHeight)
                                                           : remote->preferredWidth (CardView::normalHeight));
            weight = supported() ? juce::jlimit (0.7f, 1.5f, w / 250.0f) : 1.1f;
        }
    }

    InstanceRegistry::Info info;
    InstanceRegistry::Card card;
    juce::String label;                       // "EQ", or "EQ 2" when the track has several
    float weight = 1.0f, openness = 0.0f, openFrom = 0.0f;
    bool isOwn = false;
    int bypass = -1;

    bool supported() const noexcept { return shared::supportsCards (info.api); }
    bool hasContent() const noexcept { return content != nullptr; }
    juce::Component* getContent() const noexcept { return content.get(); }
    void kill() { if (remote != nullptr) remote->kill(); dead = true; }

    void refreshCard()
    {
        if (dead) return;
        auto& registry = InstanceRegistry::get();
        const auto next = registry.getCard (info);
        const int b = registry.getBypass (info);
        if (next.glyph != card.glyph || glyph.isEmpty())
        {
            glyph = juce::Drawable::parseSVGPath (next.glyph);
            if (glyph.isEmpty()) glyph.addRoundedRectangle (3.0f, 3.0f, 12.0f, 12.0f, 3.0f);
        }
        if (next == card && b == bypass) return;
        card = next;
        bypass = b;
        power.on = bypass != 1;
        power.setTitle ((bypass == 1 ? "Turn on ST " : "Bypass ST ") + card.name);
        power.setTooltip (bypass == 1 ? "Turn on" : "Bypass");
        updateContent();
        repaint();
    }

    bool matches (const juce::String& q) const { return (info.kind + " " + card.name + " " + label + " " + card.words).toLowerCase().contains (q); }

    /** The card is about to open or close: what it shows now stays as a picture that fades while the live one is laid out anew. */
    void turn (bool toOpen, bool animate)
    {
        if (toOpen == laidOpen) return;
        still = {};
        if (animate && content != nullptr && content->isVisible() && content->getWidth() > 0)
        {
            still = content->createComponentSnapshot (content->getLocalBounds(), true, 2.0f);
            stillArea = content->getBounds().toFloat();
        }
        laidOpen = toOpen;
        if (remote != nullptr) remote->setLively (toOpen);
    }

    struct Place { juce::Rectangle<int> closed, open; bool small = false, inView = true; float rowOpen = 0.0f; };
    void setPlace (const Place& p)
    {
        const bool changed = place.small != p.small || place.closed.getWidth() != p.closed.getWidth() || std::abs (place.rowOpen - p.rowOpen) > 0.0f;
        place = p;
        updateContent();
        if (changed) repaint();
    }

    void setDim (bool d) { dim.setTarget (d ? 0.28f : 1.0f); }
    void tick (double dt)
    {
        if (dim.tick (dt, 16.0f)) setAlpha (dim.current);
        const bool over = openness < 0.5f && isMouseOver (true);
        hover.setTarget (over ? 1.0f : 0.0f);
        if (hover.tick (dt, 16.0f)) repaint();
        const float g = info.local != nullptr && ! dead && owner.options.glowFor ? owner.options.glowFor (*info.local) : 0.0f;
        if (std::abs (g - glow) > 0.01f) { glow = g; repaint(); }
    }

    void resized() override { power.setBounds (getWidth() - 31, openness > 0.4f ? 5 : 2, 28, 28); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || ! getLocalBounds().contains (e.getPosition()) || e.getDistanceFromDragStart() > 6) return;
        if (e.eventComponent == this && openness < 0.5f) owner.openCard (info.uid);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        g.setGradientFill (juce::ColourGradient (t.bg1.interpolatedWith (t.displayTop, 0.75f), 0.0f, 0.0f, t.bg1, 0.0f, (float) getHeight(), false));
        g.fillRect (getLocalBounds());
        if (still.isValid())
        {
            g.setOpacity (stillAlpha() * (bypass == 1 ? 0.4f : 1.0f));
            g.drawImage (still, stillArea);
        }
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const auto f = getLocalBounds().toFloat();
        const auto ink = bypass == 1 ? t.textFaint : t.silkMark;

        const float named = juce::jmax (closedAlpha(), openAlpha());
        if (named > 0.01f)
        {
            // on top of the picture: the name stands on a soft shadow of its own
            const bool tight = f.getWidth() < 56.0f;
            const auto font = fonts::semibold (12.0f);
            const float x = 30.0f, w = tight ? 0.0f : juce::jmin (fonts::stringWidth (font, label) + 1.0f, f.getWidth() - x - 6.0f);
            for (int i = 3; i > 0; --i)
            {
                g.setColour (t.bg1.withAlpha (0.24f * named));
                g.fillRoundedRectangle (juce::Rectangle<float> (7.0f, 6.0f, 25.0f + w, 18.0f).expanded ((float) i * 1.5f), 8.0f);
            }
            card::glyph (g, glyph, { tight ? 0.5f * (f.getWidth() - 16.0f) : 9.0f, 7.0f, 16.0f, 16.0f }, ink.withMultipliedAlpha (named));
            g.setFont (font);
            g.setColour (ink.withMultipliedAlpha (named));
            if (! tight) g.drawText (label, juce::Rectangle<float> (x, 6.0f, w + 3.0f, 18.0f), juce::Justification::centredLeft, true);
        }
        if (const float tab = tabAlpha(); tab > 0.01f)
        {
            const float cx = juce::jmin (0.5f * f.getWidth(), 17.0f);
            card::glyph (g, glyph, juce::Rectangle<float> (1.0f, 1.0f).withCentre ({ cx, 18.0f }).expanded (0.5f * juce::jmin (15.0f, f.getWidth() - 5.0f)), ink.withMultipliedAlpha (tab));
            const juce::Graphics::ScopedSaveState state (g);
            if (f.getWidth() < 22.0f) g.reduceClipRegion (juce::Rectangle<int>());     // room for the glyph only
            g.addTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::halfPi).translated (cx, 35.0f));
            g.setFont (fonts::semibold (12.0f));
            g.setColour ((bypass == 1 ? t.textFaint : t.silkInk).withMultipliedAlpha (tab));
            g.drawText (label, juce::Rectangle<float> (0.0f, -9.0f, 100.0f, 18.0f), juce::Justification::centredLeft, false);
        }

        // round corners: what is behind the card is the plain ground
        juce::Path corners;
        corners.addRectangle (f);
        corners.addRoundedRectangle (f, radius);
        corners.setUsingNonZeroWinding (false);
        g.setColour (t.bg0);
        g.fillPath (corners);

        const auto edge = isOwn ? t.curve.withAlpha (0.55f) : juce::Colours::white.withAlpha (0.09f + 0.13f * juce::jmax (hover.current, openness));
        g.setColour (glow > 0.02f ? edge.interpolatedWith (t.danger, 0.4f + 0.6f * glow) : edge);
        g.drawRoundedRectangle (f.reduced (0.5f), radius - 0.5f, glow > 0.02f ? 1.6f : 1.0f);
    }

    static constexpr float radius = 12.0f;

private:
    struct Power : juce::Button
    {
        Power() : juce::Button ("Power") { setMouseCursor (juce::MouseCursor::PointingHandCursor); setWantsKeyboardFocus (false); }
        bool on = true;
        void paintButton (juce::Graphics& g, bool over, bool) override
        {
            const auto& t = Theme::get();
            icons::draw (g, icons::Icon::power, getLocalBounds().toFloat().withSizeKeepingCentre (15.0f, 15.0f),
                         (on ? t.silkMark : t.textFaint).withMultipliedAlpha (over ? 1.0f : 0.75f), 1.6f);
        }
    };

    MultiView& owner;
    std::unique_ptr<juce::Component> content;
    RemoteView* remote = nullptr;
    juce::Path glyph;
    Power power;
    Place place;
    juce::Image still;
    juce::Rectangle<float> stillArea;
    bool laidOpen = false, dead = false;
    Animated hover, dim { 1.0f, 1.0f };
    float glow = 0.0f;

    // the closed picture is gone when the row is half open, the open one comes a moment later
    float closedAlpha() const { return juce::jlimit (0.0f, 1.0f, 1.0f - 2.0f * place.rowOpen); }
    float openAlpha() const   { return juce::jlimit (0.0f, 1.0f, (openness - 0.2f) / 0.7f); }
    float tabAlpha() const    { return juce::jlimit (0.0f, 1.0f, (place.rowOpen - openness - 0.4f) / 0.6f); }
    float stillAlpha() const  { return laidOpen ? closedAlpha() : openAlpha(); }

    void updateContent()
    {
        if (still.isValid() && stillAlpha() < 0.004f) still = {};
        const float alpha = laidOpen ? openAlpha() : closedAlpha();
        if (content != nullptr)
        {
            auto r = (laidOpen ? place.open : place.closed).withPosition (0, 0);
            if (! supported() && ! r.isEmpty())
            {
                // an older ST plug-in: its module as it is, below the name, as much of it as fits
                r = r.withTrimmedTop (24);
                r.setWidth (juce::jmax (r.getWidth(), remote != nullptr ? remote->preferredWidth (r.getHeight()) : r.getWidth()));
            }
            const bool seen = alpha > 0.004f && place.inView && ! r.isEmpty();
            if (seen) content->setBounds (r);
            content->setVisible (seen);
            content->setAlpha (alpha * (bypass == 1 ? 0.4f : 1.0f));
            content->setInterceptsMouseClicks (laidOpen, laidOpen);
        }
        // small cards and tabs have no room for a button: open them
        const bool button = bypass >= 0 && place.inView && (laidOpen ? openAlpha() > 0.5f : ! place.small && closedAlpha() > 0.9f);
        power.setVisible (button);
        resized();
    }
};

//==============================================================================
/** A track: its colour, name and pin on the left, its plug-ins' cards on a thread that runs through them. */
class MultiView::Row : public juce::Component
{
public:
    Row (MultiView& o, const juce::String& k) : key (k), owner (o), pin (HeaderButton::Glyph::pin, "Pin this track to the top")
    {
        pin.onClick = [this] { owner.togglePin (key); };
        pin.setWantsKeyboardFocus (false);
        addChildComponent (pin);
    }

    juce::String key, label;
    juce::Colour colour;
    bool isOwn = false, shown = true, matched = false;
    std::vector<Module*> mods;
    float y = 0.0f, h = 0.0f, listY = 0.0f;   // in the content / in the track list

    float openness() const
    {
        float sum = 0.0f;
        for (auto* m : mods) sum += m->openness;
        return juce::jmin (1.0f, sum);
    }

    void setModules (std::vector<Module*> m)
    {
        for (auto* old : mods) if (std::find (m.begin(), m.end(), old) == m.end()) removeChildComponent (old);
        mods = std::move (m);
        std::map<juce::String, int> count, next;
        for (auto* x : mods) ++count[x->card.name];
        for (auto* x : mods)
        {
            x->label = count[x->card.name] > 1 ? x->card.name + " " + juce::String (++next[x->card.name]) : x->card.name;
            addAndMakeVisible (*x);
        }
    }

    /** x and width of every closed card in a lane this wide, and whether they are small. */
    bool lane (float width, bool small, std::vector<juce::Range<float>>& out) const
    {
        const auto n = (float) mods.size();
        const float room = width - gap * (n - 1.0f), average = room / n;
        small = small || average < 150.0f;
        float sum = 0.0f, x = 0.0f;
        for (auto* m : mods) sum += m->weight;
        out.clear();
        for (auto* m : mods)
        {
            const float w = small ? juce::jmin (average, owner.smallCards ? 112.0f : 150.0f)
                                  : juce::jmin (room * m->weight / sum, mods.size() == 1 ? 285.0f * m->weight : 460.0f);
            out.push_back ({ x, x + w });
            x += w + gap;
        }
        return small;
    }
    /** The same while card `k` is open: it takes the lane, the others fold to narrow tabs. */
    void laneOpen (float width, size_t k, std::vector<juce::Range<float>>& out) const
    {
        const float others = (float) mods.size() - 1.0f;
        const float tab = others > 0.0f ? juce::jlimit (12.0f, 34.0f, (width - 400.0f) / others - gap) : 0.0f;
        float x = 0.0f;
        out.clear();
        for (size_t i = 0; i < mods.size(); ++i)
        {
            const float w = i == k ? juce::jmin (width - others * (tab + gap), 980.0f) : tab;
            out.push_back ({ x, x + w });
            x += w + gap;
        }
    }

    void place (bool inView)
    {
        if (mods.empty()) return;
        const float x0 = (float) owner.namesWidth(), width = owner.laneWidth(), taken = openness();
        const int closedH = owner.smallCards ? CardView::smallHeight : CardView::normalHeight;
        std::vector<juce::Range<float>> closed, one;
        const bool small = lane (width, owner.smallCards, closed);
        std::vector<float> x (mods.size()), w (mods.size()), openW (mods.size());
        float raw = 0.0f;
        for (auto* m : mods) raw += m->openness;
        const float rest = juce::jmax (0.0f, 1.0f - raw), total = rest + raw;
        for (size_t i = 0; i < mods.size(); ++i) { x[i] = closed[i].getStart() * rest; w[i] = closed[i].getLength() * rest; }
        for (size_t k = 0; k < mods.size(); ++k)
        {
            laneOpen (width, k, one);
            openW[k] = one[k].getLength();
            if (mods[k]->openness <= 0.0f) continue;
            for (size_t i = 0; i < mods.size(); ++i) { x[i] += one[i].getStart() * mods[k]->openness; w[i] += one[i].getLength() * mods[k]->openness; }
        }
        for (size_t i = 0; i < mods.size(); ++i)
        {
            const float a = x0 + x[i] / total, b = a + w[i] / total;
            const auto left = juce::roundToInt (a);
            mods[i]->setBounds (left, 0, juce::jmax (1, juce::roundToInt (b) - left), getHeight());
            mods[i]->setPlace ({ { juce::roundToInt (closed[i].getLength()), closedH }, { juce::roundToInt (openW[i]), CardView::openHeight }, small, inView, taken });
        }
        pin.setBounds (30, getHeight() / 2 + (getHeight() < 70 ? 5 : 9), 20, 20);
    }

    void tick (double dt)
    {
        const bool isPinned = owner.pinned.contains (key), over = isMouseOver (true);
        pin.setToggleState (isPinned, juce::dontSendNotification);
        pin.setTooltip (isPinned ? "Unpin this track" : "Pin this track to the top");
        pinShown.setTarget (isPinned ? 0.9f : over ? 0.7f : 0.0f);
        pinShown.tick (dt, 16.0f);
        pin.setVisible (pinShown.current > 0.01f);
        pin.setAlpha (pinShown.current);
        for (auto* m : mods) m->tick (dt);
    }

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        const float cy = 0.5f * (float) getHeight(), x0 = (float) owner.namesWidth();
        {
            const juce::Graphics::ScopedSaveState state (g);
            for (auto* m : mods) g.excludeClipRegion (m->getBounds());     // (dimmed cards let it through)
            paint::fadedLine (g, { x0 - 4.0f, cy }, { (float) getWidth(), cy }, juce::Colours::white.withAlpha (0.2f), 1.0f, 0.3f);
        }
        g.setColour (colour);
        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ 20.0f, cy }));
        g.setFont (fonts::semibold (12.5f));
        g.setColour (isOwn ? juce::Colours::white : t.silkMark.withAlpha (0.92f));
        g.drawFittedText (label, juce::Rectangle<float> (31.0f, cy - 9.0f, x0 - 39.0f, 18.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
    }

    static constexpr float gap = 6.0f;

private:
    MultiView& owner;
    HeaderButton pin;
    Animated pinShown;
};

//==============================================================================
/** Track list on the right. It scrolls in step with the rows, and the bar lies over what is on screen (see listAt). */
class MultiView::Sidebar : public juce::Component
{
public:
    explicit Sidebar (MultiView& w) : owner (w) { setMouseCursor (juce::MouseCursor::PointingHandCursor); setTitle ("Track list"); }
    static constexpr float lineH = 24.0f, top = 8.0f, headH = 20.0f;

    void paint (juce::Graphics& g) override
    {
        const auto& t = Theme::get();
        g.fillAll (t.bg0.interpolatedWith (t.bg1, 0.45f));
        paint::fadedLine (g, { 0.5f, 0.0f }, { 0.5f, (float) getHeight() }, juce::Colours::white.withAlpha (0.07f), 1.0f, 0.1f);
        const float shift = -owner.getListScroll(), from = owner.getScroll(), to = from + (float) owner.viewport.getHeight();
        const auto q = owner.query();

        auto head = [&] (const char* s, float y)
        {
            g.setFont (fonts::semibold (11.0f));
            g.setColour (t.textDim);
            g.drawText (s, juce::Rectangle<float> (14.0f, y + shift, (float) getWidth() - 20.0f, headH), juce::Justification::centredLeft, false);
        };
        bool pins = false, first = true;
        for (auto& r : owner.rows)
        {
            if (! r->shown) continue;
            const bool isPinned = owner.pinned.contains (r->key);
            if (isPinned && first) { head ("Pinned", r->listY - headH); pins = true; }
            if (! isPinned && pins) { head ("Tracks", r->listY - headH); pins = false; }
            first = false;

            const auto line = juce::Rectangle<float> (0.0f, r->listY + shift, (float) getWidth(), lineH);
            if (! line.intersects (getLocalBounds().toFloat())) continue;
            const float seen = r->h > 0.0f ? juce::jlimit (0.0f, 1.0f, (juce::jmin (r->y + r->h, to) - juce::jmax (r->y, from)) / r->h) : 0.0f;
            g.setColour (r->colour);
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ 17.5f, line.getCentreY() }));
            const auto ink = t.textFaint.interpolatedWith (juce::Colours::white, juce::jmax (seen, r.get() == hover ? 0.7f : 0.0f));
            const auto font = r->isOwn ? fonts::semibold (12.0f) : fonts::medium (12.0f);
            const auto area = line.withTrimmedLeft (29.0f).withTrimmedRight (30.0f);
            juce::AttributedString text;
            text.setJustification (juce::Justification::centredLeft);
            text.setWordWrap (juce::AttributedString::none);
            const int hit = q.isEmpty() ? -1 : r->label.toLowerCase().indexOf (q);
            if (hit < 0) text.append (r->label, font, ink);
            else
            {
                const auto lit = t.warning.interpolatedWith (juce::Colours::white, 0.35f);
                text.append (r->label.substring (0, hit), font, ink);
                text.append (r->label.substring (hit, hit + q.length()), fonts::bold (12.0f), lit);
                text.append (r->label.substring (hit + q.length()), font, ink);
            }
            {
                const juce::Graphics::ScopedSaveState state (g);
                g.reduceClipRegion (area.getSmallestIntegerContainer());
                text.draw (g, area.withWidth (400.0f));
            }
            g.setFont (fonts::medium (11.0f));
            g.setColour (t.textFaint);
            g.drawText (juce::String (r->mods.size()), line.withTrimmedRight (14.0f), juce::Justification::centredRight, false);
        }

        if (owner.numShown > 0)
        {
            const auto bar = barArea();
            const float lit = dragging ? 1.6f : 1.0f;
            g.setColour (juce::Colours::white.withAlpha (0.075f * lit));
            g.fillRoundedRectangle (bar, 11.0f);
            g.setColour (juce::Colours::white.withAlpha (0.2f * lit));
            g.drawRoundedRectangle (bar.reduced (0.5f), 10.5f, 1.0f);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override { auto* r = rowAt (e.position.y); if (r != hover) { hover = r; repaint(); } }
    void mouseExit (const juce::MouseEvent&) override { hover = nullptr; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto bar = barArea();
        grab = bar.contains (juce::Point<float> (bar.getCentreX(), e.position.y)) ? e.position.y - bar.getY() : 0.5f * bar.getHeight();
        dragging = false;
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging && std::abs (e.getDistanceFromDragStartY()) < 3) return;
        dragging = true;
        owner.dragBarTo (e.position.y - grab + inset);
        repaint();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! dragging)
            if (auto* r = rowAt (e.position.y))
                for (int i = 0; i < (int) owner.rows.size(); ++i) if (owner.rows[(size_t) i].get() == r) owner.scrollToRow (i);
        dragging = false;
        repaint();
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override { owner.viewport.useMouseWheelMoveIfNeeded (e, w); }
    /** Rows are about to be made anew. */
    void forget() { hover = nullptr; }

private:
    MultiView& owner;
    Row* hover = nullptr;
    bool dragging = false;
    float grab = 0.0f;
    static constexpr float inset = 3.0f;

    juce::Rectangle<float> barArea() const
    {
        const auto r = owner.getListBar();
        return juce::Rectangle<float> (5.0f, r.getStart() - owner.getListScroll(), (float) getWidth() - 10.0f, juce::jmax (6.0f, r.getLength())).expanded (0.0f, inset);
    }
    Row* rowAt (float y) const
    {
        y += owner.getListScroll();
        for (auto& r : owner.rows) if (r->shown && y >= r->listY && y < r->listY + lineH) return r.get();
        return nullptr;
    }
};

//==============================================================================
static constexpr float rowGap = 10.0f, rowsTop = 12.0f;
static constexpr double openSeconds = 0.38, glideSeconds = 0.32;
static float easeInOut (double u)
{
    const auto x = juce::jlimit (0.0, 1.0, u);
    return (float) (x < 0.5 ? 4.0 * x * x * x : 1.0 - 0.5 * std::pow (2.0 - 2.0 * x, 3.0));
}

MultiView::MultiView (ProcessorBase& o) : MultiView (o, Options {}) {}

MultiView::MultiView (ProcessorBase& o, Options opts) : own (o), options (std::move (opts))
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    smallCards = userSettings::getBool ("multiviewSmallCards", false);
    showSidebar = userSettings::getBool ("multiviewTrackList", true);

    viewport.setViewedComponent (&holder, false);
    viewport.setScrollBarThickness (7);
    viewport.moved = [this] { if (! placing) scrolled(); };
    addAndMakeVisible (viewport);

    sidebar = std::make_unique<Sidebar> (*this);
    addAndMakeVisible (*sidebar);

    sizes = std::make_unique<SizeSwitch>();
    sizes->set (smallCards);
    sizes->tick (10.0);
    sizes->onChange = [this] (bool s) { setSmallCards (s); userSettings::setBool ("multiviewSmallCards", s); };
    addAndMakeVisible (*sizes);

    const auto& t = Theme::get();
    search.setTextToShowWhenEmpty ("Track, plug-in or style", t.textDim);
    search.setTitle ("Search tracks");
    search.setFont (fonts::medium (12.5f));
    search.setJustification (juce::Justification::centredLeft);
    search.setIndents (0, 0);
    search.setBorder (juce::BorderSize<int> (0));
    for (auto id : { juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId, juce::TextEditor::shadowColourId })
        search.setColour (id, juce::Colours::transparentBlack);
    search.setColour (juce::TextEditor::textColourId, t.text);
    search.setColour (juce::CaretComponent::caretColourId, t.text);
    search.onTextChange = [this] { searchChanged(); };
    search.onReturnKey = [this] { grabKeyboardFocus(); };
    search.onEscapeKey = [this] { if (search.isEmpty()) grabKeyboardFocus(); else setSearch ({}); };
    addAndMakeVisible (search);

    menuButton = std::make_unique<HeaderButton> (HeaderButton::Glyph::dots, "Options");
    sidebarButton = std::make_unique<HeaderButton> (HeaderButton::Glyph::sidebar, "Show / hide the track list");
    closeButton = std::make_unique<HeaderButton> (HeaderButton::Glyph::close, "Back (Esc)");
    clearButton = std::make_unique<HeaderButton> (HeaderButton::Glyph::clear, "Clear the search");
    menuButton->onClick = [this] { showMenu(); };
    sidebarButton->onClick = [this] { showSidebar = ! showSidebar; userSettings::setBool ("multiviewTrackList", showSidebar); resized(); };
    closeButton->onClick = [this] { if (onClose) onClose(); };
    clearButton->onClick = [this] { setSearch ({}); };
    for (auto* b : { menuButton.get(), sidebarButton.get(), closeButton.get() }) addAndMakeVisible (*b);
    addChildComponent (*clearButton);
    for (auto* b : { menuButton.get(), sidebarButton.get(), closeButton.get(), clearButton.get() }) b->setWantsKeyboardFocus (false);

    addMouseListener (this, true);     // a click anywhere off the open card closes it
    InstanceRegistry::get().addListener (this);
    rebuildRows();
    setSize (1040, 620);
    clock = std::make_unique<FrameClock> (*this, [this] (double dt) { tick (dt); });
}

MultiView::~MultiView()
{
    InstanceRegistry::get().removeListener (this);
    removeMouseListener (this);
    clock.reset();
    viewport.moved = nullptr;
    rows.clear();
    modules.clear();
}

juce::StringArray MultiView::getRowKinds (int row) const
{
    juce::StringArray k;
    if (juce::isPositiveAndBelow (row, (int) rows.size()))
        for (auto* m : rows[(size_t) row]->mods) k.add (m->info.kind);
    return k;
}

bool MultiView::isRowPinned (int row) const
{
    return juce::isPositiveAndBelow (row, (int) rows.size()) && pinned.contains (rows[(size_t) row]->key);
}

void MultiView::setRowPinned (int row, bool shouldBePinned)
{
    if (juce::isPositiveAndBelow (row, (int) rows.size()) && isRowPinned (row) != shouldBePinned)
        togglePin (rows[(size_t) row]->key);
}

bool MultiView::isRowShown (int row) const { return juce::isPositiveAndBelow (row, (int) rows.size()) && rows[(size_t) row]->shown; }

juce::Component* MultiView::getModuleComponent (uint64_t uid) const
{
    auto it = modules.find (uid);
    return it == modules.end() ? nullptr : it->second->getContent();
}

void MultiView::setSearch (const juce::String& s)
{
    search.setText (s, false);     // (the field itself would tell a moment later, or not at all when it is cleared)
    searchChanged();
}

void MultiView::searchChanged()
{
    finishMoves();
    updateCards();
    place();
    setScroll (0.0f);
    repaint();
}

void MultiView::setSmallCards (bool s)
{
    if (s == smallCards) return;
    openCard (0, false);
    glide.on = false;
    // the first track on screen stays the first one
    Row* top = nullptr;
    for (auto& r : rows) if (top == nullptr && r->shown && r->y + r->h > getScroll()) top = r.get();
    smallCards = s;
    sizes->set (s);
    place();
    if (top != nullptr) setScroll (top->y - rowsTop);
}

//==============================================================================
void MultiView::dropModule (uint64_t uid)
{
    auto it = modules.find (uid);
    if (it == modules.end()) return;
    it->second->kill();
    if (open == uid) { open = 0; opening = {}; }
    for (auto& r : rows)
    {
        auto m = r->mods;
        m.erase (std::remove (m.begin(), m.end(), it->second.get()), m.end());
        if (m.size() != r->mods.size()) r->setModules (m);
    }
    modules.erase (it);
}

void MultiView::instanceRemoved (uint64_t uid, ProcessorBase*)
{
    // never call into a removed instance again: kill its card before anything else
    dropModule (uid);
    rebuildRows();
}

void MultiView::rebuildRows()
{
    auto& registry = InstanceRegistry::get();
    const auto infos = registry.getAllInstances();
    const uint64_t ownUid = own.getInstanceUid();

    auto rowKey = [] (const InstanceRegistry::Info& info)
    {
        return info.track.isNotEmpty() ? "t:" + info.track : "u:" + juce::String ((juce::int64) info.uid);
    };

    // Pins are shared by every ST plug-in. Drop the ones whose track has no ST plug-in left at all (checked
    // against every instance, not just the rows shown here: with requiredKind a pinned track without that
    // kind is hidden here but stays pinned everywhere else).
    {
        std::set<juce::String> allRows;
        for (auto& info : infos) allRows.insert (rowKey (info));
        juce::StringArray stale;
        for (auto& k : registry.getPinnedRows())
            if (allRows.count (k) == 0) stale.add (k);
        if (! stale.isEmpty() && ! infos.empty()) registry.unpinRows (stale);
        pinned = registry.getPinnedRows();
    }
    // Options::requiredKind: only tracks that have a module of that kind
    std::set<juce::String> wantedRows;
    for (auto& info : infos)
        if (options.requiredKind.isEmpty() || info.kind == options.requiredKind) wantedRows.insert (rowKey (info));

    // modules: keep the ones we have, create new ones, drop the gone ones (and the ones on unwanted tracks)
    std::set<uint64_t> alive;
    for (auto& info : infos)
    {
        if (wantedRows.count (rowKey (info)) == 0) continue;
        alive.insert (info.uid);
        if (modules.count (info.uid) == 0)
        {
            auto m = std::make_unique<Module> (*this, info);
            if (m->hasContent()) modules[info.uid] = std::move (m);
        }
    }
    std::vector<uint64_t> gone;
    for (auto& m : modules) if (alive.count (m.first) == 0) gone.push_back (m.first);
    for (auto uid : gone) dropModule (uid);

    // group by track (no track name: a row each), keep row objects by key
    struct Group { juce::String key, label; juce::Colour colour; std::vector<Module*> mods; uint64_t firstUid = ~0ull; bool own = false;
                   int order = std::numeric_limits<int>::max(); };
    std::vector<Group> groups;
    for (auto& info : infos)
    {
        auto mit = modules.find (info.uid);
        if (mit == modules.end()) continue;
        const auto key = rowKey (info);
        auto g = std::find_if (groups.begin(), groups.end(), [&] (const Group& x) { return x.key == key; });
        if (g == groups.end())
        {
            groups.push_back ({ key, info.label, info.trackColour, {}, info.uid, false });
            g = groups.end() - 1;
        }
        mit->second->info = info;
        mit->second->isOwn = info.uid == ownUid;
        g->mods.push_back (mit->second.get());
        g->firstUid = std::min (g->firstUid, info.uid);
        g->own |= info.uid == ownUid;
        if (options.orderFor && info.local != nullptr) g->order = std::min (g->order, options.orderFor (*info.local));
        if (g->colour.isTransparent() && ! info.trackColour.isTransparent()) g->colour = info.trackColour;
    }
    const auto& t = Theme::get();
    for (size_t i = 0; i < groups.size(); ++i)
    {
        auto& g = groups[i];
        if (g.colour.isTransparent()) g.colour = t.seriesColour ((int) (g.firstUid % 8));
        else g.colour = g.colour.withAlpha (1.0f);
        // the leftmost kind first (e.g. the EQ), then the others in creation order
        std::stable_sort (g.mods.begin(), g.mods.end(), [this] (Module* a, Module* b)
        {
            const bool la = a->info.kind == options.leftmostKind, lb = b->info.kind == options.leftmostKind;
            if (la != lb) return la;
            return a->info.uid < b->info.uid;
        });
    }
    std::stable_sort (groups.begin(), groups.end(), [this] (const Group& a, const Group& b)
    {
        const bool pa = pinned.contains (a.key), pb = pinned.contains (b.key);
        if (pa != pb) return pa;
        if (sortByName) return a.label.compareNatural (b.label) < 0;
        if (a.order != b.order) return a.order < b.order;
        return a.firstUid < b.firstUid;
    });

    sidebar->forget();
    std::vector<std::unique_ptr<Row>> next;
    for (auto& g : groups)
    {
        std::unique_ptr<Row> row;
        for (auto& r : rows)
            if (r != nullptr && r->key == g.key) { row = std::move (r); break; }
        if (row == nullptr) row = std::make_unique<Row> (*this, g.key);
        row->label = g.label;
        row->colour = g.colour;
        row->isOwn = g.own;
        row->setModules (g.mods);
        next.push_back (std::move (row));
    }
    for (auto& r : rows) if (r != nullptr) r->setModules ({});   // rows that went away let go of their modules
    opening.row = nullptr;
    rows = std::move (next);
    for (auto& r : rows) holder.addAndMakeVisible (*r);
    finishMoves();
    updateCards();
    place();
    repaint();
}

/** What the plug-ins say about themselves now, and what the search makes of it. */
void MultiView::updateCards()
{
    const auto q = query();
    for (auto& r : rows)
    {
        for (auto* m : r->mods) m->refreshCard();
        r->matched = q.isEmpty() || r->label.toLowerCase().contains (q);
        r->shown = r->matched;
        for (auto* m : r->mods)
        {
            const bool hit = q.isNotEmpty() && m->matches (q);
            r->shown |= hit;
            m->setDim (! r->matched && ! hit);
        }
        if (! r->shown) for (auto* m : r->mods) if (m->info.uid == open) openCard (0, false);
    }
    clearButton->setVisible (! search.isEmpty());
}

float MultiView::laneWidth() const { return (float) (juce::jmax (260, viewport.getMaximumVisibleWidth() - namesWidth() - 8)); }

/** Where everything is, from the cards' openness: rows, their lines in the track list, the cards. */
void MultiView::place()
{
    const juce::ScopedValueSetter<bool> guard (placing, true);
    const float closed = (float) (smallCards ? CardView::smallHeight : CardView::normalHeight);
    float y = rowsTop, ly = Sidebar::top;
    bool pins = false, first = true;
    numShown = 0;
    for (auto& r : rows)
    {
        r->setVisible (r->shown);
        if (! r->shown) continue;
        ++numShown;
        const bool isPinned = pinned.contains (r->key);
        if (isPinned && first) { ly += Sidebar::headH; pins = true; }
        if (! isPinned && pins) { ly += Sidebar::headH + 6.0f; pins = false; }
        first = false;
        r->y = y;
        r->h = closed + ((float) CardView::openHeight - closed) * r->openness();
        r->listY = ly;
        y += r->h + rowGap;
        ly += Sidebar::lineH;
    }
    listHeight = ly + 8.0f;
    const int w = viewport.getMaximumVisibleWidth();
    holder.setSize (w, juce::jmax (viewport.getHeight(), juce::roundToInt (y - rowGap + rowsTop)));
    for (auto& r : rows)
        if (r->shown)
        {
            const int top = juce::roundToInt (r->y);
            r->setBounds (0, top, w, juce::roundToInt (r->y + r->h) - top);
        }
    scrolled();
}

/** The rows moved under the window: only cards on screen are alive, the list and its bar follow. */
void MultiView::scrolled()
{
    const auto area = viewport.getViewArea().expanded (0, 20);
    for (auto& r : rows) if (r->shown) r->place (r->getBounds().intersects (area));
    sidebar->repaint();
}

juce::Component& MultiView::getTrackList() const noexcept { return *sidebar; }

float MultiView::getScroll() const { return (float) viewport.getViewPositionY(); }
float MultiView::getMaxScroll() const { return (float) juce::jmax (0, holder.getHeight() - viewport.getHeight()); }
void MultiView::setScroll (float y) { viewport.setViewPosition (0, juce::roundToInt (juce::jlimit (0.0f, getMaxScroll(), y))); }

/** From a height in the rows to one in the track list. Rows and the gaps between them join halfway, so it never stands still
    and never jumps: a pixel of scrolling always moves the bar by its share. */
float MultiView::listAt (float c) const
{
    float y0 = 0.0f, l0 = 0.0f;
    const Row* last = nullptr;
    for (auto& r : rows)
    {
        if (! r->shown) continue;
        if (last == nullptr) { y0 = r->y; l0 = r->listY; if (c <= y0) return l0; }
        else
        {
            const float middle = 0.5f * (last->y + last->h + r->y), l1 = last->listY + Sidebar::lineH;
            if (c <= middle) return juce::jmap (c, y0, middle, l0, l1);
            y0 = middle;
            l0 = l1;
        }
        last = r.get();
    }
    if (last == nullptr) return 0.0f;
    return juce::jmap (juce::jmin (c, last->y + last->h), y0, last->y + last->h, l0, last->listY + Sidebar::lineH);
}

juce::Range<float> MultiView::getListBar() const { return { listAt (getScroll()), listAt (getScroll() + (float) viewport.getHeight()) }; }

float MultiView::getListScroll() const
{
    const float room = juce::jmax (0.0f, listHeight - (float) sidebar->getHeight()), max = getMaxScroll();
    return max > 0.0f ? room * getScroll() / max : 0.0f;
}

void MultiView::dragBarTo (float y)
{
    // the bar's top on screen grows with the scroll position: halve until it is where the pointer wants it
    glide.on = false;
    const float room = juce::jmax (0.0f, listHeight - (float) sidebar->getHeight()), max = getMaxScroll();
    if (max <= 0.0f) return;
    float a = 0.0f, b = max;
    for (int i = 0; i < 24; ++i)
    {
        const float m = 0.5f * (a + b);
        if (listAt (m) - room * m / max < y) a = m; else b = m;
    }
    setScroll (a);
}

void MultiView::scrollToRow (int index)
{
    if (! isRowShown (index)) return;
    auto& r = *rows[(size_t) index];
    glide = { true, 0.0, getScroll(), juce::jlimit (0.0f, getMaxScroll(), r.y + 0.5f * r.h - 0.5f * (float) viewport.getHeight()) };
}

//==============================================================================
void MultiView::openCard (uint64_t uid, bool animate)
{
    if (uid != 0 && (modules.count (uid) == 0 || uid == open)) return;
    if (uid == 0 && open == 0) return;
    glide.on = false;
    auto rowOf = [this] (uint64_t id) -> Row*
    {
        for (auto& r : rows) for (auto* m : r->mods) if (m->info.uid == id) return r.get();
        return nullptr;
    };
    auto* row = rowOf (uid != 0 ? uid : open);
    open = uid;
    for (auto& m : modules)
    {
        m.second->openFrom = m.second->openness;
        m.second->turn (m.first == uid, animate);
    }
    // the row stays where it is on screen, or moves just enough to be seen whole
    const float view = (float) viewport.getHeight(), at = row != nullptr ? row->y - getScroll() : 0.0f;
    const float end = (float) (uid != 0 ? CardView::openHeight : smallCards ? CardView::smallHeight : CardView::normalHeight);
    const float lowest = juce::jmax (rowsTop, view - end - rowsTop);
    opening = { true, animate ? 0.0 : openSeconds, row, at, row == nullptr ? 0.0f : uid != 0 ? juce::jlimit (rowsTop, lowest, at) : juce::jmin (at, lowest) };
    if (uid != 0 && isShowing() && ! search.hasKeyboardFocus (true)) grabKeyboardFocus();
    tick (0.0);
}

void MultiView::finishMoves()
{
    glide.on = false;
    opening = {};
    for (auto& m : modules) m.second->openness = m.first == open ? 1.0f : 0.0f;
}

void MultiView::tick (double dt)
{
    if (opening.on)
    {
        opening.time += dt;
        const float e = easeInOut (opening.time / openSeconds);
        for (auto& m : modules)
        {
            const float end = m.first == open ? 1.0f : 0.0f;
            m.second->openness = e >= 1.0f ? end : m.second->openFrom + (end - m.second->openFrom) * e;
        }
        const auto move = opening;
        if (e >= 1.0f) opening = {};
        place();
        if (move.row != nullptr) setScroll (move.row->y - (move.from + (move.to - move.from) * e));
    }
    if (glide.on)
    {
        glide.time += dt;
        const float e = easeInOut (glide.time / glideSeconds);
        setScroll (glide.from + (glide.to - glide.from) * e);
        if (e >= 1.0f) glide.on = false;
    }
    sizes->tick (dt);
    for (auto& r : rows) if (r->shown) r->tick (dt);

    // power buttons, names and styles changed elsewhere
    if ((slow += dt) > 0.2)
    {
        slow = 0.0;
        if (query().isEmpty()) { for (auto& r : rows) if (r->shown && r->getBounds().intersects (viewport.getViewArea())) for (auto* m : r->mods) m->refreshCard(); }
        else
        {
            std::vector<bool> before;
            for (auto& r : rows) before.push_back (r->shown);
            updateCards();
            bool same = true;
            for (size_t i = 0; i < rows.size(); ++i) same = same && before[i] == rows[i]->shown;
            if (! same) { place(); repaint(); }
        }
    }
}

void MultiView::togglePin (const juce::String& key)
{
    InstanceRegistry::get().setRowPinned (key, ! pinned.contains (key));   // every ST plug-in's multiview follows
    rebuildRows();
}

void MultiView::showMenu()
{
    juce::PopupMenu m;
    m.addItem (juce::PopupMenu::Item ("Sort by Track Name").setTicked (sortByName).setAction ([this] { sortByName = ! sortByName; rebuildRows(); }));
    m.addItem (juce::PopupMenu::Item ("Show Track List").setTicked (showSidebar).setAction ([this] { sidebarButton->onClick(); }));
    m.addSeparator();
    // Unpin All: the rows shown here (pinned tracks this multiview filters out stay pinned elsewhere)
    juce::StringArray shownPins;
    for (auto& r : rows) if (pinned.contains (r->key)) shownPins.add (r->key);
    m.addItem (juce::PopupMenu::Item ("Unpin All").setEnabled (! shownPins.isEmpty()).setAction ([this, shownPins]
    {
        InstanceRegistry::get().unpinRows (shownPins);
        rebuildRows();
    }));
    st::showMenu (m, menuButton.get());
}

//==============================================================================
void MultiView::resized()
{
    auto r = getLocalBounds();
    auto header = r.removeFromTop (headerHeight).withTrimmedLeft (16).withTrimmedRight (12);
    auto button = [&header] (juce::Component& c) { c.setBounds (header.removeFromRight (28).withSizeKeepingCentre (28, 28)); header.removeFromRight (2); };
    button (*closeButton);
    button (*sidebarButton);
    button (*menuButton);
    header.removeFromRight (8);
    sizes->setBounds (header.removeFromRight (118).withSizeKeepingCentre (118, 28));
    header.removeFromRight (14);
    sidebarButton->setToggleState (showSidebar, juce::dontSendNotification);

    // the search in the middle of the window, as long as the title and the buttons leave it there
    const int title = 16 + (int) std::ceil (fonts::stringWidth (fonts::medium (14.0f), options.title)) + 40;
    const int sw = juce::jlimit (120, 260, header.getRight() - title), sx = juce::jlimit (title, juce::jmax (title, header.getRight() - sw), (getWidth() - sw) / 2);
    searchBox = juce::Rectangle<int> (sx, (headerHeight - 30) / 2, sw, 30).toFloat();
    search.setBounds (searchBox.toNearestInt().withTrimmedLeft (32).withTrimmedRight (30).reduced (0, 5));
    clearButton->setBounds (searchBox.toNearestInt().removeFromRight (30));

    sidebar->setVisible (showSidebar);
    if (showSidebar) sidebar->setBounds (r.removeFromRight (sidebarWidth));
    viewport.setScrollBarsShown (! showSidebar, false, true, false);    // the track list is the scroll bar
    viewport.setBounds (r);
    if (opening.on) finishMoves();
    place();
}

void MultiView::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.fillAll (t.bg0);
    const auto header = getLocalBounds().removeFromTop (headerHeight).toFloat();
    g.setColour (t.bg1);
    g.fillRect (header);
    paint::fadedLine (g, header.getBottomLeft().translated (0.0f, -0.5f), header.getBottomRight().translated (0.0f, -0.5f), juce::Colours::white.withAlpha (0.08f), 1.0f, 0.06f);

    // the same whites as the plug-in's name in its own header
    g.setFont (fonts::bold (14.0f));
    g.setColour (t.text.withAlpha (0.85f));
    g.drawText ("ST", header.withTrimmedLeft (16.0f), juce::Justification::centredLeft, false);
    float x = 16.0f + fonts::stringWidth (fonts::bold (14.0f), "ST") + 5.0f;
    g.setFont (fonts::medium (14.0f));
    g.setColour (t.text.withAlpha (0.65f));
    g.drawText (options.title, header.withTrimmedLeft (x), juce::Justification::centredLeft, false);
    x += fonts::stringWidth (fonts::medium (14.0f), options.title) + 12.0f;

    auto many = [] (int n, const char* one) { return juce::String (n) + " " + one + (n == 1 ? "" : "s"); };
    const auto count = query().isEmpty() ? many ((int) rows.size(), "track") + ", " + many ((int) modules.size(), "plug-in")
                                         : juce::String (numShown) + " of " + many ((int) rows.size(), "track");
    g.setFont (fonts::medium (12.0f));
    if (x + fonts::stringWidth (fonts::medium (12.0f), count) < searchBox.getX() - 12.0f)
    {
        g.setColour (t.textDim);
        g.drawText (count, header.withTrimmedLeft (x), juce::Justification::centredLeft, false);
    }

    g.setColour (t.silkWell);
    g.fillRoundedRectangle (searchBox, 9.0f);
    g.setColour (juce::Colours::white.withAlpha (search.hasKeyboardFocus (true) ? 0.26f : 0.1f));
    g.drawRoundedRectangle (searchBox.reduced (0.5f), 8.5f, 1.0f);
    {
        const auto c = juce::Point<float> (searchBox.getX() + 17.0f, searchBox.getCentreY() - 1.0f);
        juce::Path lens;
        lens.addEllipse (juce::Rectangle<float> (8.4f, 8.4f).withCentre (c));
        lens.startNewSubPath (c.translated (3.3f, 3.3f));
        lens.lineTo (c.translated (6.4f, 6.4f));
        g.setColour (t.textDim);
        g.strokePath (lens, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    if (numShown == 0)
    {
        const auto area = viewport.getBounds().toFloat().withTrimmedTop ((float) viewport.getHeight() * 0.36f).withHeight (24.0f);
        g.setFont (fonts::medium (14.0f));
        g.setColour (t.accent);
        g.drawText (rows.empty() ? juce::String ("No ST plug-ins to show")
                                 : "No track, plug-in or style matches " + juce::String::charToString (0x201c) + search.getText().trim() + juce::String::charToString (0x201d),
                    area, juce::Justification::centred, true);
    }
}

bool MultiView::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
    {
        if (open != 0) openCard (0);
        else if (! search.isEmpty()) setSearch ({});
        else if (onClose) onClose();
        return true;
    }
    if (k == juce::KeyPress ('f', juce::ModifierKeys::commandModifier, 0)) { search.grabKeyboardFocus(); search.selectAll(); return true; }
    const float page = 0.8f * (float) viewport.getHeight();
    for (const auto& [key, by] : { std::pair<int, float> { juce::KeyPress::pageDownKey, page }, { juce::KeyPress::pageUpKey, -page },
                                   { juce::KeyPress::downKey, 80.0f }, { juce::KeyPress::upKey, -80.0f } })
        if (k == juce::KeyPress (key))
        {
            const float from = getScroll(), to = juce::jlimit (0.0f, getMaxScroll(), (glide.on ? glide.to : from) + by);
            glide = { true, 0.0, from, to };
            return true;
        }
    return false;
}

void MultiView::mouseDown (const juce::MouseEvent& e)
{
    // (heard from every component inside)
    if (glide.on) glide.on = false;
    if (open == 0) return;
    auto* c = e.eventComponent;
    if (c == nullptr || (c != &viewport && ! viewport.isParentOf (c))) return;     // header and track list leave it open
    if (dynamic_cast<Module*> (c) == nullptr && c->findParentComponentOfClass<Module>() == nullptr) openCard (0);
}

} // namespace st
