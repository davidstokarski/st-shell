namespace st
{

static const juce::Identifier stateType ("STATE"), windowType ("UI"), valueType ("PARAM"), idProperty ("id"), valueProperty ("value");

/** What a session holds besides the parameters' values, copied after every change by the thread that makes it. A host that saves on
    a thread of its own gets these copies, which nobody changes any more, and the values from the parameters themselves: it neither
    reads trees while they are edited nor writes late values, and undo steps, from its thread. */
class ProcessorBase::SavedParts
{
public:
    SavedParts (juce::AudioProcessorValueTreeState& s, juce::ValueTree& ui)
        : apvts (s),
          state (s.state, [this] (const juce::ValueTree& child) { return isValue (child); }),
          window (ui, [] (const juce::ValueTree&) { return false; })
    {
    }

    /** Whether a child of the state is a parameter's value. */
    bool isValue (const juce::ValueTree& child) const { return child.hasType (valueType) && apvts.getRawParameterValue (child[idProperty].toString()) != nullptr; }

    // Any thread:
    juce::ValueTree getState() const { return state.get(); }
    juce::ValueTree getWindow() const { return window.get(); }
    /** A state as it is saved: the values are what the parameters are now, whatever the tree says. */
    std::unique_ptr<juce::XmlElement> createXml (const juce::ValueTree& from) const
    {
        juce::ValueTree others (from.getType());
        others.copyPropertiesFrom (from, nullptr);
        for (const auto& child : from)
            if (! isValue (child)) others.appendChild (child.createCopy(), nullptr);
        auto xml = others.createXml();
        if (xml == nullptr) return nullptr;
        for (auto* p : apvts.processor.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (const auto* value = apvts.getRawParameterValue (r->paramID))
                {
                    auto* x = xml->createNewChildElement (valueType);
                    x->setAttribute (idProperty, r->paramID);
                    x->setAttribute (valueProperty, juce::var ((double) value->load()).toString());     // written as a tree writes it
                }
        return xml;
    }

private:
    /** A copy of a tree without the children that are parameters' values. */
    class Copy : private juce::ValueTree::Listener
    {
    public:
        Copy (juce::ValueTree& t, std::function<bool (const juce::ValueTree&)> f) : live (t), isValue (std::move (f)) { live.addListener (this); take(); }
        ~Copy() override { live.removeListener (this); }
        juce::ValueTree get() const { const juce::ScopedLock sl (lock); return copy; }

    private:
        juce::ValueTree& live;
        const std::function<bool (const juce::ValueTree&)> isValue;
        juce::CriticalSection lock;          // held for the exchange only
        juce::ValueTree copy;

        void take()
        {
            juce::ValueTree next (live.getType());
            next.copyPropertiesFrom (live, nullptr);
            for (const auto& child : live)
                if (! isValue (child)) next.appendChild (child.createCopy(), nullptr);
            const juce::ScopedLock sl (lock);
            std::swap (copy, next);
        }
        bool isLiveValue (const juce::ValueTree& parent, const juce::ValueTree& child) const { return parent == live && isValue (child); }

        void valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier&) override { if (! isLiveValue (t.getParent(), t)) take(); }
        void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree& child) override { if (! isLiveValue (parent, child)) take(); }
        void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree& child, int) override { if (! isLiveValue (parent, child)) take(); }
        void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override { take(); }
        void valueTreeRedirected (juce::ValueTree&) override { take(); }
    };

    juce::AudioProcessorValueTreeState& apvts;
    Copy state, window;
};

//==============================================================================
ProcessorBase::ProcessorBase (const BusesProperties& buses, juce::AudioProcessorValueTreeState::ParameterLayout layout,
                              const juce::String& companyName)
    : AudioProcessor (buses),
      apvts (*this, &undoManager, stateType, std::move (layout)),
      presets (apvts, companyName, JucePlugin_Name),
      ab (apvts)
{
    presets.onPresetLoaded = [this]
    {
        undoManager.clearUndoHistory();
        stateRestored();
    };
    undoManager.takeValues = [this] { apvts.copyState(); };
    savedParts = std::make_unique<SavedParts> (apvts, uiState);
    self = this;
    instanceNumber = InstanceRegistry::get().add (this);
}

ProcessorBase::~ProcessorBase()
{
    unregisterInstance();
}

void ProcessorBase::unregisterInstance()
{
    InstanceRegistry::get().remove (this);
}

uint64_t ProcessorBase::getInstanceUid() const
{
    return InstanceRegistry::get().getUid (this);
}

void ProcessorBase::updateTrackProperties (const TrackProperties& p)
{
    {
        const juce::ScopedLock sl (trackLock);
        track = p;
    }
    InstanceRegistry::get().changed();
}

juce::String ProcessorBase::getTrackName() const
{
    const juce::ScopedLock sl (trackLock);
    return track.name.value_or (juce::String());
}

juce::Colour ProcessorBase::getTrackColour() const
{
    const juce::ScopedLock sl (trackLock);
    return track.colourARGB.has_value() ? juce::Colour (*track.colourARGB) : juce::Colour();
}

