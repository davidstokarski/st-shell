#pragma once

namespace st
{

// st::ModulationDisplay (what a knob shows for modulation) lives in mod/ModTypes.h.

/** A small text field opened over a control to type its value. Return or a click anywhere else applies, Escape cancels; a text
    that was not touched changes nothing. One field is open at a time. Keep it as a member of the control it belongs to. */
class ValueEntry
{
public:
    /** `apply` gets what was typed; params::readValue says what it means. The field can be dressed differently after this. */
    juce::TextEditor& open (juce::Component& owner, juce::Rectangle<int> area, const juce::String& text, std::function<void (const juce::String&)> apply);
    bool isOpen() const noexcept;
    /** Takes the field away at once; a text that was typed in it still counts. For the start of another gesture. */
    void close();
    /** The same for whichever field is open, except one over `notOf`: what was typed there becomes an undo step before the next
        gesture begins one. */
    static void closeAny (const juce::Component* notOf = nullptr);

private:
    struct Field;
    std::shared_ptr<Field> field;
};

/** The gestures of a control on a parameter. Each is one undo step, named after the parameter and its new value ("Threshold
    -6.00 dB"), and with the processor's own history (StateUndoManager) it is in there as soon as it ends. `undo` may be null. */
namespace gesture
{
    void begin (juce::ParameterAttachment&, juce::UndoManager* undo);
    void end (juce::RangedAudioParameter&, juce::ParameterAttachment&, juce::UndoManager* undo);
    /** A whole gesture to a value (0..1). Without a change, or when it is not a number, nothing happens and no step begins. */
    bool set (juce::RangedAudioParameter&, juce::ParameterAttachment&, juce::UndoManager* undo, float normalised);
    /** Writes what changed into the history and names the step. `shown` is the parameter whose value the name tells, if it is another. */
    void nameStep (juce::RangedAudioParameter&, juce::UndoManager* undo, juce::RangedAudioParameter* shown = nullptr);
}

/** The menu of a right-click on anything that sets a parameter: its name, `addItems`, reset, and what the host adds. Controls have it
    (ParameterControl::showContextMenu); a handle that a display draws itself calls this, so that it answers the same. */
void showParameterMenu (juce::Component& over, juce::RangedAudioParameter&, std::function<void()> reset, const std::function<void (juce::PopupMenu&)>& addItems = {});

/** Base for controls bound directly to a host parameter (gestures, undo, host context menu). */
class ParameterControl : public juce::Component, public juce::SettableTooltipClient
{
public:
    ParameterControl (juce::RangedAudioParameter&, juce::UndoManager* = nullptr);
    ~ParameterControl() override { endEdit(); }        // (the window can close in the middle of a drag)

    juce::RangedAudioParameter& getParameter() noexcept { return param; }
    float getNormalised() const noexcept { return normValue; }

    /** Optional: called on right-click before the host/context menu is shown so owners can add items. */
    std::function<void (juce::PopupMenu&)> extendContextMenu;
    /** Optional: the plain value a reset goes to (unset = the parameter's default). */
    std::function<float()> getResetValue;

protected:
    juce::RangedAudioParameter& param;
    juce::UndoManager* undo;
    juce::ParameterAttachment attachment;
    float normValue = 0.0f;
    bool gestureActive = false;

    void beginEdit();
    void setNormalisedDuringEdit (float);
    void endEdit();
    void setNormalisedAsGesture (float);
    virtual void resetToDefault();
    /** Types the value in a field over `area`. */
    void openValueEntry (juce::Rectangle<int> area);
    ValueEntry valueEntry;
    /** The wheel over the control: turns the parameter (or another one of the control, such as a ring's). Nothing during a drag. */
    bool turnWheel (juce::RangedAudioParameter&, const juce::MouseEvent&, const juce::MouseWheelDetails&);
    WheelTurn wheelTurn;
    void showContextMenu (std::function<void (juce::PopupMenu&)> addOwnItems);
    /** The same menu for another parameter of the control (the ring of a knob). */
    void showContextMenuFor (juce::RangedAudioParameter&, std::function<void (juce::PopupMenu&)> addOwnItems,
                             std::function<void (juce::PopupMenu&)> extend, std::function<void()> reset);

