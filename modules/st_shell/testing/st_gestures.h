#pragma once

// The family's gestures, checked on a real editor: double-click types a value, Cmd-click (Ctrl on Windows) resets.
//   st::testing::checkGestures (*editor, [] (bool ok, const juce::String& what) { check (ok, what); });
// The wheel under a mouse at rest: what it turns may move away, and it has to stay with it.
//   st::testing::checkWheel (processor, *editor, nextFrame, report);
#include <st_shell/st_shell.h>

namespace st::testing
{
inline juce::MouseEvent mouseEvent (juce::Component& c, juce::Point<float> p, int clicks = 1, int extraMods = 0)
{
    const auto now = juce::Time::getCurrentTime();
    return { juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | extraMods),
             0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, p, now, clicks, false };
}

inline void click (juce::Component& c, juce::Point<float> p, int extraMods = 0)
{
    const auto e = mouseEvent (c, p, 1, extraMods);
    c.mouseDown (e);
    c.mouseUp (e);
}

inline void doubleClick (juce::Component& c, juce::Point<float> p)
{
    click (c, p);
    const auto e = mouseEvent (c, p, 2);
    c.mouseDown (e);
    c.mouseUp (e);
    c.mouseDoubleClick (e);
}

/** The open text field of a control, or nullptr. */
inline juce::TextEditor* openField (juce::Component& c)
{
    for (auto* child : c.getChildren())
        if (auto* ed = dynamic_cast<juce::TextEditor*> (child)) return ed;
    return nullptr;
}

/** One value: `p` is where the pointer goes, `prm` what it edits. Leaves the parameter as it was. A reset goes to the control's own
    reset value (ParameterControl::getResetValue) if it has one. */
inline void checkGesturesAt (juce::Component& c, juce::Point<float> p, juce::RangedAudioParameter& prm, const std::function<void (bool, const juce::String&)>& report)
{
    const auto name = prm.getName (64);
    auto* control = dynamic_cast<ParameterControl*> (&c);
    const bool own = control != nullptr && &control->getParameter() == &prm && control->getResetValue != nullptr;
    const float before = prm.getValue(), def = own ? prm.convertTo0to1 (control->getResetValue()) : prm.getDefaultValue(), away = def > 0.5f ? 0.23f : 0.77f;

    prm.setValueNotifyingHost (away);
    click (c, p, juce::ModifierKeys::commandModifier);
    report (std::abs (prm.getValue() - def) < 1.0e-4f, name + ": Cmd-click resets");

    prm.setValueNotifyingHost (def);
    doubleClick (c, p);
    auto* field = openField (c);
    report (field != nullptr && std::abs (prm.getValue() - def) < 1.0e-4f, name + ": double-click opens a text field and changes nothing");
    if (field != nullptr)
    {
        const auto text = prm.getText (prm.convertTo0to1 (prm.convertFrom0to1 (away)), 32);
        field->setText (text, false);
        if (field->onReturnKey) field->onReturnKey();
        report (std::abs (prm.getValue() - prm.convertTo0to1 (prm.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, prm.getValueForText (text))))) < 1.0e-4f
                    && std::abs (prm.getValue() - def) > 1.0e-3f, name + ": the typed value (" + text + ") is set");
    }
    prm.setValueNotifyingHost (before);
}

/** Every knob, number box, fader and frequency scale below `root`. Returns how many it tried. */
inline int checkGestures (juce::Component& root, const std::function<void (bool, const juce::String&)>& report)
{
    int n = 0;
    if (auto* k = dynamic_cast<Knob*> (&root))             { checkGesturesAt (*k, k->getDialBounds().getCentre(), k->getParameter(), report); ++n; }
    else if (auto* box = dynamic_cast<NumberBox*> (&root)) { checkGesturesAt (*box, box->getLocalBounds().toFloat().getCentre(), box->getParameter(), report); ++n; }
    else if (auto* f = dynamic_cast<Fader*> (&root))       { checkGesturesAt (*f, f->getLocalBounds().toFloat().getCentre(), f->getParameter(), report); ++n; }
    else if (auto* s = dynamic_cast<FrequencyScale*> (&root)) { checkGesturesAt (*s, s->getLocalBounds().toFloat().getCentre(), s->getParameter(), report); ++n; }
    else
        for (auto* child : juce::Array<juce::Component*> (root.getChildren())) n += checkGestures (*child, report);
    return n;
}

/** Turns the wheel over a place of `c` as the system reports it: through the window, which has to be on the desktop, so that JUCE looks
    for what is under the pointer and tells it the resting mouse once more after every event. A hand is never quite still, and neither is
    the place. `frame` handles the waiting messages and makes the next picture. */
