#pragma once

namespace st
{

/** A control that edits more than its one main parameter and wants modulation for the others too: the ring of a
    two-part st::Knob, the points of an st::ToneCurve.

    st::ModulationBinder binds every zone whose parameter is a modulation target (live display, drops, depth drags,
    right-click menu) and st::ModulationTrails draws the trails to it, exactly as for a knob's main parameter.
    Implement it on a juce::Component. Zones are numbered 0 .. getNumModulationZones() - 1 and must not change
    while the component lives.
*/
class ModulationZones
{
public:
    virtual ~ModulationZones() = default;

    struct Binding
    {
        /** Polled while the control is on screen. */
        std::function<ModulationDisplay (float baseNormalised)> display;
        std::function<void (int sourceIndex)> dropped;
        std::function<void()> depthBegin;
        std::function<void (float deltaNormalised)> depthDrag;
        /** Adds the "Modulation" section to the zone's right-click menu. */
        std::function<void (juce::PopupMenu&)> addMenuItems;
    };

    virtual int getNumModulationZones() const = 0;
    virtual juce::RangedAudioParameter* getModulationZoneParameter (int zone) const = 0;
    /** An empty Binding disconnects the zone. */
    virtual void setModulationZoneBinding (int zone, Binding) = 0;
    /** A source is being dragged: show that this zone takes it. */
    virtual void setModulationZoneHint (int zone, bool show, juce::Colour) = 0;

    /** Where a trail ends, and the area it lights up (local coordinates). */
    virtual juce::Point<float> getModulationZoneAnchor (int zone) const = 0;
    virtual juce::Rectangle<float> getModulationZoneBounds (int zone) const = 0;
};

} // namespace st
