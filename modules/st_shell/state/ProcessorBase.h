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
    /** What was changed until now stays with the step before. */
    void beginNewTransaction (const juce::String& name = {})
    {
        if (takeValues) takeValues();
        juce::UndoManager::beginNewTransaction (name);
    }

    /** For a switch that is only listened to while it is held: a value that is no step and leaves the redo list alone. Begin a
        transaction first. Call it after each change; with `before` the change turns out to be a step after all, from that value. */
    std::function<void (const juce::RangedAudioParameter&, std::optional<float> before)> writePast;
    static void writePastOf (juce::UndoManager* um, const juce::RangedAudioParameter& p, std::optional<float> before = {})
    {
        if (auto* own = dynamic_cast<StateUndoManager*> (um); own != nullptr && own->writePast) own->writePast (p, before);
    }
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
class ProcessorBase : public juce::AudioProcessor, public SessionListener::Source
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
    /** What uiState holds, or will in a moment when a host has restored a session on another thread: a copy. Any thread. */
    juce::ValueTree copyUiState() const;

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

    /** Both on any thread, as hosts do. apvts.state, uiState and the undo history belong to the message thread: away from it these
        two touch none of them. A session restored there gives the sound its values (and its modulation, see SessionListener) at
        once, for a host that renders right away, and waits for the message thread to put it into the trees. Until then it is what
        gets saved. An override that needs something of uiState for the sound reads copyUiState(), or better: takeFromSession(). */
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    /** Where a state comes from that is about to be put in. */
    enum class Origin { session, userPreset, factoryPreset };
    /** Puts right what an older version of the plug-in has saved, before anything hears of it: the sound, the trees and a host that
        saves at that moment all get it as it leaves here. `state` is what goes in (of a preset with the defaults for what it doesn't
        say), `saved` what was read; of a session they are the same. Any thread: change nothing but `state`. */
    virtual void prepareState (juce::ValueTree& state, const juce::ValueTree& saved, Origin) const { juce::ignoreUnused (state, saved); }
    /** The same for the window's part of a session, which uiState is going to be. It isn't valid if the session has none: then what
        the window shows stays as it is, unless there is something in it when it leaves here. */
    virtual void prepareWindow (juce::ValueTree& window) const { juce::ignoreUnused (window); }
    /** Called on the message thread after state was restored from the host or a preset. (Once for several sessions in a row.) */
    virtual void stateRestored() {}
    /** Called while a session is saved, on any thread: sets properties of `window`, a copy of uiState, to what only the sound knows,
        such as a noise profile it has learned. (What the sound doesn't have yet from a session on its way stays as that one says.) */
    virtual void addToSession (juce::ValueTree& window) const { juce::ignoreUnused (window); }
    /** The way back: gives the sound what a session says there. Any thread, before setStateInformation() returns; of several sessions
        at once the one that stays is the last to be given. */
    virtual void takeFromSession (const juce::ValueTree& window) { juce::ignoreUnused (window); }

    /** Message thread: a session that waits goes into the trees now rather than in a moment. False: another change is going on, on
        the host's thread or around this very call, and the session comes after that. */
    bool takeSession();
    /** Message thread: apvts.copyState() and apvts.replaceState() for a state that may belong to one of these. A session that waits
        comes first, and one that arrives meanwhile comes after it. The parameters in `keep` stay as they are. False: the state isn't
        the one that is there now, for a session has come after it already, or it goes in only when another change is through (as a
        session does: stateRestored() tells). */
    static juce::ValueTree copyStateOf (juce::AudioProcessorValueTreeState&);
    static bool replaceStateOf (juce::AudioProcessorValueTreeState&, const juce::ValueTree&, const juce::StringArray& keep = {});
    /** Message thread: sets properties of the state itself, such as the name it was saved under a moment after copyStateOf(). One
        that still waits to be put in gets them, too, unless a session has come since getArrivals() was `arrived`. */
    static void setPropertiesOf (juce::AudioProcessorValueTreeState&, const juce::NamedValueSet&, uint32_t arrived);
    /** How many sessions have come so far. */
    static uint32_t getArrivals (juce::AudioProcessorValueTreeState&);
    /** Message thread: for what a plug-in writes into its state by itself, such as the settings of a plug-in inside it. Of every other
        change in there that is in no parameter (an edit, undo, a preset, its name, A/B) the shell tells the host, once it has come to
        rest, so that it asks to save the project. Not of what a session of the host's brings, nor of what stateRestored() does. */
    static void changeQuietly (juce::AudioProcessorValueTreeState&, const std::function<void()>& change);

    //==============================================================================
    // Undo and redo, message thread. A session on its way goes in first, and ends the history.
    /** A value changed a moment ago may not have reached the state yet: it is written first, or undo would take back the step
        before it. */
    void undoLastStep();
    void redoLastStep() { jumpInHistory (1); }
    /** Several steps, back (below 0) or forth. */
    void jumpInHistory (int steps);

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

    /** A session waits that the trees don't have yet: a sound that needs more of them than the parameters gets that one's, and keeps
        it. Any thread. */
    bool isSessionWaiting() const;
    /** The trees are being given a session of the host's right now: what a tree's listener hears is no edit of the user's. (A preset or
        A/B that had to wait for its turn is one.) Message thread. */
    bool isTakingSession() const;

