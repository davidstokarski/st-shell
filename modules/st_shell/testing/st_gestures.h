#pragma once

// The family's gestures, checked on a real editor: double-click types a value, Cmd-click (Ctrl on Windows) resets.
//   st::testing::checkGestures (*editor, [] (bool ok, const juce::String& what) { check (ok, what); });
#include "st_test_app.h"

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

/** Notches of the wheel as they come from the system: through the window, which has to be on the desktop, and with the resting mouse
    reported again after each, a pixel off. `frame` runs in between. The real pointer stays where it is. */
inline void turnWheel (juce::Component& window, juce::Component& c, juce::Point<float> p, int notches, int mods, const std::function<void()>& frame)
{
    const juce::ScopedValueSetter<juce::ModifierKeys> keys (juce::ModifierKeys::currentModifiers, juce::ModifierKeys (mods));
    const auto place = window.getLocalPoint (&c, p);
    for (int i = 0; i < notches; ++i)
    {
        window.getPeer()->handleMouseWheel (juce::MouseInputSource::InputSourceType::mouse, place.translated ((float) (i % 3) - 1.0f, 0.0f),
                                            juce::Time::currentTimeMillis(), { 0.0f, 0.25f, false, false, false });
        pumpMessages (0.005);
        frame();
    }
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

/** A field that is opened and left as it is, and one that is emptied, change nothing. The value is one its text rounds. */
inline void checkUntouchedField (juce::Component& c, juce::Point<float> p, juce::RangedAudioParameter& prm, const std::function<void (bool, const juce::String&)>& report)
{
    const float before = prm.getValue();
    for (const bool emptied : { false, true })
    {
        prm.setValueNotifyingHost (prm.convertTo0to1 (prm.convertFrom0to1 (0.33337f)));
        const float exact = prm.getValue();
        doubleClick (c, p);
        auto* field = openField (c);
        report (field != nullptr, prm.getName (64) + ": a text field");
        if (field == nullptr) break;
        if (emptied) field->setText ({}, false);
        if (field->onReturnKey) field->onReturnKey();
        report (juce::exactlyEqual (prm.getValue(), exact), prm.getName (64) + (emptied ? ": an emptied" : ": an untouched") + " field changes nothing");
    }
    prm.setValueNotifyingHost (before);
}

/** Every knob, number box, fader and frequency scale below `root`, with the place that takes the mouse. Returns how many there are. */
inline int forEachValue (juce::Component& root, const std::function<void (juce::Component&, juce::Point<float>, juce::RangedAudioParameter&)>& visit)
{
    const auto middle = root.getLocalBounds().toFloat().getCentre();
    if (auto* k = dynamic_cast<Knob*> (&root))                { visit (*k, k->getDialBounds().getCentre(), k->getParameter()); return 1; }
    if (auto* box = dynamic_cast<NumberBox*> (&root))         { visit (*box, middle, box->getParameter()); return 1; }
    if (auto* f = dynamic_cast<Fader*> (&root))               { visit (*f, middle, f->getParameter()); return 1; }
    if (auto* scale = dynamic_cast<FrequencyScale*> (&root))  { visit (*scale, middle, scale->getParameter()); return 1; }
    int n = 0;
    for (auto* child : juce::Array<juce::Component*> (root.getChildren())) n += forEachValue (*child, visit);
    return n;
}

inline int checkGestures (juce::Component& root, const std::function<void (bool, const juce::String&)>& report)
{
    return forEachValue (root, [&] (juce::Component& c, juce::Point<float> p, juce::RangedAudioParameter& prm) { checkGesturesAt (c, p, prm, report); });
}

inline int checkUntouchedFields (juce::Component& root, const std::function<void (bool, const juce::String&)>& report)
{
    return forEachValue (root, [&] (juce::Component& c, juce::Point<float> p, juce::RangedAudioParameter& prm) { checkUntouchedField (c, p, prm, report); });
}
} // namespace st::testing
