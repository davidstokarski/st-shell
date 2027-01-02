#pragma once

namespace st
{

/** Pill toggle bound to a bool (or 2-state) parameter. */
class ToggleChip : public ParameterControl
{
public:
    ToggleChip (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& text, juce::Colour onColour = {});
    ~ToggleChip() override { letGo (wasOn); }

    void setText (const juce::String& t) { text = t; repaint(); }
    void setIcon (std::optional<icons::Icon> i) { icon = i; repaint(); }
    void setOnColour (juce::Colour c) { onColour = c; repaint(); }
    /** Inverted chips light up when the parameter is OFF (e.g. "bypass" displayed as "active"). */
    void setInverted (bool b) { inverted = b; repaint(); }
    /** For a listening switch ("Delta"): a click switches it as ever, pressed and held it is on until released (or until the window
        closes), and that is no step of the undo history. */
    void setPressAndHold (bool b) { pressAndHold = b; }
    /** Hardware-style grey button face (classic style). */
    void setGreyStyle (bool b) { grey = b; repaint(); }
    /** Text only with a small indicator light (footer style). */
    void setFlatStyle (bool b) { flat = b; repaint(); }
    bool isOn() const noexcept { return (normValue >= 0.5f) != inverted; }

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::String text;
    juce::Colour onColour;
    std::optional<icons::Icon> icon;
    bool inverted = false, grey = false, flat = false, pressAndHold = false, wasOn = false;
    double pressedAt = 0.0;
    void letGo (bool on);
};

//==============================================================================
/** Horizontal segmented selector for a choice parameter. */
class Segmented : public ParameterControl
{
public:
    Segmented (juce::RangedAudioParameter&, juce::UndoManager*, juce::StringArray labelsOverride = {});

    void setAccent (juce::Colour c) { accent = c; repaint(); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverIndex = -1; repaint(); }

private:
    juce::StringArray labels;
    juce::Colour accent;
    int hoverIndex = -1;
    int getNumChoices() const { return labels.size(); }
    int getIndex() const;
    int indexAt (juce::Point<float>) const;
};

//==============================================================================
/** Dropdown for choice parameters. Optionally supply a custom menu builder (e.g. categorised). */
class Dropdown : public ParameterControl
{
public:
    Dropdown (juce::RangedAudioParameter&, juce::UndoManager*);

    /** Return a menu whose item IDs are (choiceIndex + 1). */
    std::function<juce::PopupMenu (int currentIndex)> buildMenu;
    /** A list that is longer than the parameter's own: choices that came after a release have a parameter to themselves, for the
        released one's automation to stay right. `choose` makes one undo step of it. Repaint when that other parameter changes. */
    struct List
    {
        int size = 0;
        std::function<int()> current;
        std::function<juce::String (int)> name;
        std::function<void (int)> choose;
    };
    void setList (List l) { list = std::move (l); repaint(); }
    /** Optional caption drawn on the left in small caps. */
    void setCaption (const juce::String& c) { caption = c; repaint(); }
    void setAccent (juce::Colour c) { accent = c; repaint(); }
    void setLarge (bool b) { large = b; repaint(); }
    /** Show previous/next arrows inside the control. */
    void setShowArrows (bool b) { arrows = b; repaint(); }
    void setGreyStyle (bool b) { grey = b; repaint(); }
    /** Text only: "Caption  Value ▾" (footer style). */
    void setFlatStyle (bool b) { flat = b; repaint(); }
    /** Off for a choice that changes the latency: the host starts its delay compensation anew, never by a stray scroll. */
    void setTakesWheel (bool b) { wheel = b; }
    /** Draws a small glyph before the text, in the accent colour (a 14 px wide area; silk style). */
    void setGlyph (std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)> fn) { glyph = std::move (fn); repaint(); }

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    juce::String caption;
    juce::Colour accent;
    bool large = false, arrows = false, grey = false, flat = false, wheel = true;
    std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)> glyph;
    List list;
    int getIndex() const;
    int getNumChoices() const;
    juce::String getValueText() const;
    void choose (int index);
    void step (int delta);
    juce::Rectangle<float> leftArrow() const, rightArrow() const;
};

//==============================================================================
/** Draggable numeric readout (compact parameter editor). The knobs' gestures: double-click types, Cmd-click resets.

    Where its parameter is a modulation target, st::ModulationBinder makes it take modulation like a knob: drop a source on it, or
    right-click. The number stays at what is set; a bar below it shows how far modulation goes (drag the bar = depth), the dot on it
    where the value is now. */