private:
    class Turn;
    struct Session;
    static constexpr int mostInOneGo = 10;
    int putIn();
    void say (const juce::ValueTree& stateOnItsWay);
    void inHistory (const std::function<void()>& step);
    juce::ValueTree copySavedState() const;
    void giveToSound (const juce::ValueTree& state);
    void tellRestored();
    void keepCurrentValues (juce::ValueTree state) const;
    void dropRounding();
    bool isNews() const;
    void tellNews();
    void tellHost();
    void changeQuietly (const std::function<void()>& change);
    juce::ValueTree copyLiveState();
    std::unique_ptr<juce::XmlElement> stateOnItsWay() const;

    class Notice;
    struct ValueStep;
    std::unique_ptr<Notice> notice;              // to the host: a moment after the last change that is in no parameter
    juce::ValueTree known;                       // what the host knows of the state, without the values. Message thread
    class SavedParts;
    std::unique_ptr<SavedParts> savedParts;      // (after the trees it listens to, and after what it calls)

    /** A session on its way from the host into the trees, or a preset that has to wait for its turn. */
    struct Session
    {
        juce::ValueTree state, window;           // nobody changes these any more; one that isn't valid stays as it is
        bool ownValues = true;                   // what it says counts; false: the parameters have it, and what the host changes from then on
        bool given = false;                      // the sound has it
        bool windowGiven = false;                // and what takeFromSession() is for
        bool fromHost = false;                   // it restored this state: no edit of the user's
        bool edited = false;                     // but this is one: it has got another name since
    };
    juce::CriticalSection sessionLock;           // for these; held for a moment only, never while anyone is called
    std::shared_ptr<Session> waiting, taken;     // the last one that came, until the trees have it; the one they are being given right now
    juce::ValueTree incoming;                    // what is saved while a preset, A/B or a step in the history goes in: a copy that nobody changes
    mutable bool incomingSaved = false;          // and whether anyone has saved it
    uint32_t arrivals = 0;                       // how many sessions have come
    bool soundHasWindow = true;                  // and whether the sound has been given the last one's window part (see takeFromSession)

    std::recursive_timed_mutex turn;             // for changing the state as a whole (see Turn)
    bool busy = false;                           // whoever has it is in the middle of that
    std::atomic<bool> tellingRestored { false }, untold { false };
    juce::WeakReference<ProcessorBase> self;     // (made here: the first one can't be made on two threads at once)
    int instanceNumber = 0;
    mutable juce::CriticalSection trackLock;
    TrackProperties track;

    JUCE_DECLARE_WEAK_REFERENCEABLE (ProcessorBase)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProcessorBase)
};

} // namespace st
