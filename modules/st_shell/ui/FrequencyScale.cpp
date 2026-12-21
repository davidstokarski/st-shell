namespace st
{

namespace
{
    constexpr float kMinU = 4.3219281f, kMaxU = 14.2877128f;   // 20 Hz .. 20 kHz on the ruler
    constexpr float kRulerDepth = 43.0f, kReadoutY = 56.0f, kHitDepth = 68.0f;

    float mix (float a, float b, float t) noexcept { return a + (b - a) * t; }
    float clamp01 (float v) noexcept { return juce::jlimit (0.0f, 1.0f, v); }
    float bump (float z) noexcept { return std::exp (-z * z); }
    float midiAt (float octave) noexcept { return 69.0f + 12.0f * (octave - 8.78135971f); }   // log2 (440)

    // keyboard: white keys all as wide, black keys between them
    constexpr float kKeyPos[12] = { 0.5f, 1.0f, 1.5f, 2.0f, 2.5f, 3.5f, 4.0f, 4.5f, 5.0f, 5.5f, 6.0f, 6.5f };
    constexpr bool kBlack[12] = { false, true, false, true, false, false, true, false, true, false, true, false };
    int pitchClass (int midi) noexcept { return ((midi % 12) + 12) % 12; }
    int octaveOf (int midi) noexcept { return (int) std::floor ((float) midi / 12.0f); }
    float keyPos (int midi) noexcept { return (float) octaveOf (midi) * 7.0f + kKeyPos[pitchClass (midi)]; }
    float keyPos (float midi) noexcept
    {
        const int a = (int) std::floor (midi);
        return mix (keyPos (a), keyPos (a + 1), midi - (float) a);
    }

    juce::String rulerText (float hz)
    {
        if (hz < 1000.0f) return juce::String (juce::roundToInt (hz));
        const float k = hz / 1000.0f;
        return (std::abs (k - std::round (k)) < 0.01f ? juce::String (juce::roundToInt (k)) : juce::String (k, 1)) + "k";
    }

    /** juce::String (value, 0) prints every digit: whole numbers are rounded here. */
    juce::String digits (float v, int decimals) { return decimals > 0 ? juce::String (v, decimals) : juce::String (juce::roundToInt (v)); }

    juce::String readoutText (float hz, bool fine)
    {
        if (hz >= 1000.0f) return juce::String (hz / 1000.0f, hz >= 10000.0f ? (fine ? 2 : 1) : (fine ? 3 : 2)) + " kHz";
        return digits (hz, fine || hz < 100.0f ? 1 : 0) + " Hz";
    }

    juce::String pitchText (float octave)
    {
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const float m = midiAt (octave);
        const int n = juce::roundToInt (m), cents = juce::roundToInt ((m - (float) n) * 100.0f);
        juce::String s (names[pitchClass (n)]);
        s << (octaveOf (n) - 1);
        if (cents != 0) s << (cents > 0 ? " +" : juce::String::fromUTF8 (" \xe2\x88\x92").toRawUTF8()) << std::abs (cents) << " cents";
        return s;
    }

    /** Exponential approach; returns true while it still moves. `unit` = how much of a visible change 1 is. */
    bool ease (float& v, float target, double dt, float seconds, float unit = 1.0f) noexcept
    {
        const float d = target - v;
        if (std::abs (d) * unit < 0.0015f) { const bool changed = ! juce::exactlyEqual (v, target); v = target; return changed; }
        v += d * (1.0f - std::exp (-(float) dt / seconds));
        return true;
    }
}

float FrequencyScale::halfWidthOctaves (float q) noexcept { return std::asinh (1.0f / (2.0f * juce::jmax (0.001f, q))) / 0.69314718f; }
float FrequencyScale::qForHalfWidth (float octaves) noexcept { return 1.0f / (2.0f * std::sinh (juce::jmax (1.0e-4f, octaves) * 0.69314718f)); }

//==============================================================================
FrequencyScale::FrequencyScale (juce::RangedAudioParameter& frequency, juce::RangedAudioParameter& qp, juce::UndoManager* um)
    : ParameterControl (frequency, um), qParam (qp),
      qAttachment (qp, [this] (float v)
      {
          qValue = v;
          repaint();
      }, um),
      colour (Theme::get().accent)
{
    setTooltip ("Frequency: drag or scroll the ruler, drag the bracket's ends for Q (Shift: fine). Double-click to type.");

    for (float decade : { 10.0f, 100.0f, 1000.0f, 10000.0f })
    {
        for (int k = 10; k < 100; ++k)
        {
            const float hz = decade * (float) k / 10.0f;
            if (hz < 19.99f || hz > 20001.0f) continue;
            const bool whole = k % 10 == 0;
            const float m = (float) k / 10.0f;
            const int level = whole ? (k == 10 || k == 20 || k == 50 ? 0 : 1) : 2;
            ticks.push_back ({ std::log2 (hz), level, std::log2 ((whole ? m + 1.0f : m + 0.1f) / m) });
        }
        for (auto [k, p] : { std::pair<float, float> { 1.0f, 0.0f }, { 2.0f, 0.0f }, { 5.0f, 0.0f }, { 3.0f, 1.0f }, { 4.0f, 2.0f },
                             { 7.0f, 2.0f }, { 1.5f, 2.0f }, { 6.0f, 3.0f }, { 8.0f, 3.0f }, { 2.5f, 3.0f }, { 3.5f, 3.0f }, { 9.0f, 4.0f }, { 4.5f, 4.0f } })
        {
            const float hz = decade * k;
            if (hz < 19.99f || hz > 20001.0f || (decade < 1000.0f && std::abs (k - std::round (k)) > 0.01f)) continue;
            const bool end = hz < 21.0f || hz > 19999.0f;
            labels.push_back ({ std::log2 (hz), p - (end ? 0.5f : 0.0f), rulerText (hz) });
        }
    }
    std::stable_sort (labels.begin(), labels.end(), [] (const Label& a, const Label& b) { return a.priority < b.priority; });

    qAttachment.sendInitialUpdate();
    edit = Edit::none;
    snapToTargets();
}

FrequencyScale::~FrequencyScale()
{
    endWheel();
    endZone (drag);
}

void FrequencyScale::setArch (float halfWidth, float r, float centreX, float top, float s)
{
    half = halfWidth; radius = r; midX = centreX; topY = top; scale = s;
    chooseLabels();
    repaint();
}

void FrequencyScale::setColour (juce::Colour c) { colour = c; repaint(); }
void FrequencyScale::setPreference (Preference p) { preference = p; repaint(); }
void FrequencyScale::setNotes (bool b) { notes = b; }
void FrequencyScale::setListening (bool b) { listening = b; }
void FrequencyScale::setQEnabled (bool b) { qEnabled = b; }

void FrequencyScale::valueChanged()
{
    // the parameter moved without us (automation, a typed value, a dot dragged in a display): start from there
    const float v = std::log2 (juce::jmax (1.0f, param.convertFrom0to1 (normValue)));
    if (! internalChange) raw = v;
    repaint();
}

//==============================================================================
void FrequencyScale::frequencyMoved (float pixels)
{
    if (! moving)
    {
        moving = true;
        moveStart = now;
        from = std::exp2 (u);
        travel.clear();
    }
    edit = Edit::none;
    lastMove = now;
    if (std::abs (pixels) > 0.0f) travel.push_back ({ now, std::abs (pixels) });
}

void FrequencyScale::edited (Edit e)
{
    edit = e;
    lastEdit = now;
    moving = false;
    travel.clear();
}

float FrequencyScale::goal() const
{
    if (notes && ! fineHeld) return 8.78135971f + (std::round (midiAt (raw)) - 69.0f) / 12.0f;
    if (settle && view == View::spectrum && hasSpectrum)
        if (const auto* p = nearestPeak (raw))
        {
            // drawn in: the closer to the peak, the stronger
            constexpr float reach = 0.085f;
            const float d = raw - p->u, t = std::abs (d) / reach;
            if (t < 1.0f) return p->u + d * t * t;
        }
    return raw;
}

void FrequencyScale::nudge (float octaves, float pixels)
{
    frequencyMoved (pixels);
    const auto& range = param.getNormalisableRange();
    raw = juce::jlimit (std::log2 (range.start), std::log2 (range.end), raw + octaves);
    const juce::ScopedValueSetter<bool> own (internalChange, true);
    setNormalisedDuringEdit (param.convertTo0to1 (juce::jlimit (range.start, range.end, std::exp2 (goal()))));
}

void FrequencyScale::setQ (float newQ)
{
    const auto& range = qParam.getNormalisableRange();
    qAttachment.setValueAsPartOfGesture (juce::jlimit (range.start, range.end, newQ));
    edited (Edit::q);
}

void FrequencyScale::chooseView()
{
    while (! travel.empty() && now - travel.front().first > 0.7) travel.erase (travel.begin());
    float distance = 0.0f;
    for (auto& t : travel) distance += t.second;

    const bool held = drag == Zone::ruler;
    auto next = view;
    if (edit != Edit::none && drag != Zone::qLow && drag != Zone::qHigh && now - lastEdit > 0.8) edit = Edit::none;

    if (edit != Edit::none) next = View::range;
    else if (moving)
    {
        const double idle = now - lastMove, since = now - moveStart;
        if (! held && idle > (view == View::spectrum ? 1.4 : 1.0)) { moving = false; next = View::range; }
        else if (view == View::range)
        {
            // from rest: decide once there is enough movement to tell a sweep from a nudge
            if (since > 0.16 && distance > 1.5f)
                next = distance / (float) juce::jmin (since, 0.7) > 110.0f ? View::spectrum : View::fine;
        }
        else if (view == View::fine && distance > 150.0f) next = View::spectrum;
        else if (view == View::spectrum && distance < 22.0f && (held || idle < 0.2) && now - specSince > 0.6) next = View::fine;
    }
    else next = View::range;

    if (preference != Preference::automatic && edit == Edit::none) next = (View) ((int) preference - 1);
    if (listening) next = View::spectrum;
    if (next == View::spectrum && ! hasSpectrum) next = moving ? View::fine : View::range;

    if (next != view)
    {
        if (view == View::spectrum) raw = std::log2 (juce::jmax (1.0f, param.convertFrom0to1 (normValue)));   // keep what the peaks did
        if (next == View::spectrum) specSince = now;
        view = next;
    }
}

bool FrequencyScale::advance (double dt)
{
    now += dt;
    if (wheelZone != Zone::none && now > wheelUntil) endWheel();
    updateSpectrum (dt);
    chooseView();

    const float target = std::log2 (juce::jmax (1.0f, param.convertFrom0to1 (normValue)));
    const bool r = view == View::range, f = view == View::fine, s = view == View::spectrum;
    bool busy = false;
    busy |= ease (u, target, dt, 0.04f, 20.0f);
    busy |= ease (q, qValue, dt, 0.04f, 2.0f);
    busy |= ease (zoom, r ? 66.0f : (f ? 240.0f : 118.0f), dt, 0.15f, 0.02f);
    busy |= ease (squeeze, r ? 0.0f : (f ? 0.7f : 0.1f), dt, 0.15f);
    busy |= ease (keyWidth, r ? 16.0f : (f ? 30.0f : 14.0f), dt, 0.15f, 0.1f);
    busy |= ease (wRange, r ? 1.0f : 0.0f, dt, 0.12f);
    busy |= ease (wFine, f ? 1.0f : 0.0f, dt, 0.12f);
    busy |= ease (wSpec, s ? 1.0f : 0.0f, dt, 0.13f);
    busy |= ease (wQ, edit == Edit::q ? 1.0f : 0.0f, dt, 0.10f);
    busy |= ease (wDyn, edit == Edit::dynamics && hasSpectrum ? 1.0f : 0.0f, dt, 0.13f);
    busy |= ease (wListen, listening ? 1.0f : 0.0f, dt, 0.15f);
    busy |= ease (wNotes, notes ? 1.0f : 0.0f, dt, 0.14f);
    busy |= ease (wBracket, qEnabled ? 1.0f : 0.0f, dt, 0.12f);
    busy |= ease (gripHover, hover == Zone::qLow || hover == Zone::qHigh || drag == Zone::qLow || drag == Zone::qHigh ? 1.0f : 0.0f, dt, 0.08f);
    chooseLabels();
    for (auto& l : labels) busy |= ease (l.weight, l.target, dt, 0.08f, 0.15f);

    const bool live = wSpec > 0.02f || wDyn > 0.02f;   // the spectrum itself moves
    if (busy || live) repaint();
    return busy || live || moving || edit != Edit::none;
}

void FrequencyScale::snapToTargets()
{
    u = raw = std::log2 (juce::jmax (1.0f, param.convertFrom0to1 (normValue)));
    q = qValue;
    moving = false;
    edit = Edit::none;
    from = std::exp2 (u);
    updateSpectrum (0.0);
    chooseView();
    wBracket = qEnabled ? 1.0f : 0.0f;
    wNotes = notes ? 1.0f : 0.0f;
    chooseLabels();
    for (auto& l : labels) l.weight = l.target;
    repaint();
}

//==============================================================================
// Ruler maths: x (design units) from the marker for a distance in octaves. `squeeze` compresses the far ends (fine
// view), and the keyboard spaces its white keys evenly; both blend by their weights.
float FrequencyScale::xAt (float octave) const noexcept
{
    const float d = octave - u;
    const float a = zoom * d / (1.0f + squeeze * std::abs (d));
    if (wNotes < 0.001f) return a;
    return mix (a, keyWidth * (keyPos (midiAt (octave)) - keyPos (midiAt (u))), wNotes);
}

float FrequencyScale::slopeAt (float octave) const noexcept { return (xAt (octave + 0.004f) - xAt (octave - 0.004f)) / 0.008f; }

float FrequencyScale::octaveAt (float x) const noexcept
{
    // the inverse of xAt (exact for each layer, blended between them)
    const float room = zoom - squeeze * std::abs (x);
    const float a = room > 4.0f ? x / room : x * 9.0f;
    const float b = x / (7.0f * keyWidth);
    return u + mix (a, b, wNotes);
}

float FrequencyScale::bracketX (int side) const noexcept
{
    const float h = halfWidthOctaves (q), limit = half - 26.0f;
    const float x = xAt (u + (float) side * h);
    return side < 0 ? juce::jlimit (-limit, -7.0f, x) : juce::jlimit (7.0f, limit, x);
}

float FrequencyScale::labelClearance (float side) const noexcept
{
    // how far labels stay from the middle: the readout moves up next to them in the deeper views
    const float top = juce::jmax (wSpec, wNotes);
    return (side < 0.0f ? juce::jmax (100.0f * wSpec, 96.0f * wNotes) : juce::jmax (146.0f * wSpec * (1.0f - wNotes), 118.0f * wNotes)) + 17.0f * (1.0f - top);
}

void FrequencyScale::chooseLabels()
{
    const float h = halfWidthOctaves (q);
    const float inner = wDyn > 0.3f ? juce::jmin (half * 0.8f, juce::jmax (-xAt (u - h), xAt (u + h)) + 16.0f) : 0.0f;
    const float clearL = juce::jmax (inner, labelClearance (-1.0f)), clearR = juce::jmax (inner, labelClearance (1.0f));
    float used[48][2];
    int count = 0;
    for (auto& l : labels)
    {
        const float x = xAt (l.u);
        const float w = 29.0f + (l.text.length() > 3 ? 6.0f : 0.0f) + wFine * 5.0f * bump (x / 70.0f);
        bool ok = std::abs (x) < half - 30.0f && std::abs (x) > (x < 0.0f ? clearL : clearR) && count < 48;
        if (ok && wRange > 0.5f && wNotes < 0.5f && l.priority > 0.0f) ok = false;   // at rest: only the main figures
        for (int i = 0; ok && i < count; ++i) ok = std::abs (used[i][0] - x) >= (w + used[i][1]) * 0.5f;
        if (ok) { used[count][0] = x; used[count][1] = w; ++count; }
        l.target = ok ? 1.0f : 0.0f;
    }
}

juce::Point<float> FrequencyScale::place (float x, float depth) const noexcept
{
    const float a = x / radius;
    return { (radius - depth) * std::sin (a), radius - (radius - depth) * std::cos (a) };
}

void FrequencyScale::addArc (juce::Path& p, float x0, float x1, float depth, bool startNew) const
{
    // one cubic is exact to a tiny fraction of a pixel for angles this small
    const float a0 = x0 / radius, a1 = x1 / radius, r = radius - depth;
    const float k = 4.0f / 3.0f * std::tan ((a1 - a0) * 0.25f) * r;
    const auto p0 = place (x0, depth), p1 = place (x1, depth);
    if (startNew) p.startNewSubPath (p0); else p.lineTo (p0);
    p.cubicTo (p0.x + k * std::cos (a0), p0.y + k * std::sin (a0), p1.x - k * std::cos (a1), p1.y - k * std::sin (a1), p1.x, p1.y);
}

juce::Path FrequencyScale::ribbon (float x0, float x1, float d0, float d1) const
{
    juce::Path p;
    addArc (p, x0, x1, d0, true);
    addArc (p, x1, x0, d1, false);
    p.closeSubPath();
    return p;
}

juce::Point<float> FrequencyScale::getGripPosition (int side) const
{
    const auto p = place (bracketX (side), 12.5f);
    return { midX + p.x * scale, (topY + p.y) * scale };
}

juce::Point<float> FrequencyScale::getMarkerPosition() const { return { midX, (topY + 12.0f) * scale }; }

//==============================================================================
void FrequencyScale::updateSpectrum (double dt)
{
    const auto* s = getSpectrum ? getSpectrum() : nullptr;
    hasSpectrum = s != nullptr && s->getNumPoints() > 8;
    if (! hasSpectrum) { peaks.clear(); return; }

    const auto& lv = s->getLevelsDb();
    const int n = (int) lv.size();
    specU0 = std::log2 (juce::jmax (1.0f, s->getFrequencyForPoint (0)));
    specStep = (std::log2 (juce::jmax (1.0f, s->getFrequencyForPoint (n - 1))) - specU0) / (float) (n - 1);
    if (levels.size() != lv.size()) { levels = steady = lv; ceiling = -40.0f; }

    // only worth the work while it can be seen (or is about to be)
    const bool needed = wSpec > 0.001f || wDyn > 0.001f || moving || listening || preference == Preference::spectrum || edit == Edit::dynamics;
    if (! needed) return;

    const float k = 1.0f - std::exp (-(float) dt / 0.05f), ks = 1.0f - std::exp (-(float) dt / 0.22f);
    float loudest = -200.0f;
    const float reach = (half - 22.0f) / juce::jmax (1.0f, zoom) * 1.2f;
    for (int i = 0; i < n; ++i)
    {
        levels[(size_t) i] += (lv[(size_t) i] - levels[(size_t) i]) * k;
        steady[(size_t) i] += (lv[(size_t) i] - steady[(size_t) i]) * ks;
        const float o = specU0 + specStep * (float) i;
        if (std::abs (o - u) < reach) loudest = juce::jmax (loudest, levels[(size_t) i]);
    }
    ceiling += (juce::jmax (-72.0f, loudest + 2.0f) - ceiling) * (1.0f - std::exp (-(float) dt / 0.35f));

    peakClock += dt;
    if (peakClock > 0.08) { peakClock = 0.0; findPeaks(); }
    for (auto& p : peaks) p.weight += ((p.present ? 1.0f : 0.0f) - p.weight) * (1.0f - std::exp (-(float) dt / 0.1f));
    peaks.erase (std::remove_if (peaks.begin(), peaks.end(), [] (const Peak& p) { return ! p.present && p.weight < 0.03f; }), peaks.end());
}

void FrequencyScale::findPeaks()
{
    for (auto& p : peaks) p.present = false;
    const int n = (int) steady.size();
    for (int i = 6; i < n - 6; ++i)
    {
        const float v = steady[(size_t) i], o = specU0 + specStep * (float) i;
        if (o < kMinU || o > kMaxU || v < ceiling - 40.0f) continue;
        if (v < steady[(size_t) i - 1] || v < steady[(size_t) i + 1] || v < steady[(size_t) i - 2] || v < steady[(size_t) i + 2]) continue;
        float below = v;
        float above = v;
        for (int j = 1; j <= 6; ++j) { below = juce::jmin (below, steady[(size_t) (i - j)]); above = juce::jmin (above, steady[(size_t) (i + j)]); }
        if (v - juce::jmax (below, above) < 2.5f) continue;

        // between the points: the top of the parabola through the three highest
        const float a = steady[(size_t) i - 1], c = steady[(size_t) i + 1], den = a - 2.0f * v + c;
        const float at = o + specStep * (std::abs (den) > 1.0e-4f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (a - c) / den) : 0.0f);
        bool known = false;
        for (auto& p : peaks)
            if (! p.present && std::abs (p.u - at) < 0.06f) { p.u += (at - p.u) * 0.5f; p.present = known = true; break; }
        if (! known) peaks.push_back ({ at, 0.0f, true });
    }
}

