#pragma once

namespace st
{

/** "Bypassed" in the window's header while the parameter behind the power button of its card in the multiview is on
    (ProcessorBase::getCardBypass). For plug-ins whose window has no switch for it: without it a plug-in that was switched off
    from another window, or by the host, looks broken. A click switches the plug-in on again.

    Add it last to the content and give it getBoundsIn (content). It hides itself. */
class BypassNote : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    explicit BypassNote (ProcessorBase&);

    static constexpr int width = 104, height = 26;
    /** Its place in a header of the family's usual size: between Save and the buttons on the right. */
    static juce::Rectangle<int> getBoundsIn (juce::Rectangle<int> content) { return { content.getRight() - 90 - width, content.getY() + 9, width, height }; }

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    /** Looks at the parameter now (normally by its own timer). */
    void refresh();

private:
    ProcessorBase& proc;
    void timerCallback() override { refresh(); }
};

} // namespace st
