#pragma once

// The family's gestures, checked on a real editor: double-click types a value, Cmd-click (Ctrl on Windows) resets.
//   st::testing::checkGestures (*editor, [] (bool ok, const juce::String& what) { check (ok, what); });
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
} // namespace st::testing