    virtual void valueChanged() { repaint(); }
    /** Just before the control writes a value of its own (0..1): each move of a drag (gestureActive), something typed, a reset. Not for a
        press. False = don't write it: there is nothing to change, or it is done already. */
    virtual bool aboutToSet (float normalised) { juce::ignoreUnused (normalised); return true; }
    /** Writes the edit that just ended into the undo history and names the step after the parameter and its new value. */
    void nameUndoStep();
    void nameUndoStep (juce::RangedAudioParameter&);

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParameterControl)
};

//==============================================================================
/** The ST rotary control.

    Drag vertically (shift = fine), double-click types a value, cmd-click (ctrl on Windows)
    or alt-click resets, mouse wheel nudges, right-click gives the host + ST menu. How fast: Gestures.h.

    Modulation: drop target for modulation sources dragged from st::ModulationPanel
    (wired by st::ModulationBinder through onModulationDropped).

    Look::dial is a knob with two full controls: the middle edits the main parameter, the ring around it the rim
    parameter (setRimParameter). Every gesture (drag, fine drag, wheel, double-click, Cmd-click, alt-click, typed
    value, right-click menu, modulation drop and depth) acts on the part under the pointer, and so do the two
    halves of the caption "Middle / Ring".
*/
class Knob : public ParameterControl, public juce::DragAndDropTarget, public ModulationZones
{
public:
    enum class Size { large, medium, small, mini };
    /** classic = matte grey disc with white crescent; ringed = adds the coloured rim (hero controls);
        arc = dark disc with a thin value arc in the knob colour (band controls). With
        setRecessed (true) an arc knob sits in a dark well; the gap between well and disc is the rim zone.
        flat = like arc (same geometry, well and rim), drawn as a flat dark disc with a thin track ring that is open
        at the bottom (the travel), for controls on translucent glass (floating band controls). */
    /*  glass = flat's geometry for frosted panels: a dark face with a thin open outline and the value arc just
        inside it; the range rim is drawn in the knob's own colour with a white marker at its end. */
    /*  dial = glass with a second control around it, see above. The ring is drawn by RimStyle::ticks or ::mark, and
        modulation as thin arcs outside: the outermost for the middle, the one just inside it for the ring. */
    enum class Look { classic, ringed, arc, flat, glass, dial };

    Knob (juce::RangedAudioParameter&, juce::UndoManager* = nullptr, const juce::String& label = {});

    /** Gestures of every knob, fader and number box in this plugin binary. true (the family's way): double-click types
        a value, Cmd-click (Ctrl on Windows) resets. false swaps the two. Alt-click always resets. */
    static void setDoubleClickEntersValue (bool b) noexcept { doubleClickEntersValue() = b; }
    static bool& doubleClickEntersValue() noexcept { static bool b = true; return b; }
    ~Knob() override;

    void setLabel (const juce::String& l) { label = l; repaint(); }
    void setColour (juce::Colour c) { colour = c; repaint(); }
    void setBipolar (bool b) { bipolar = b; repaint(); }
    void setSize (Size s) { size = s; repaint(); }
    void setLook (Look l) { look = l; repaint(); }
    void setRecessed (bool r) { recessed = r; repaint(); }
    /** The lowest part of the travel (`share` of it) edits a second parameter, which continues the main one below its minimum: a
        release of 5..2500 ms and one of 0.1..5 ms. The main one's own range and the values saved with it stay what they are. The
        second one counts while the main one is at its minimum and the second below its own maximum; params::joinedValue says what the
        two are worth, also to the sound. Drag and wheel run through the joint, and everything else (text, typed value, reset, undo)
        takes both for one value. A reset takes the second to its default, which should be its maximum. nullptr = none. */
    void setLowerRange (juce::RangedAudioParameter* low, float share = 0.12f);
    /** The value both parameters make, and the text for it (valueToText gets that value too). */
    float getPlainValue() const;
    juce::String getValueText() const;
    /** Where the dial stands, 0..1 of its travel: what a subclass draws instead of getNormalised() if it can have a lower range. */
    float getDialPosition() const;
    /** The same for any value of the main parameter (0..1), e.g. the ends of its modulation. */
    float dialPositionOf (float normalised) const noexcept;

