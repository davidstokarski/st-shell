#pragma once

// A plug-in's card in the multiview (st::CardView), checked and drawn at every size it is shown in.
//   st::testing::checkCard (processor, [] (bool ok, const juce::String& what) { check (ok, what); });
//   st::testing::shootCard (processor, folder.getChildFile ("card.png"));
// With ST_CARD_SHOTS=<folder> in the environment, checkCard also writes a sheet of the card as it is and with a few of the
// factory presets, with something playing.
#include "st_gestures.h"

namespace st::testing
{
/** Sizes a card is shown in: small in a crowded row, small in the small mode, narrow and wide closed ones, crowded and full open ones. */
inline const std::vector<juce::Rectangle<int>>& cardSizes()
{
    static const std::vector<juce::Rectangle<int>> sizes { { 96, 116 }, { 112, 56 }, { 170, 116 }, { 300, 116 }, { 480, 148 }, { 680, 148 } };
    return sizes;
}

/** Runs the card's animation for a moment, `feed` before every step (audio, so that it has something to show). */
inline void runCard (CardView& c, int steps = 30, const std::function<void()>& feed = {})
{
    for (int i = 0; i < steps; ++i) { if (feed) feed(); c.tick (1.0 / 30.0); }
}

/** Every size on one sheet, at 2x. */
inline void shootCard (ProcessorBase& p, const juce::File& file, const std::function<void()>& feed = {})
{
    const auto& t = Theme::get();
    const auto info = p.getCard();
    const auto glyph = juce::Drawable::parseSVGPath (info.glyph);
    juce::Image sheet (juce::Image::ARGB, 2 * 1212, 2 * 336, true);
    juce::Graphics g (sheet);
    g.addTransform (juce::AffineTransform::scale (2.0f));
    g.fillAll (t.bg0);
    int x = 12, y = 12;
    for (auto& s : cardSizes())
    {
        auto strip = p.createStripView();
        auto* card = dynamic_cast<CardView*> (strip.get());
        if (card == nullptr) return;
        card->setSize (s.getWidth(), s.getHeight());
        runCard (*card, 40, feed);
        if (s.getHeight() == CardView::openHeight && y < 100) { x = 12; y = 160; }
        const auto r = s.withPosition (x, y).toFloat();
        {
            const juce::Graphics::ScopedSaveState state (g);
            juce::Path shape;
            shape.addRoundedRectangle (r, 12.0f);
            g.reduceClipRegion (shape);
            g.setGradientFill (juce::ColourGradient (t.bg1.interpolatedWith (t.displayTop, 0.75f), 0.0f, r.getY(), t.bg1, 0.0f, r.getBottom(), false));
            g.fillRect (r);
            g.addTransform (juce::AffineTransform::translation (r.getPosition()));
            card->paintEntireComponent (g, true);
        }
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.drawRoundedRectangle (r.reduced (0.5f), 11.5f, 1.0f);
        card::glyph (g, glyph, { r.getX() + 9.0f, r.getY() + 7.0f, 16.0f, 16.0f }, t.silkMark);
        g.setFont (fonts::semibold (12.0f));
        g.drawText (info.name, juce::Rectangle<float> (r.getX() + 30.0f, r.getY() + 6.0f, 80.0f, 18.0f), juce::Justification::centredLeft, false);
        x += s.getWidth() + 14;
    }
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (sheet, out);
}
/** A bar of something to look at: a kick and a snare, a bass, a voice-like tone that slides, hiss. */
struct CardSound
{
    explicit CardSound (ProcessorBase& p) : proc (p), rate (p.getSampleRate() > 0.0 ? p.getSampleRate() : 48000.0)
    {
        buffer.setSize (juce::jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), 512);
        p.prepareToPlay (rate, buffer.getNumSamples());
    }

    void play (double seconds)
    {
        for (int blocks = juce::jmax (1, juce::roundToInt (seconds * rate / buffer.getNumSamples())); --blocks >= 0;)
        {
            buffer.clear();
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const double t = time, beat = std::fmod (t, 0.5), note = std::fmod (t, 1.7);
                const double pitch = 220.0 * std::pow (2.0, std::floor (std::fmod (t / 0.425, 4.0)) * 2.0 / 12.0) * (1.0 + 0.012 * std::sin (t * 34.0));
                voice = std::fmod (voice + pitch / rate, 1.0);
                double x = 0.55 * std::sin (6.2832 * (52.0 * beat + 6.0 * (1.0 - std::exp (-beat * 40.0)))) * std::exp (-beat * 9.0);
                const double hiss = random.nextDouble() * 2.0 - 1.0;
                x += std::fmod (t, 1.0) >= 0.5 ? 0.35 * hiss * std::exp (-beat * 18.0) : 0.0;
                for (int k = 1; k < 24; ++k) x += note < 1.4 ? 0.16 / k * (k % 5 == 3 ? 1.8 : 1.0) * std::sin (6.2832 * k * voice) : 0.0;
                x += 0.12 * std::sin (6.2832 * 73.4 * t) + 0.012 * hiss;
                for (int c = 0; c < buffer.getNumChannels(); ++c) buffer.setSample (c, i, (float) (0.6 * x));
                time += 1.0 / rate;
            }
            midi.clear();
            proc.processBlock (buffer, midi);
        }
    }

    ProcessorBase& proc;
    double rate, time = 0.0, voice = 0.0;
    juce::AudioBuffer<float> buffer;
    juce::MidiBuffer midi;
    juce::Random random { 5 };
};

