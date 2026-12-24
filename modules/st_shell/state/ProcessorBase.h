#pragma once

namespace st
{

/** The undo history of a processor. Changed values reach the state, and with it the history, a moment late (the state's own timer
    writes them). The controls ask for them at both ends of a gesture, so that each gesture is a step of its own and undo may
    follow at once. Message thread. */
class StateUndoManager : public juce::UndoManager
{
public:
    using juce::UndoManager::UndoManager;
    /** Writes every changed value into the state now. */
    std::function<void()> takeValues;
    /** The same for a manager that may be one of these; for any other it does nothing. */
    static void takeValuesOf (juce::UndoManager* um)
    {
        if (auto* own = dynamic_cast<StateUndoManager*> (um); own != nullptr && own->takeValues) own->takeValues();
    }
};

/** Base class for every ST plugin processor.

    Gives you: APVTS with undo, presets, A/B, input/output meters, pre/post
    analyser feeds, session-only UI state, state save/restore and the usual
    AudioProcessor boilerplate. Subclasses implement prepare/process/editor.
*/
class ProcessorBase : public juce::AudioProcessor
{
public:
    ProcessorBase (const BusesProperties&, juce::AudioProcessorValueTreeState::ParameterLayout,
                   const juce::String& companyName = kCompanyName);
    ~ProcessorBase() override;

    //==============================================================================
    StateUndoManager undoManager { 60000, 60 };
    juce::AudioProcessorValueTreeState apvts;
    PresetManager presets;
    ABCompare ab;

    MeterSource inputMeter, outputMeter;
    AnalyzerSource preAnalyzer, postAnalyzer;

    /** Looks for newer releases when a window opens (the shell's job; shared by every instance of this plug-in). */
    juce::SharedResourcePointer<UpdateCheck> updateCheck;

    /** Session-only UI state (editor scale, selected tab...). Message thread only. Not part of presets. */
    juce::ValueTree uiState { "UI" };

    /** Parameter by ID (asserts if it doesn't exist). */
    juce::RangedAudioParameter& param (const juce::String& id)
    {
        auto* p = apvts.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    float getUiScale() const { return (float) (double) uiState.getProperty ("scale", 1.0); }
    void setUiScale (float s) { uiState.setProperty ("scale", s, nullptr); }

    //==============================================================================
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    /** The preset's name. Any thread. */
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}

    bool isBusesLayoutSupported (const BusesLayout&) const override;

    /** Any thread, as hosts do: away from the message thread it looks at none of the live trees. */
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    /** Called on the message thread after state was restored from the host or a preset. */
    virtual void stateRestored() {}

    //==============================================================================
    /** Undo, message thread. A value changed a moment ago may not have reached the state yet: it is written first, or undo
        would take back the step before it. */
    void undoLastStep()
    {
        apvts.copyState();
        undoManager.undo();
        // a value that went to 0..1 and back can differ in its last digit: written as a step of its own, it would end the redo list
        apvts.copyState();
        undoManager.undoCurrentTransactionOnly();
    }

    /** Cross-instance identity (see InstanceRegistry): session number, host track name / colour. */
    int getInstanceNumber() const noexcept { return instanceNumber; }
    juce::String getTrackName() const;
    juce::Colour getTrackColour() const;
    /** Track name, or "<plugin> <n>" when the host doesn't report one. */
    juce::String getInstanceLabel() const;
    void updateTrackProperties (const TrackProperties&) override;
    /** Leaves the instance registry now (call first thing in a subclass destructor if UI elsewhere may be
        using subclass members of this instance). Safe to call twice. */
    void unregisterInstance();
    /** Process-unique id in the instance registry (0 if not registered). */
    uint64_t getInstanceUid() const;

    /** What this instance shows on its card in the multiview (st::MultiView), or null for none: an st::CardView. It may
        be created by another plug-in's multiview and is then rendered off screen and driven by forwarded mouse
        events: keep it to knobs, displays and buttons (no text entry), and don't capture the mouse. */
    virtual std::unique_ptr<juce::Component> createStripView() { return nullptr; }
    /** Its width at a given height. The multiview gives a card the room there is and only takes this as its share of it (at the
        height of a closed card); the multiviews of older ST plug-ins show the module at exactly this width. */
    virtual int getStripWidth (int height) const { return height * 2; }
    /** The card's short name (empty = the plug-in's without "ST"), its glyph (SVG path in an 18 x 18 box) and what the search
        finds it by besides that (styles, names). Asked for a few times a second. */
    virtual InstanceRegistry::Card getCard() const { return {}; }
    /** What the card's power button switches, or null for no button. */
    virtual juce::RangedAudioParameter* getCardBypass() const
    {
        if (auto* host = dynamic_cast<juce::RangedAudioParameter*> (getBypassParameter())) return host;
        return apvts.getParameter ("bypass");
    }

protected:
    /** Call at the start of prepareToPlay to set up meters and analysers. */
    void prepareShell (double sampleRate);

private:
    /** A host restoring on a thread of its own clears the history too: undoManager.clearUndoHistory() could meet it, this can't. */
    void clearUndoHistory();

    class SavedParts;
    std::unique_ptr<SavedParts> savedParts;      // (after the trees it listens to)
    int instanceNumber = 0;
    mutable juce::CriticalSection trackLock;
    TrackProperties track;

    JUCE_DECLARE_WEAK_REFERENCEABLE (ProcessorBase)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProcessorBase)
};

} // namespace st