inline void turnWheel (juce::Component& c, juce::Point<float> at, int notches, const std::function<void()>& frame, int mods = 0, float up = 0.25f)
{
    const juce::ScopedValueSetter<juce::ModifierKeys> keys (juce::ModifierKeys::currentModifiers, juce::ModifierKeys (mods));
    juce::Component::SafePointer<juce::Component> window (&c.getPeer()->getComponent());
    const auto place = window->getLocalPoint (&c, at);
    for (int i = 0; i < notches && window != nullptr; ++i)
    {
        window->getPeer()->handleMouseWheel (juce::MouseInputSource::InputSourceType::mouse, place.translated ((float) (i % 3) - 1.0f, 0.0f),
                                             juce::Time::currentTimeMillis(), { 0.0f, up, false, false, false });
        frame();
    }
}

/** 60 notches over every control of a parameter that can be seen in `window`: all of them reach what the first one turned, and nothing
    else. Leaves the parameters as they were. Returns how many controls took the wheel. */
inline int checkWheel (juce::AudioProcessor& p, juce::Component& window, const std::function<void()>& frame, const std::function<void (bool, const juce::String&)>& report, int mods = 0)
{
    juce::Array<juce::Component::SafePointer<juce::Component>> all, controls;
    all.add (&window);
    while (! all.isEmpty())
    {
        const auto c = all.removeAndReturn (0);
        if (! c->isShowing()) continue;
        if (dynamic_cast<ParameterControl*> (c.getComponent()) != nullptr) controls.add (c);
        for (auto* child : c->getChildren()) all.add (child);
    }
    const auto& params = p.getParameters();
    auto values = [&] { std::vector<float> v; for (auto* a : params) v.push_back (a->getValue()); return v; };
    auto changed = [&] (const std::vector<float>& before) { juce::Array<int> c; for (int i = 0; i < params.size(); ++i) if (! juce::approximatelyEqual (params[i]->getValue(), before[(size_t) i])) c.add (i); return c; };
    int count = 0;
    for (auto& c : controls)
    {
        if (c == nullptr || ! c->isShowing()) continue;
        juce::Array<juce::Point<float>> places;
        for (float y : { 0.5f, 0.2f, 0.8f }) for (float x : { 0.5f, 0.2f, 0.8f }) places.add ({ x * (float) c->getWidth(), y * (float) c->getHeight() });
        const auto before = values();
        for (auto at : places)
        {
            const auto place = window.getLocalPoint (c.getComponent(), at);
            if (window.getComponentAt (place) != c.getComponent()) continue;
            const float up = dynamic_cast<ParameterControl&> (*c).getNormalised() < 0.5f ? 0.25f : -0.25f;
            turnWheel (window, place, 1, frame, mods, up);
            const auto first = changed (before);
            if (first.isEmpty()) break;
            ++count;
            auto& a = *dynamic_cast<juce::RangedAudioParameter*> (params[first[0]]);
            const bool rises = a.getValue() > before[(size_t) first[0]];
            turnWheel (window, place, 59, frame, mods, up);
            juce::StringArray others;
            for (int i : changed (before)) if (! first.contains (i)) others.add (params[i]->getName (64));
            float to = before[(size_t) first[0]];
            const float notch = (rises ? 1.0f : -1.0f) * ((mods & juce::ModifierKeys::shiftModifier) != 0 ? feel::wheelFine : 1.0f);
            for (int i = 0; i < 60; ++i) to = feel::wheelTarget (a, to, notch);
            // (some take larger steps of their own, and some lists end early: there one more changes nothing)
            bool there = (rises ? 1.0f : -1.0f) * (a.getValue() - a.convertTo0to1 (a.convertFrom0to1 (to))) > -0.004f;
            if (const float end = a.getValue(); ! there && c != nullptr && dynamic_cast<juce::AudioParameterChoice*> (&a) != nullptr)
            {
                c->mouseWheelMove (mouseEvent (*c, at, 1, mods), { 0.0f, up, false, false, false });
                there = juce::approximatelyEqual (a.getValue(), end);
            }
            report (there && others.isEmpty(), "60 notches over " + a.getName (64) + ": " + a.getCurrentValueAsText() + " of " + a.getText (to, 64) + (others.isEmpty() ? juce::String() : ", and " + others.joinIntoString (", ") + " too"));
            break;
        }
        for (int i = 0; i < params.size(); ++i) if (! juce::approximatelyEqual (params[i]->getValue(), before[(size_t) i])) params[i]->setValueNotifyingHost (before[(size_t) i]);
        for (int i = 0; i < 20; ++i) frame();
    }
    return count;
}
} // namespace st::testing
