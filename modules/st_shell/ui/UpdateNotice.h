#pragma once

namespace st
{

/** The popup "ST EQ 0.3.0 is available": a click anywhere on it (or on Update) calls `onUpdate`; Later, × or Esc only
    `onClose`. Shown by UpdateOffer. */
class UpdateNotice : public Popover
{
public:
    UpdateNotice (const juce::String& product, const juce::String& newVersion, const juce::String& currentVersion);

    std::function<void()> onUpdate;

    static juce::Point<int> getIdealSize() { return totalSize (348, 142); }

    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::String headline, detail;
    PillButton update { "Update" }, later { "Later" };

    void accept();
    void layoutContent (juce::Rectangle<int>) override;
    void paintContent (juce::Graphics&) override;
};

//==============================================================================
/** Shows the UpdateNotice in an editor when a newer version of the plug-in is out (see UpdateCheck). Every EditorBase has one.
    Waits until the window is really on screen, so hosts that scan plug-ins and test tools neither ask the website nor see it,
    and works only inside a host or the standalone app. */
class UpdateOffer : private juce::Timer
{
public:
    /** The notice goes into `parent`, at the top right below its header. */
    UpdateOffer (ProcessorBase&, juce::Component& parent, int headerHeight);
    ~UpdateOffer() override { stopTimer(); }

    /** Shows the notice now, whatever the website says (snapshots). */
    void show (const juce::String& newVersion);

private:
    static constexpr int gap = 10;   // to the header and the right edge

    ProcessorBase& proc;
    juce::Component& parent;
    const int top;
    bool asked = false;
    std::unique_ptr<UpdateNotice> notice;
    std::unique_ptr<FrameClock> clock;
    Animated visible;

    void timerCallback() override;
    void animate (double dt);
    void place();

    JUCE_DECLARE_WEAK_REFERENCEABLE (UpdateOffer)
};

} // namespace st