    /** Where modulation connections should attach (local coords, next to the caption). */
    juce::Point<float> getModulationAnchor() const;

    /** Makes the coloured rim (ringed look) an editable second control, e.g. stereo spread or balance.
        Dragging the rim edits `rimParam`; its value is shown as L / R markers around the rim. */
    void setRimParameter (juce::RangedAudioParameter* rimParam, const juce::String& rimLabel, bool showLR = true);

    /** How the rim parameter is drawn:
        - spread: L / R markers spread symmetrically around the value (stereo spread, balance)
        - range:  the rim value is an OFFSET in the main parameter's units (e.g. a dynamic EQ range in dB):
                  a span from the value to value + offset, plus optional live activity on top. */
    /*  - ticks:  (dial) 57 ticks lit from the bottom left up to the value, one white mark at the value
        - mark:   (dial) a plain track with one white mark; the span from the centre is tinted */
    enum class RimStyle { spread, range, ticks, mark };
    void setRimStyle (RimStyle s) { rimStyle = s; repaint(); }
    /** For RimStyle::range: live offset (same units as the rim parameter), polled at ~30 Hz, e.g. the
        current dynamic gain change. Drawn in the warning (yellow) colour over the range span. */
    void setRimActivitySource (std::function<float()> fn);
    /** Look::dial: which plain value of the ring points straight up (e.g. 0 dB of a -36..+24 dB gain). Only the
        drawing changes: each side of it fills half of the travel, the parameter's own range is untouched. */
    void setRimCentreValue (float plain) { rimCentre = plain; hasRimCentre = true; repaint(); }
    /** Look::dial: writes the value in the middle of the face (number over unit). While the ring is hovered or
        dragged it shows the ring's value with its name instead. */
    void setCentreReadout (bool b) { centreReadout = b; repaint(); }
    /** Keeps the dial at most this wide, whatever the component's size (room for a long caption). 0 = as large as fits. */
    void setDialSize (float px) { dialSize = px; repaint(); }
    /** Lets the caption move up into the open bottom of the dial by this many pixels. */
    void setCaptionOverlap (float px) { captionOverlap = px; repaint(); }

    // ModulationZones: the ring of a dial
    int getNumModulationZones() const override { return look == Look::dial && rimParam != nullptr ? 1 : 0; }
    juce::RangedAudioParameter* getModulationZoneParameter (int) const override { return rimParam; }
    void setModulationZoneBinding (int, Binding) override;
    void setModulationZoneHint (int, bool show, juce::Colour) override;
    juce::Point<float> getModulationZoneAnchor (int) const override;
    juce::Rectangle<float> getModulationZoneBounds (int) const override { return getDialBounds(); }

    /** Dragging the outer modulation arc adjusts modulation depth (wired by ModulationBinder). */
    std::function<void()> onModulationDepthBegin;
    std::function<void (float deltaNormalised)> onModulationDepthDrag;
    std::function<void()> onModulationDepthEnd;

    void mouseMove (const juce::MouseEvent&) override;
    void setShowValueAlways (bool b) { showValueAlways = b; repaint(); }
    /** Optional override for the displayed value text. */
    std::function<juce::String (float plainValue)> valueToText;

    /** Supply this to draw modulation rings; polled at ~30 Hz while set. */
    void setModulationSource (std::function<ModulationDisplay()> fn);

    /** When set, the knob accepts modulation drags (description "stmod:<sourceIndex>[:<argb>]")
        and calls this with the source index on drop. */
    std::function<void (int sourceIndex)> onModulationDropped;
    /** Faint ring hinting that the knob is a drop target while a modulation source is dragged. */
    void setModulationDropHint (bool show, juce::Colour = {});
    /** Parses a modulation drag description. Returns false if `desc` isn't one. */
    static bool parseModulationDrag (const juce::var& desc, int& sourceIndex, juce::Colour& colour);
    static juce::String makeModulationDragDescription (int sourceIndex, juce::Colour);

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
    bool hitTest (int x, int y) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** Area of the dial itself in local coordinates. */
    juce::Rectangle<float> getDialBounds() const;