float FrequencyScale::levelAt (float octave) const noexcept
{
    if (levels.size() < 2 || octave < kMinU || octave > kMaxU) return 0.0f;
    const float t = juce::jlimit (0.0f, (float) levels.size() - 1.001f, (octave - specU0) / specStep);
    const int i = (int) t;
    const float db = mix (levels[(size_t) i], levels[(size_t) i + 1], t - (float) i);
    const float ends = clamp01 ((octave - kMinU) / 0.3f) * clamp01 ((kMaxU - octave) / 0.3f);   // eases out at 20 Hz / 20 kHz
    return clamp01 (1.0f + (db - ceiling) / 36.0f) * ends;
}

const FrequencyScale::Peak* FrequencyScale::nearestPeak (float octave) const noexcept
{
    const Peak* best = nullptr;
    for (auto& p : peaks)
        if (p.present && (best == nullptr || std::abs (p.u - octave) < std::abs (best->u - octave))) best = &p;
    return best;
}

//==============================================================================
void FrequencyScale::paint (juce::Graphics& g)
{
    g.addTransform (juce::AffineTransform::translation (0.0f, topY).scaled (scale).translated (midX, 0.0f));
    const float edge = half - 22.0f;
    const float deep = juce::jmax (wSpec, wNotes, wDyn);
    const auto light = colour.interpolatedWith (juce::Colours::white, 0.45f);
    const juce::Colour ink (0xffdddbe3);

    // fine: a faint lens of light where the ruler is opened up
    if (const float a = wFine * (1.0f - wNotes); a > 0.01f)
    {
        juce::ColourGradient glow (juce::Colours::white.withAlpha (0.11f * a), 0.0f, 0.0f, juce::Colours::white.withAlpha (0.0f), 1.0f, 0.0f, true);
        glow.addColour (0.6, juce::Colours::white.withAlpha (0.06f * a));
        juce::FillType fill (glow);
        fill.transform = juce::AffineTransform::scale (104.0f, 40.0f).translated (0.0f, 16.0f);
        g.setFillType (fill);
        g.fillPath (ribbon (-110.0f, 110.0f, 1.0f, 56.0f));
    }

    const float top = juce::jmax (wSpec, wDyn);
    const float keyHeight = wNotes * (37.0f - 18.0f * top);
    if (wNotes > 0.004f) paintKeys (g, kRulerDepth, keyHeight, top);

    // the bracket: the band's true width, in every view
    const float xl = bracketX (-1), xr = bracketX (1), depth = mix (23.0f, kRulerDepth, deep);
    if (wBracket > 0.01f)
    {
        g.setColour (colour.withAlpha (wBracket * (mix (0.34f, 0.17f, juce::jmax (deep, wFine * 0.7f)) + 0.1f * wQ)));
        g.fillPath (ribbon (xl, xr, 2.0f, depth));
    }

    if (top > 0.004f) paintSpectrum (g, kRulerDepth, keyHeight, top, xl, xr);

    const float grips = clamp01 (juce::jmax (wRange, wQ, gripHover)) * wBracket;
    if (const float a = (1.0f - grips) * 0.75f * wBracket; a > 0.01f)
    {
        juce::Path ends;
        for (float x : { xl, xr }) { ends.startNewSubPath (place (x, 3.0f)); ends.lineTo (place (x, depth)); }
        g.setColour (light.withAlpha (a));
        g.strokePath (ends, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // ticks: finer ones surface as the ruler opens up; grouped by weight and opacity so a few strokes draw them all
    {
        juce::Path groups[2][5];
        for (const auto& t : ticks)
        {
            const float x = xAt (t.u);
            if (std::abs (x) > edge) continue;
            const float slope = slopeAt (t.u);
            float a = t.level == 0 ? 1.0f : (t.level == 1 ? 0.62f * clamp01 ((t.spacing * slope - 2.5f) / 4.0f)
                                                          : 0.5f * clamp01 ((t.spacing * slope - 4.0f) / 4.0f) * clamp01 ((slope - 95.0f) / 90.0f));
            a *= clamp01 ((half - 18.0f - std::abs (x)) / 60.0f) * (1.0f - wNotes);
            if (a < 0.07f) continue;
            const float shorter = 1.0f - 0.5f * wSpec;
            const float d0 = mix (7.0f, 3.0f, wSpec);
            const float d1 = d0 + (t.level == 0 ? 10.0f : (t.level == 1 ? 6.5f : 4.5f)) * shorter + wFine * 5.0f * bump (x / 70.0f);
            auto& p = groups[t.level == 0 ? 0 : 1][juce::jlimit (0, 4, juce::roundToInt (a * 5.0f) - 1)];
            p.startNewSubPath (place (x, d0));
            p.lineTo (place (x, d1));
        }
        for (int w = 0; w < 2; ++w)
            for (int i = 0; i < 5; ++i)
                if (! groups[w][i].isEmpty())
                {
                    g.setColour (ink.withAlpha ((float) (i + 1) * 0.2f));
                    g.strokePath (groups[w][i], juce::PathStrokeType (w == 0 ? 1.6f : 1.15f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
    }

    // figures, following the arch
    {
        const float dw = juce::jmax (wSpec, wNotes);
        const float d = 31.0f + 24.0f * dw + 4.0f * wFine * (1.0f - dw);
        for (const auto& l : labels)
        {
            if (l.weight < 0.02f) continue;
            const float x = xAt (l.u);
            const float a = l.weight * clamp01 ((half - 14.0f - std::abs (x)) / 50.0f) * clamp01 ((std::abs (x) - labelClearance (x) + 12.0f) / 14.0f);
            if (a < 0.02f) continue;
            const auto p = place (x, d);
            g.saveState();
            g.addTransform (juce::AffineTransform::rotation (x / radius).translated (p));
            g.setFont (fonts::medium (12.0f * 1.18f + 2.4f * wFine * (1.0f - wNotes) * bump (x / 70.0f)));
            g.setColour (juce::Colour (0xffbebcc6).withAlpha (a));
            g.drawText (l.text, juce::Rectangle<float> (-24.0f, -8.0f, 48.0f, 16.0f), juce::Justification::centred, false);
            g.restoreState();
        }
    }

    // marker
    {
        juce::Path m;
        m.startNewSubPath (place (0.0f, 1.0f));
        m.lineTo (place (0.0f, mix (20.0f, kRulerDepth, deep) + 6.0f * wFine * (1.0f - deep)));
        g.setColour (colour);
        g.strokePath (m, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // grips on the bracket's ends
    if (grips > 0.01f)
        for (int side : { -1, 1 })
        {
            const float x = side < 0 ? xl : xr;
            const bool hot = (side < 0 && (hover == Zone::qLow || drag == Zone::qLow)) || (side > 0 && (hover == Zone::qHigh || drag == Zone::qHigh));
            const float sx = 0.45f + 0.55f * grips + 0.12f * wQ + (hot ? 0.1f * gripHover : 0.0f);
            const float sy = 0.8f + 0.2f * grips + 0.1f * wQ;
            g.saveState();
            g.addTransform (juce::AffineTransform::scale (sx, sy).rotated (x / radius).translated (place (x, depth * 0.5f + 1.0f)));
            const juce::Rectangle<float> grip (-4.5f, -11.0f, 9.0f, 22.0f);
            g.setColour (juce::Colours::black.withAlpha (0.35f * grips));
            g.fillRoundedRectangle (grip.expanded (0.8f).translated (0.0f, 0.6f), 5.2f);
            g.setColour (juce::Colour (0xfff4f1f8).withAlpha (grips));
            g.fillRoundedRectangle (grip, 4.5f);
            g.setColour (colour.withAlpha (grips));
            g.fillRoundedRectangle (juce::Rectangle<float> (-0.9f, -5.0f, 1.8f, 10.0f), 0.9f);
            g.restoreState();
        }

    paintReadout (g);
}

void FrequencyScale::paintKeys (juce::Graphics& g, float depth, float keyHeight, float top)
{
    juce::ignoreUnused (top);
    const float edge = half - 22.0f, kt = depth - keyHeight, w = keyWidth;
    const float centre = keyPos (midiAt (u));
    auto fade = [&] (juce::Colour c)
    {
        juce::ColourGradient f (c.withAlpha (0.0f), -edge, 0.0f, c.withAlpha (0.0f), edge, 0.0f, false);
        f.addColour (0.13, c.withAlpha (wNotes));
        f.addColour (0.87, c.withAlpha (wNotes));
        return f;
    };

    const juce::Colour white (0xff94919d), dark (0xff17161a);
    g.setGradientFill (fade (white));
    g.fillPath (ribbon (-edge, edge, kt, depth));

    const int held = juce::roundToInt (midiAt (u));
    juce::Path seams, blacks, lit;
    for (int i = (int) std::ceil (centre - edge / w); (float) i <= centre + edge / w; ++i)
    {
        const float x = w * ((float) i - centre);
        seams.startNewSubPath (place (x, kt));
        seams.lineTo (place (x, depth));
    }
    const int first = (int) std::floor (midiAt (octaveAt (-edge - 30.0f))) - 1, last = (int) std::ceil (midiAt (octaveAt (edge + 30.0f))) + 1;
    bool litIsBlack = false;
    for (int n = first; n <= last; ++n)
    {
        const float x = w * (keyPos (n) - centre);
        if (std::abs (x) > edge - 6.0f) continue;
        const bool black = kBlack[pitchClass (n)];
        if (black)
        {
            const auto key = ribbon (x - w * 0.28f, x + w * 0.28f, kt, kt + keyHeight * 0.62f);
            if (n == held) { lit = key; litIsBlack = true; } else blacks.addPath (key);
        }
        else if (n == held) lit = ribbon (x - w * 0.5f + 0.5f, x + w * 0.5f - 0.5f, kt, depth);
    }
    if (! litIsBlack) { g.setColour (colour.withAlpha (wNotes)); g.fillPath (lit); }
    g.setGradientFill (fade (dark));
    g.strokePath (seams, juce::PathStrokeType (1.2f));
    g.fillPath (blacks);
    if (litIsBlack) { g.setColour (colour.withAlpha (wNotes)); g.fillPath (lit); }

    // C names while the keys are tall enough for them
    if (const float a = clamp01 ((keyHeight - 25.0f) / 9.0f); a > 0.02f)
    {
        g.setFont (fonts::semibold (11.0f));
        g.setColour (juce::Colour (0xff1a191d).withAlpha (a));
        for (int o = -1; o <= 10; ++o)
        {
            const float x = w * (keyPos (12 * (o + 1)) - centre);
            if (std::abs (x) > half - 46.0f || 12 * (o + 1) == held) continue;
            const auto p = place (x, depth - 7.0f);
            g.drawText ("C" + juce::String (o), juce::Rectangle<float> (20.0f, 11.0f).withCentre (p), juce::Justification::centred, false);
        }
    }
}

void FrequencyScale::paintSpectrum (juce::Graphics& g, float depth, float keyHeight, float top, float xl, float xr)
{
    const float edge = half - 22.0f, base = depth - keyHeight, height = (base - 10.0f) * top;
    auto heightAt = [&] (float x) { return juce::jmin (1.0f, levelAt (octaveAt (x)) + 0.04f) * height; };
    juce::Path line, area;
    constexpr float step = 3.0f;
    for (float x = -edge; x <= edge + 0.1f; x += step)
    {
        const auto p = place (x, base - heightAt (x));
        if (x <= -edge) line.startNewSubPath (p); else line.lineTo (p);
    }
    area = line;
    addArc (area, edge, -edge, base, false);
    area.closeSubPath();

    // grey outside the bracket (gone while only the band's dynamics are shown, dim while listening), the band's colour inside
    const float outside = wSpec * (1.0f - 0.72f * wListen);
    if (wBracket < 0.5f) { xl = xr = 0.0f; }
    auto gradient = [&] (juce::Colour in, juce::Colour out, float alpha)
    {
        const double w2 = 2.0 * edge;
        auto at = [&] (float x) { return juce::jlimit (0.0, 1.0, (double) (x + edge) / w2); };
        juce::ColourGradient c (out.withAlpha (0.0f), -edge, 0.0f, out.withAlpha (0.0f), edge, 0.0f, false);
        const auto o = out.withAlpha (outside * alpha), n = in.withAlpha (top * alpha);
        const double a = juce::jmax (0.1, at (xl - 5.0f)), b = juce::jmax (a + 0.001, at (xl + 5.0f));
        const double d = juce::jmin (0.9, at (xr + 5.0f)), e = juce::jmin (d - 0.001, at (xr - 5.0f));
        if (a > 0.101) c.addColour (0.1, o);
        if (xr - xl > 12.0f)
        {
            c.addColour (a, o);
            c.addColour (b, n);
            if (e > b) c.addColour (e, n);
            c.addColour (d, o);
        }
        if (d < 0.899) c.addColour (0.9, o);
        return c;
    };
    g.setGradientFill (gradient (colour, juce::Colour (0xff8d8b96), 0.6f));
    g.fillPath (area);
    g.setGradientFill (gradient (colour.interpolatedWith (juce::Colours::white, 0.6f), juce::Colour (0xffdcdae3), 1.0f));
    g.strokePath (line, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    for (const auto& p : peaks)
    {
        const float x = xAt (p.u);
        const float a = p.weight * wSpec * clamp01 ((half - 33.0f - std::abs (x)) / 50.0f) * (1.0f - (x < xl || x > xr ? 0.7f * wListen : 0.0f));
        if (a < 0.02f) continue;
        const float r = 1.9f + 1.1f * bump (x / 3.0f);
        g.setColour (juce::Colour (0xffe9e6f0).withAlpha (a));
        g.fillEllipse (juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (place (x, juce::jmin (base - 4.0f, base - heightAt (x) - 5.0f) < 2.5f ? 2.5f : base - heightAt (x) - 5.0f)));
    }
}

void FrequencyScale::paintReadout (juce::Graphics& g)
{
    if (entry != nullptr) return;
    const float hz = param.convertFrom0to1 (normValue), at = std::log2 (juce::jmax (1.0f, hz));   // the value itself, not the easing
    const auto font = fonts::semibold (14.0f * 1.16f);
    g.setFont (font);
    g.setColour (juce::Colours::white);
    const juce::Rectangle<float> row (-160.0f, kReadoutY - 9.0f, 320.0f, 18.0f);
    g.drawText (readoutText (hz, wFine > 0.5f), row.withRight (-8.0f), juce::Justification::centredRight, false);

    // on the right: what matters right now
    const auto tint = colour.interpolatedWith (juce::Colours::white, 0.48f);
    const auto right = row.withLeft (8.0f);
    auto text = [&] (const juce::String& s, float a)
    {
        if (a < 0.02f || s.isEmpty()) return;
        g.setColour (tint.withAlpha (juce::jmin (1.0f, a)));
        g.drawText (s, right, juce::Justification::centredLeft, false);
    };
    const float shown = juce::jlimit (0.0f, 1.0f, wBracket);
    text ("Q " + juce::String (qValue, qValue < 10.0f ? 2 : 1), wRange * (1.0f - wNotes * (1.0f - wQ)) * shown);
    if (wFine > 0.02f)
    {
        const float d = hz - from;
        const bool small = std::abs (d) < 9.95f;
        text ((std::abs (d) < 0.05f ? juce::String::fromUTF8 ("\xc2\xb1") + "0" : (d > 0.0f ? "+" : juce::String::fromUTF8 ("\xe2\x88\x92"))
                                                                  + digits (std::abs (d), small ? 1 : 0)) + " Hz", wFine * (1.0f - wNotes));
    }
    if (wSpec > 0.02f)
        if (const auto* p = nearestPeak (at); p != nullptr && std::abs (p->u - at) < 1.5f)
            text (std::abs (p->u - at) < 0.014f ? juce::String ("On a peak") : "Peak at " + readoutText (std::exp2 (p->u), false), wSpec * (1.0f - wNotes));
    text (pitchText (at), wNotes * (1.0f - wQ));
}

//==============================================================================
FrequencyScale::Zone FrequencyScale::zoneAt (juce::Point<float> pos) const
{
    const float x = (pos.x - midX) / scale, y = pos.y / scale - topY;
    const float depth = radius - std::hypot (x, radius - y), along = std::atan2 (x, radius - y) * radius;
    if (std::abs (along) > half || depth < -6.0f || depth > kHitDepth) return Zone::none;
    if (qEnabled && depth < 48.0f)
    {
        const float dl = std::abs (along - bracketX (-1)), dr = std::abs (along - bracketX (1));
        if (juce::jmin (dl, dr) < 11.0f) return dl < dr ? Zone::qLow : Zone::qHigh;
    }
    return Zone::ruler;
}

bool FrequencyScale::hitTest (int x, int y) { return drag != Zone::none || zoneAt ({ (float) x, (float) y }) != Zone::none; }

void FrequencyScale::mouseMove (const juce::MouseEvent& e)
{
    const auto z = e.eventComponent == this ? zoneAt (e.position) : Zone::none;
    if (z == hover) return;
    hover = z;
    setMouseCursor (z == Zone::qLow || z == Zone::qHigh ? juce::MouseCursor::LeftRightResizeCursor
                  : z == Zone::ruler ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
}

void FrequencyScale::mouseExit (const juce::MouseEvent&) { hover = Zone::none; }

void FrequencyScale::beginZone (Zone z)
{
    if (z == Zone::ruler) beginEdit();
    else if (z != Zone::none) qAttachment.beginGesture();
}

void FrequencyScale::endZone (Zone z)
{
    if (z == Zone::ruler) endEdit();
    else if (z != Zone::none)
    {
        qAttachment.endGesture();
        if (undo != nullptr) undo->setCurrentTransactionName (qParam.getName (48) + "  " + qParam.getCurrentValueAsText());
    }
}

void FrequencyScale::readDirection()
{
    flip = getDirection != nullptr && getDirection() == Direction::reversed ? -1.0f : 1.0f;
}

void FrequencyScale::endWheel()
{
    const auto z = wheelZone;
    wheelZone = Zone::none;
    endZone (z);
}

void FrequencyScale::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        showContextMenu ([this] (juce::PopupMenu& m)
        {
            m.addItem ("Enter value...", [safe = juce::Component::SafePointer<FrequencyScale> (this)] { if (safe != nullptr) safe->showEntry (Zone::ruler); });
        });
        return;
    }
    endWheel();
    const auto z = zoneAt (e.position);
    if (z == Zone::none) return;
    if (e.mods.isAltDown() || e.mods.isCommandDown())
    {
        if (z == Zone::ruler) { resetToDefault(); return; }
        qAttachment.setValueAsCompleteGesture (qParam.convertFrom0to1 (qParam.getDefaultValue()));
        return;
    }
    drag = z;
    lastPos = e.position;
    if (z == Zone::ruler) readDirection();
    beginZone (z);
    if (z != Zone::ruler) edited (Edit::q);
}

void FrequencyScale::mouseDrag (const juce::MouseEvent& e)
{
    if (drag == Zone::none) return;
    const float dx = (e.position.x - lastPos.x) / scale;
    lastPos = e.position;
    fineHeld = e.mods.isShiftDown();
    if (drag == Zone::ruler)
    {
        // like a tape under a fixed marker: pulling it right brings lower frequencies in (reversed: higher)
        if (! juce::exactlyEqual (dx, 0.0f)) nudge (-flip * dx / juce::jmax (1.0f, slopeAt (u)) * (fineHeld ? 0.35f : 1.0f), dx);
        return;
    }
    // the grip stays under the pointer; very narrow bands move a little slower so they stay controllable
    const float outward = (drag == Zone::qLow ? -dx : dx) * (fineHeld ? 0.2f : 1.0f);
    const float h = halfWidthOctaves (qValue);
    const float width = std::abs (xAt (u + (drag == Zone::qLow ? -h : h)));
    setQ (qForHalfWidth (h * std::exp (outward / juce::jmax (26.0f, width))));
}

void FrequencyScale::mouseUp (const juce::MouseEvent&)
{
    const auto z = drag;
    drag = Zone::none;
    fineHeld = false;
    if (moving) lastMove = now;
    if (edit != Edit::none) lastEdit = now;
    endZone (z);
}

void FrequencyScale::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu()) showEntry (zoneAt (e.position));
}

void FrequencyScale::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const auto z = zoneAt (e.position);
    if (z == Zone::none || drag != Zone::none) return;
    fineHeld = e.mods.isShiftDown();
    const float d = (std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : -w.deltaX) * (w.isReversed ? -1.0f : 1.0f);
    if (juce::exactlyEqual (d, 0.0f)) return;
    const float px = juce::jlimit (-21.0f, 21.0f, d * 180.0f) * (fineHeld ? 0.35f : 1.0f);

    // one scroll = one gesture (and one undo step), closed shortly after the last event
    const bool q2 = z != Zone::ruler;
    if (wheelZone == Zone::none || (wheelZone != Zone::ruler) != q2) { endWheel(); wheelZone = z; beginZone (z); readDirection(); }
    wheelUntil = now + 0.4;
    const float up = flip * px;   // towards higher frequencies
    if (q2) setQ (qValue * std::exp (px * 0.012f));
    else if (notes && ! fineHeld && std::abs (px) > 4.0f && ! w.isSmooth) nudge ((up > 0.0f ? 1.0f : -1.0f) / 12.0f, px);   // a notch = a semitone
    else nudge (up / juce::jmax (1.0f, slopeAt (u)), px);
}

void FrequencyScale::showEntry (Zone z)
{
    if (z == Zone::none) return;
    const bool forQ = z != Zone::ruler;
    auto& p = forQ ? qParam : param;
    entry = std::make_unique<juce::TextEditor>();
    auto& ed = *entry;
    addAndMakeVisible (ed);
    const auto& t = Theme::get();
    ed.setColour (juce::TextEditor::backgroundColourId, t.bg1);
    ed.setColour (juce::TextEditor::textColourId, t.text);
    ed.setColour (juce::TextEditor::outlineColourId, colour.withAlpha (0.7f));
    ed.setColour (juce::TextEditor::focusedOutlineColourId, colour);
    ed.setFont (fonts::semibold (12.0f));
    ed.setJustification (juce::Justification::centred);
    ed.setBounds (juce::Rectangle<float> (96.0f, 20.0f).withCentre ({ midX, (topY + kReadoutY) * scale }).toNearestInt());
    ed.setText (p.getCurrentValueAsText(), false);
    ed.setSelectAllWhenFocused (true);
    ed.selectAll();
    auto finish = [this, forQ] (bool apply)
    {
        if (entry == nullptr) return;
        entry->onFocusLost = nullptr;
        if (apply)
        {
            const auto text = entry->getText();
            if (forQ) { if (text.containsAnyOf ("0123456789")) qAttachment.setValueAsCompleteGesture (qParam.convertFrom0to1 (qParam.getValueForText (text))); }
            else if (params::parseHz (text) > 0.0f) setNormalisedAsGesture (param.getValueForText (text));
        }
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<FrequencyScale> (this)]
        {
            if (safe != nullptr) { safe->entry.reset(); safe->repaint(); }
        });
    };
    ed.onReturnKey = [finish] { finish (true); };
    ed.onEscapeKey = [finish] { finish (false); };
    ed.onFocusLost = [finish] { finish (true); };
    ed.grabKeyboardFocus();
    repaint();
}

} // namespace st