class NumberBox : public ParameterControl, public juce::DragAndDropTarget, public ModulationZones
{
public:
    NumberBox (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& caption = {});

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { barHover = false; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    void setAccent (juce::Colour c) { accent = c; repaint(); }
    /** Text only: dim caption + value (footer style). */
    void setFlatStyle (bool b) { flat = b; repaint(); }

    int getNumModulationZones() const override { return 1; }
    juce::RangedAudioParameter* getModulationZoneParameter (int) const override { return &param; }
    void setModulationZoneBinding (int, Binding) override;
    void setModulationZoneHint (int, bool show, juce::Colour) override;
    juce::Point<float> getModulationZoneAnchor (int) const override { return { (float) getWidth() * 0.5f, getTextArea().getBottom() }; }
    juce::Rectangle<float> getModulationZoneBounds (int) const override { return getTextArea(); }
    /** The bar below the number while something is routed to it (local; empty = nothing is). */
    juce::Rectangle<float> getModulationBar() const;
    void mouseMove (const juce::MouseEvent&) override;
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override { dropHover = false; repaint(); }
    void itemDropped (const SourceDetails&) override;

protected:
    /** What it shows: the parameter's value, unless another one has its place for now. */
    virtual juce::String getValueText() const { return param.getCurrentValueAsText(); }

private:
    juce::String caption;
    juce::Colour accent;
    bool flat = false;
    ValueDrag drag;
    void showTextEntry();

    // modulation
    Binding modulation;
    ModulationDisplay mod;
    std::unique_ptr<FrameClock> modClock;
    ValueDrag depthDrag;
    float depthSign = 1.0f;
    bool barHover = false, dropHint = false, dropHover = false;
    juce::Colour dropColour;
    juce::Rectangle<float> getTextArea() const { return getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), juce::jmin (24.0f, (float) getHeight())); }
    juce::Rectangle<float> getModulationTrack() const;
    bool overModulationBar (juce::Point<float>) const;
    void updateModulation();
    void paintModulation (juce::Graphics&);
};

//==============================================================================
/** Icon (or icon + text) button not bound to a parameter. */
class IconButton : public juce::Button
{
public:
    IconButton (icons::Icon, const juce::String& tooltip = {});

    void setIcon (icons::Icon i) { icon = i; repaint(); }
    void setText (const juce::String& t) { text = t; repaint(); }
    void setOnColour (juce::Colour c) { onColour = c; repaint(); }
    void setDrawBackground (bool b) { drawBackground = b; repaint(); }
    /** Icon only, never a background (header style). */
    void setMinimal (bool b) { minimal = b; repaint(); }

    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    icons::Icon icon;
    juce::String text;
    juce::Colour onColour;
    bool drawBackground = false, minimal = false;
};

//==============================================================================
/** Small text button with ST styling (not bound to a parameter). */
class PillButton : public juce::Button
{
public:
    explicit PillButton (const juce::String& text) : juce::Button (text) {}
    void setOnColour (juce::Colour c) { onColour = c; repaint(); }
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    juce::Colour onColour;
};

//==============================================================================
/** Vertical fader with a pill cap (tone sliders). Bipolar parameters draw from the centre. The knobs' gestures. */
class Fader : public ParameterControl
{
public:
    Fader (juce::RangedAudioParameter&, juce::UndoManager*, const juce::String& caption = {});

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    juce::Rectangle<float> getCapBounds() const;

private:
    juce::String caption;
    ValueDrag drag;
    void showTextEntry();
    juce::Rectangle<float> getTrack() const;
};

//==============================================================================
/** Text-only button (header / footer): no box, brightens on hover. */
class FlatButton : public juce::Button
{
public:
    explicit FlatButton (const juce::String& text, const juce::String& tooltip = {});
    void setDropdownArrow (bool b) { arrow = b; repaint(); }
    void setFontHeight (float h) { fontHeight = h; repaint(); }
    void setDimmedText (const juce::String& prefix, const juce::String& suffix = {}) { dimPrefix = prefix; dimSuffix = suffix; repaint(); }
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;

private:
    bool arrow = false;
    float fontHeight = 13.5f;
    juce::String dimPrefix, dimSuffix;
};

} // namespace st