    void showTextEntry();
    /** The same for the ring (second parameter), if there is one. */
    void showRimTextEntry() { if (hasRimControl()) openTextEntry (true); }

    /** True while the value is shown in place of the caption (hovered or dragged). */
    bool isShowingValue() const noexcept { return hovering || dragging; }
    /** True while the rim (second parameter) is hovered or dragged. */
    bool isRimActive() const noexcept { return rimParam != nullptr && (dragging ? dragZone == Zone::rim : hovering && hoverZone == Zone::rim); }

private:
    juce::String label;
    juce::Colour colour;
    Size size = Size::medium;
    Look look = Theme::get().isSilk() ? Look::glass : Look::classic;
    float getCaptionHeight() const noexcept;
    float captionFontHeight() const noexcept;

    struct Geometry { juce::Point<float> centre; float R, modW, outerR, rimW, discR; float rimModR = 0.0f, modR = 0.0f; };
    Geometry geometry() const;
    enum class Zone { value, rim, modDepth, rimModDepth };
    Zone zoneAt (juce::Point<float>) const;
    Zone dragZone = Zone::value, hoverZone = Zone::value;

    juce::RangedAudioParameter* rimParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> rimAttachment;
    float rimNorm = 0.5f;
    juce::String rimLabel;
    bool rimLR = true;
    RimStyle rimStyle = RimStyle::spread;
    bool recessed = false;
    std::function<float()> rimActivity;
    float rimActivityValue = 0.0f;
    bool bipolar = false, hovering = false, dragging = false, showValueAlways = false;
    ValueDrag drag;
    std::function<ModulationDisplay()> modSource;
    ModulationDisplay modState;
    bool modDropHover = false, modDropHint = false;
    juce::Colour modDropColour;

    // setLowerRange
    juce::RangedAudioParameter* lowerParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> lowerAttachment;
    float lowerShare = 0.0f, lowerEnd = 0.0f;          // lowerEnd: where the main one leaves its minimum (a skewed range rests there for a while)
    float wheelAt = 0.0f;                              // where the wheel is, not rounded
    bool mainHeld = false, lowerHeld = false;          // in a gesture for the host
    bool inLowerRange() const;
    juce::RangedAudioParameter& paramInUse() const { return inLowerRange() ? *lowerParam : param; }
    std::pair<float, float> bothAt (float dialPosition) const;
    void beginBoth();
    void setBoth (std::pair<float, float> mainAndLower);
    void endBoth();
    void setBothAsGesture (std::pair<float, float> mainAndLower);
    void turnBoth (float steps);
    void resetToDefault() override;

    // Look::dial
    bool hasRimCentre = false, centreReadout = false, rimDropHover = false, rimDropHint = false;
    float rimCentre = 0.0f, captionOverlap = 0.0f, dialSize = 0.0f;
    Binding rimBinding;
    ModulationDisplay rimModState;
    bool isDial() const noexcept { return look == Look::dial; }
    bool hasRimControl() const noexcept { return rimAttachment != nullptr && rimParam != nullptr; }
    float rimAngle (float normalised) const;
    juce::Range<float> captionSplit() const;      // x of the end of "Middle" and the start of "Ring" in the caption
    void setRimAsGesture (float normalised);
    void resetRim();
    bool isRimZone (Zone z) const noexcept { return isDial() && hasRimControl() && (z == Zone::rim || z == Zone::rimModDepth); }
    void updateLiveClock();
    void openTextEntry (bool forRim);
    void paintDial (juce::Graphics&, const Geometry&, float valueAngle);
    void paintDialCaption (juce::Graphics&);
    /** Writes a value where the caption is, clear of the modulation dots at its end. */
    void drawCaptionValue (juce::Graphics&, const juce::String&, juce::Colour);

    void updateLive();                         // modulation and activity, about 30 times a second
    std::unique_ptr<FrameClock> liveClock;
    void paintGlass (juce::Graphics&, const Geometry&, float valueAngle, bool rimActive);
    void paintFlat (juce::Graphics&, const Geometry&, float valueAngle, bool rimActive);
};

} // namespace st
