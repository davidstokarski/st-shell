namespace st
{

static const juce::Identifier stateType ("STATE");

/** What a session holds besides the parameters' values, copied after every change by the thread that makes it. A host that saves on
    a thread of its own gets these copies, which nobody changes any more, and the values from the parameters themselves: it neither
    reads trees while they are edited nor writes late values, and undo steps, from its thread. */
class ProcessorBase::SavedParts
{
public:
    SavedParts (juce::AudioProcessorValueTreeState& s, juce::ValueTree& ui)
        : apvts (s),
          state (s.state, [this] (const juce::ValueTree& child) { return child.hasType ("PARAM") && apvts.getRawParameterValue (child["id"].toString()) != nullptr; }),
          window (ui, [] (const juce::ValueTree&) { return false; })
    {
    }

    /** Any thread. */
    std::unique_ptr<juce::XmlElement> createStateXml() const
    {
        auto xml = state.get().createXml();
        if (xml == nullptr) return nullptr;
        for (auto* p : apvts.processor.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (const auto* value = apvts.getRawParameterValue (r->paramID))
                {
                    auto* x = xml->createNewChildElement ("PARAM");
                    x->setAttribute ("id", r->paramID);
                    x->setAttribute ("value", juce::var ((double) value->load()).toString());     // written as a tree writes it
                }
        return xml;
    }
    std::unique_ptr<juce::XmlElement> createWindowXml() const { return window.get().createXml(); }
    juce::String getPresetName() const { return PresetManager::getNameIn (state.get()); }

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
        clearUndoHistory();
        stateRestored();
    };
    undoManager.takeValues = [this] { apvts.copyState(); };
    savedParts = std::make_unique<SavedParts> (apvts, uiState);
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
    return juce::MessageManager::existsAndIsCurrentThread() ? presets.getCurrentName() : savedParts->getPresetName();
}

void ProcessorBase::clearUndoHistory()
{
    // The state replaced by itself: nothing changes, but JUCE clears the history under the lock that a restoring thread holds.
    apvts.replaceState (apvts.state);
}

void ProcessorBase::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement root ("STPluginState");
    root.setAttribute ("version", ST_PRODUCT_VERSION);

    const bool here = juce::MessageManager::existsAndIsCurrentThread();
    if (auto xml = here ? apvts.copyState().createXml() : savedParts->createStateXml())
        root.addChildElement (xml.release());
    if (auto ui = here ? uiState.createXml() : savedParts->createWindowXml())
        root.addChildElement (ui.release());

    copyXmlToBinary (root, dest);
}

void ProcessorBase::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName ("STPluginState"))
        return;

    if (auto* s = xml->getChildByName (stateType))
    {
        auto tree = juce::ValueTree::fromXml (*s);
        if (tree.isValid())
            apvts.replaceState (tree);
    }

    if (auto* u = xml->getChildByName ("UI"))
    {
        auto tree = juce::ValueTree::fromXml (*u);
        if (tree.isValid())
            uiState.copyPropertiesAndChildrenFrom (tree, nullptr);
    }

    juce::MessageManager::callAsync ([safe = juce::WeakReference<ProcessorBase> (this)]
    {
        if (auto* p = safe.get())
        {
            p->presets.sessionRestored();
            p->clearUndoHistory();
            p->stateRestored();
        }
    });
}

} // namespace st