juce::String ProcessorBase::getInstanceLabel() const
{
    const auto n = getTrackName();
    return n.isNotEmpty() ? n : getName() + " " + juce::String (instanceNumber);
}

void ProcessorBase::prepareShell (double sampleRate)
{
    inputMeter.prepare (sampleRate);
    outputMeter.prepare (sampleRate);
    preAnalyzer.prepare (sampleRate);
    postAnalyzer.prepare (sampleRate);
}

bool ProcessorBase::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();

    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    return in == out;
}

const juce::String ProcessorBase::getProgramName (int)
{
    const juce::ScopedLock sl (sessionLock);
    return PresetManager::getNameIn (latestState());
}

/** (With sessionLock held.) */
juce::ValueTree ProcessorBase::latestState() const { return waiting.state.isValid() ? waiting.state : savedParts->getState(); }

juce::ValueTree ProcessorBase::copyUiState() const
{
    const juce::ScopedLock sl (sessionLock);
    return (waiting.window.isValid() ? waiting.window : savedParts->getWindow()).createCopy();
}

//==============================================================================
void ProcessorBase::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement root ("STPluginState");
    root.setAttribute ("version", ST_PRODUCT_VERSION);
    juce::ValueTree window;
    {
        const juce::ScopedLock sl (sessionLock);
        const bool here = juce::MessageManager::existsAndIsCurrentThread();
        if (here) takeSession();
        if (auto xml = here ? apvts.copyState().createXml() : savedParts->createXml (latestState()))
            root.addChildElement (xml.release());
        window = copyUiState();
    }
    addToSession (window);
    if (auto xml = window.createXml())
        root.addChildElement (xml.release());

    copyXmlToBinary (root, dest);
}

void ProcessorBase::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName ("STPluginState"))
        return;

    // (a session may lack one of them: then that part stays as it is)
    const auto part = [&xml] (const juce::Identifier& type)
    {
        const auto* x = xml->getChildByName (type);
        return x != nullptr ? juce::ValueTree::fromXml (*x) : juce::ValueTree();
    };
    const auto state = part (stateType), window = part (windowType);
    {
        const juce::ScopedLock sl (sessionLock);
        if (juce::MessageManager::existsAndIsCurrentThread())
        {
            takeSession();
            if (state.isValid()) apvts.replaceState (state);
            if (window.isValid()) uiState.copyPropertiesAndChildrenFrom (window, nullptr);
        }
        else
        {
            if (state.isValid()) { giveToSound (state); waiting.state = state; }
            if (window.isValid()) waiting.window = window;
        }
    }
    tellRestored();
}

/** What apvts.replaceState() does for the sound, without the trees. */
void ProcessorBase::giveToSound (const juce::ValueTree& state)
{
    for (const auto& child : state)
        if (savedParts->isValue (child))
        {
            const auto id = child[idProperty].toString();
            auto* p = apvts.getParameter (id);
            const float value = child.getProperty (valueProperty, p->convertFrom0to1 (p->getDefaultValue()));
            if (! juce::approximatelyEqual (value, apvts.getRawParameterValue (id)->load())) p->setValueNotifyingHost (p->convertTo0to1 (value));
        }
    tellSessionListeners (state);
}

void ProcessorBase::takeSession()
{
    JUCE_ASSERT_MESSAGE_THREAD
    const juce::ScopedLock sl (sessionLock);
    const auto state = std::exchange (waiting.state, {}), window = std::exchange (waiting.window, {});
    if (state.isValid())
    {
        // the host may have moved parameters since: they stay where they are
        for (auto child : state)
            if (savedParts->isValue (child))
                if (const float now = apvts.getRawParameterValue (child[idProperty].toString())->load(); ! child.hasProperty (valueProperty) || ! juce::approximatelyEqual ((float) child[valueProperty], now))
                    child.setProperty (valueProperty, now, nullptr);
        apvts.replaceState (state);
    }
    if (window.isValid()) uiState.copyPropertiesAndChildrenFrom (window, nullptr);
}

/** The rest follows on the message thread, once for all sessions that arrive until then. */
void ProcessorBase::tellRestored()
{
    if (tellingRestored.exchange (true)) return;
    const bool sent = juce::MessageManager::callAsync ([safe = self]
    {
        if (auto* p = safe.get())
        {
            p->tellingRestored = false;
            p->takeSession();
            p->presets.sessionRestored();
            p->undoManager.clearUndoHistory();
            p->stateRestored();
        }
    });
    if (! sent) tellingRestored = false;
}

juce::ValueTree ProcessorBase::copyStateOf (juce::AudioProcessorValueTreeState& s)
{
    auto* p = dynamic_cast<ProcessorBase*> (&s.processor);
    if (p == nullptr) return s.copyState();
    const juce::ScopedLock sl (p->sessionLock);
    p->takeSession();
    return s.copyState();
}

void ProcessorBase::replaceStateOf (juce::AudioProcessorValueTreeState& s, const juce::ValueTree& state)
{
    auto* p = dynamic_cast<ProcessorBase*> (&s.processor);
    if (p == nullptr) { s.replaceState (state); return; }
    const juce::ScopedLock sl (p->sessionLock);
    p->takeSession();
    s.replaceState (state);
}

} // namespace st