inline void checkCard (ProcessorBase& p, const std::function<void (bool, const juce::String&)>& report)
{
    const auto info = p.getCard();
    report (info.name.isNotEmpty() && ! juce::Drawable::parseSVGPath (info.glyph).isEmpty(), "card: has a name and a glyph (" + info.name + ")");
    auto strip = p.createStripView();
    auto* card = dynamic_cast<CardView*> (strip.get());
    report (card != nullptr, "card: is a CardView");
    if (card == nullptr) return;

    bool drawn = true;
    for (auto& s : cardSizes())
    {
        card->setSize (s.getWidth(), s.getHeight());
        runCard (*card, 3);
        const auto image = card->createComponentSnapshot (card->getLocalBounds(), true, 1.0f);
        int inked = 0;
        for (int y = 0; y < image.getHeight(); y += 2) for (int x = 0; x < image.getWidth(); x += 2) inked += image.getPixelAt (x, y).getAlpha() > 60 ? 1 : 0;
        drawn = drawn && inked > 40;
    }
    report (drawn, "card: draws something at every size");

    card->setSize (680, 148);
    runCard (*card, 3);
    const int numKnobs = card->getNumKnobs();
    bool inside = numKnobs > 0, turns = numKnobs > 0;
    for (int i = 0; i < card->getNumKnobs(); ++i)
    {
        auto* k = card->getKnob (i);
        inside = inside && k->isVisible() && card->getLocalBounds().contains (k->getBounds());
        auto& prm = k->getParameter();
        const float before = prm.getValue();
        const float dy = before > 0.5f ? 40.0f : -40.0f;
        const auto at = k->getLocalBounds().toFloat().getCentre();
        const auto down = mouseEvent (*k, at);
        k->mouseDown (down);
        k->mouseDrag (down.withNewPosition (at.translated (0.0f, 0.5f * dy)));
        k->mouseDrag (down.withNewPosition (at.translated (0.0f, dy)));
        k->mouseUp (down.withNewPosition (at.translated (0.0f, dy)));
        const bool moved = std::abs (prm.getValue() - before) > 1.0e-4f;
        if (! moved) report (false, "card: the knob " + k->getTitle() + " turns");
        turns = turns && moved;
        prm.setValueNotifyingHost (before);
    }
    report (inside && turns, "card: " + juce::String (numKnobs) + " knobs, all in view, all turn");

    // every handle that drags something follows the pointer
    bool follow = true;
    const int numHandles = (int) card->getHandlesNow().size();
    for (int i = 0; i < numHandles; ++i)
    {
        const auto h = card->getHandlesNow()[(size_t) i];
        if (h.x == nullptr && h.y == nullptr) continue;
        const float x0 = h.x != nullptr ? h.x->getValue() : 0.0f, y0 = h.y != nullptr ? h.y->getValue() : 0.0f;
        const auto at = h.area.getCentre();
        const auto down = mouseEvent (*card, at);
        card->mouseDown (down);
        const auto to = at.translated (at.x > 200.0f ? -14.0f : 14.0f, at.y > 74.0f ? -12.0f : 12.0f);
        card->mouseDrag (down.withNewPosition (to));
        const auto now = card->getHandlesNow();
        if (i < (int) now.size())
        {
            const auto got = now[(size_t) i].area.getCentre();
            const bool ok = (h.x == nullptr || std::abs (got.x - to.x) < 3.0f) && (h.y == nullptr || std::abs (got.y - to.y) < 3.0f);
            if (! ok) report (false, "card: the handle " + h.name + " follows the pointer (" + juce::String (got.x - to.x, 1) + ", " + juce::String (got.y - to.y, 1) + " px off)");
            follow = follow && ok;
        }
        card->mouseUp (down.withNewPosition (to));
        if (h.x != nullptr) h.x->setValueNotifyingHost (x0);
        if (h.y != nullptr) h.y->setValueNotifyingHost (y0);
        runCard (*card, 2);
    }
    report (follow, "card: its handles follow the pointer (" + juce::String (numHandles) + ")");

    // the power button's way in, as other ST plug-ins use it
    auto& registry = InstanceRegistry::get();
    for (auto& i : registry.getAllInstances())
        if (i.uid == p.getInstanceUid() && p.getCardBypass() != nullptr)
        {
            const int before = registry.getBypass (i);
            registry.setBypass (i, before != 1);
            const int after = registry.getBypass (i);
            registry.setBypass (i, before == 1);
            report (before >= 0 && after == 1 - before && registry.getBypass (i) == before, "card: the power button bypasses");
        }

    if (const auto folder = juce::SystemStats::getEnvironmentVariable ("ST_CARD_SHOTS", {}); folder.isNotEmpty())
    {
        juce::MemoryBlock state;
        p.getStateInformation (state);
        CardSound sound (p);
        sound.play (3.0);
        auto shoot = [&] (const juce::String& name) { shootCard (p, juce::File (folder).getChildFile (info.name + " " + name + ".png"), [&sound] { sound.play (1.0 / 30.0); }); };
        shoot ("0");
        const int n = (int) p.presets.getPresets().size();
        for (int i = 1; i <= 3; ++i)
            if (const int preset = i * n / 4; preset > 0 && preset < n)
            {
                p.presets.loadPreset (preset);
                sound.play (3.0);
                shoot (juce::String (i));
            }
        p.setStateInformation (state.getData(), (int) state.getSize());
    }
}
} // namespace st::testing
