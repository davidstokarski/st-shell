namespace st
{

static const juce::Identifier stateType ("STATE"), windowType ("UI"), valueType ("PARAM"), idProperty ("id"), valueProperty ("value");

/** What a session holds besides the parameters' values, copied after every change by the thread that makes it. A host that saves on
    a thread of its own gets these copies, which nobody changes any more, and the values from the parameters themselves: it neither
    reads trees while they are edited nor writes late values, and undo steps, from its thread. */
class ProcessorBase::SavedParts
{
public:
    /** `stateChanged`: called after each change of the state that isn't a value's. */
    SavedParts (juce::AudioProcessorValueTreeState& s, juce::ValueTree& ui, std::function<void()> stateChanged)
        : apvts (s),
          state (s.state, [this] (const juce::ValueTree& child) { return isValue (child); }, std::move (stateChanged)),
          window (ui, [] (const juce::ValueTree&) { return false; }, {})
    {
    }

    /** Whether a child of the state is a parameter's value. */
    bool isValue (const juce::ValueTree& child) const { return child.hasType (valueType) && apvts.getRawParameterValue (child[idProperty].toString()) != nullptr; }

    // Any thread:
    juce::ValueTree getState() const { return state.get(); }
    juce::ValueTree getWindow() const { return window.get(); }
    /** What each parameter is in a state: the default where that doesn't say, as apvts.replaceState() has it. */
    std::map<juce::RangedAudioParameter*, juce::var> valuesIn (const juce::ValueTree& tree) const
    {
        std::map<juce::RangedAudioParameter*, juce::var> values;
        for (auto* p : apvts.processor.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); r != nullptr && apvts.getRawParameterValue (r->paramID) != nullptr)
                values[r] = r->convertFrom0to1 (r->getDefaultValue());
        for (const auto& child : tree)
            if (isValue (child) && child.hasProperty (valueProperty)) values[apvts.getParameter (child[idProperty].toString())] = child[valueProperty];
        return values;
    }

    /** A state as it is saved. The values are its own, or what the parameters are now, whatever the tree says. */
    std::unique_ptr<juce::XmlElement> createXml (const juce::ValueTree& from, bool ownValues) const
    {
        const auto own = ownValues ? valuesIn (from) : std::map<juce::RangedAudioParameter*, juce::var>();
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
                    const auto said = own.find (r);
                    x->setAttribute (valueProperty, (said != own.end() ? said->second : juce::var ((double) value->load())).toString());     // written as a tree writes it
                }
        return xml;
    }

private:
    /** A copy of a tree without the children that are parameters' values. */
    class Copy : private juce::ValueTree::Listener
    {
    public:
        Copy (juce::ValueTree& t, std::function<bool (const juce::ValueTree&)> f, std::function<void()> then) : live (t), isValue (std::move (f)), changed (std::move (then)) { live.addListener (this); take(); }
        ~Copy() override { live.removeListener (this); }
        juce::ValueTree get() const { const juce::ScopedLock sl (lock); return copy; }

    private:
        juce::ValueTree& live;
        const std::function<bool (const juce::ValueTree&)> isValue;
        const std::function<void()> changed;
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
        void takeAgain()
        {
            take();
            if (changed) changed();
        }
        bool isLiveValue (const juce::ValueTree& parent, const juce::ValueTree& child) const { return parent == live && isValue (child); }

        void valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier&) override { if (! isLiveValue (t.getParent(), t)) takeAgain(); }
        void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree& child) override { if (! isLiveValue (parent, child)) takeAgain(); }
        void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree& child, int) override { if (! isLiveValue (parent, child)) takeAgain(); }
        void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override { takeAgain(); }
        void valueTreeRedirected (juce::ValueTree&) override { takeAgain(); }
    };

    juce::AudioProcessorValueTreeState& apvts;
    Copy state, window;
};

/** Calls tellNews() when nothing has changed for a moment: a route's depth that is being dragged is one change, not a hundred. */
class ProcessorBase::Notice : private juce::Timer
{
public:
    explicit Notice (ProcessorBase& p) : proc (p) {}
    ~Notice() override { stopTimer(); }
    void soon()
    {
        last = juce::Time::getMillisecondCounterHiRes();
        if (! isTimerRunning()) startTimer (rest);
    }

private:
    static constexpr int rest = 100;
    ProcessorBase& proc;
    double last = 0.0;                           // when something changed. (A timer that is started again can come too early)
    void timerCallback() override
    {
        const double left = last + rest - juce::Time::getMillisecondCounterHiRes();
        if (left > 0.0) return startTimer (juce::jmax (1, juce::roundToInt (left)));
        stopTimer();
        proc.tellNews();
    }
};

/** A value that is in the state already, as a step of the history (StateUndoManager::writePast). */
struct ProcessorBase::ValueStep : juce::UndoableAction
{
    ValueStep (const juce::ValueTree& v, float from, float to) : value (v), before (from), after (to) {}
    bool perform() override { value.setProperty (valueProperty, after, nullptr); return true; }
    bool undo() override    { value.setProperty (valueProperty, before, nullptr); return true; }

    juce::ValueTree value;
    float before, after;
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
    undoManager.writePast = [this] (const juce::RangedAudioParameter& p, std::optional<float> before)
    {
        auto value = apvts.state.getChildWithProperty (idProperty, p.paramID);
        const float now = p.convertFrom0to1 (p.getValue());
        if (! value.isValid()) return;
        value.setProperty (valueProperty, now, nullptr);
        if (before.has_value()) undoManager.perform (new ValueStep (value, *before, now));
    };
    notice = std::make_unique<Notice> (*this);
    savedParts = std::make_unique<SavedParts> (apvts, uiState, [this] { notice->soon(); });
    self = this;
    // (what the subclass's constructor puts into the state is no news)
    juce::MessageManager::callAsync ([safe = self] { if (auto* p = safe.get(); p != nullptr && ! p->known.isValid()) p->known = p->savedParts->getState(); });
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
    return PresetManager::getNameIn (waiting != nullptr && waiting->state.isValid() ? waiting->state : incoming.isValid() ? incoming : savedParts->getState());
}

juce::ValueTree ProcessorBase::copyUiState() const
{
    const juce::ScopedLock sl (sessionLock);
    return (waiting != nullptr && waiting->window.isValid() ? waiting->window : savedParts->getWindow()).createCopy();
}

bool ProcessorBase::isSessionWaiting() const
{
    const juce::ScopedLock sl (sessionLock);
    return waiting != nullptr && waiting != taken;
}

bool ProcessorBase::isTakingSession() const
{
    const juce::ScopedLock sl (sessionLock);
    return taken != nullptr && taken->fromHost;
}

/** (With sessionLock held.) While the state is being changed as a whole: what it is going to be. Null: it has all there is. */
std::unique_ptr<juce::XmlElement> ProcessorBase::stateOnItsWay() const
{
    if (waiting != nullptr && waiting->state.isValid()) return savedParts->createXml (waiting->state, waiting->ownValues);
    if (! incoming.isValid()) return nullptr;
    incomingSaved = true;
    return savedParts->createXml (incoming, true);
}

//==============================================================================
/** The turn to change the state as a whole: to give a session to the sound, put one into the trees, open a preset, go through the
    undo history. One at a time does that, and nobody else sets the parameters meanwhile. A host is called with every one of them,
    and may wait there for another thread, or do any of these things itself from the inside. So nobody waits for the turn for more
    than a tenth of a second: who doesn't get it leaves what it has in `waiting`, and whoever has the turn puts that in, too, before
    giving it back (putIn). */
class ProcessorBase::Turn
{
public:
    explicit Turn (ProcessorBase& p, std::chrono::milliseconds longest = std::chrono::milliseconds (100)) : proc (p), lock (p.turn, longest)
    {
        mine = lock.owns_lock() && ! std::exchange (proc.busy, true);
    }
    ~Turn() { if (mine) proc.busy = false; }
    bool isMine() const noexcept { return mine; }

private:
    ProcessorBase& proc;
    std::unique_lock<std::recursive_timed_mutex> lock;
    bool mine = false;
    JUCE_DECLARE_NON_COPYABLE (Turn)
};

/** In one's turn: puts in what waits, until nothing does. On the message thread into the trees; any other one gives it to the sound.
    Returns how many there were. After `mostInOneGo` something may still wait: a host that restores in answer to every value it hears
    of, those of its own session as well, would go on for ever. Whoever left that has called tellRestored(), which goes on with it. */
int ProcessorBase::putIn()
{
    const bool here = juce::MessageManager::existsAndIsCurrentThread();
    for (int count = 0; count < mostInOneGo; ++count)
    {
        std::shared_ptr<Session> session;
        juce::ValueTree itsState;                                    // (it may get another one, with another name, meanwhile)
        bool ownValues = false, windowGiven = false, fromHost = false;
        {
            const juce::ScopedLock sl (sessionLock);
            if (waiting == nullptr || (! here && waiting->given)) return count;
            session = waiting;
            itsState = session->state;
            ownValues = session->ownValues;
            windowGiven = session->windowGiven;
            fromHost = session->fromHost;
            if (here) taken = session;
        }
        if (here)
        {
            if (itsState.isValid())
            {
                auto state = itsState.createCopy();
                if (! ownValues) keepCurrentValues (state);          // (the host may have moved parameters since: they stay where they are)
                apvts.replaceState (state);
                if (fromHost) known = session->edited ? juce::ValueTree (stateType) : savedParts->getState();     // (that is like none it can be)
            }
            if (session->window.isValid()) uiState.copyPropertiesAndChildrenFrom (session->window, nullptr);
        }
        else if (itsState.isValid() && ownValues) giveToSound (itsState);
        if (session->window.isValid() && ! windowGiven) takeFromSession (session->window);

        const juce::ScopedLock sl (sessionLock);
        session->given = session->windowGiven = true;
        session->ownValues = false;
        if (waiting == session) soundHasWindow = true;
        if (here)
        {
            if (waiting == session) waiting = nullptr;
            taken = nullptr;
        }
    }
    return mostInOneGo;
}

bool ProcessorBase::takeSession()
{
    JUCE_ASSERT_MESSAGE_THREAD
    {
        const juce::ScopedLock sl (sessionLock);
        if (waiting == nullptr) return true;
    }
    const Turn turnHere (*this);
    return turnHere.isMine() && putIn() < mostInOneGo;
}

/** The rest follows on the message thread, once for all sessions that arrive until then. */
void ProcessorBase::tellRestored()
{
    untold = true;
    if (tellingRestored.exchange (true)) return;
    const bool sent = juce::MessageManager::callAsync ([safe = self]
    {
        auto* p = safe.get();
        if (p == nullptr) return;
        p->tellingRestored = false;
        {
            const Turn turnHere (*p, std::chrono::milliseconds (0));
            if (! turnHere.isMine())                                 // (another thread's, or a host lets messages through while it is called)
            {
                juce::Timer::callAfterDelay (50, [safe] { if (auto* q = safe.get(); q != nullptr && q->untold) q->tellRestored(); });
                return;
            }
            p->untold = false;
            p->putIn();
        }
        p->presets.sessionRestored();
        p->undoManager.clearUndoHistory();
        p->changeQuietly ([p] { p->stateRestored(); });
    });
    if (! sent) tellingRestored = false;
}

//==============================================================================
void ProcessorBase::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement root ("STPluginState");
    root.setAttribute ("version", ST_PRODUCT_VERSION);

    // what the sound has learned belongs to the last session that came: if it hasn't been given that one's yet, that one says it
    const auto live = juce::MessageManager::existsAndIsCurrentThread() ? copyLiveState() : juce::ValueTree();
    juce::ValueTree window;
    uint32_t arrived = 0;
    bool soundCounts = false;
    {
        const juce::ScopedLock sl (sessionLock);
        window = copyUiState();
        arrived = arrivals;
        soundCounts = soundHasWindow;
    }
    if (soundCounts) addToSession (window);
    {
        // (whatever changes the state as a whole has said so here before the first value of it is set)
        const juce::ScopedLock sl (sessionLock);
        auto xml = stateOnItsWay();
        if (xml == nullptr) xml = live.isValid() ? live.createXml() : savedParts->createXml (savedParts->getState(), false);
        if (xml != nullptr) root.addChildElement (xml.release());
        if (arrivals != arrived) window = copyUiState();
    }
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
    const auto session = std::make_shared<Session>();
    session->state = part (stateType);
    session->window = part (windowType);
    session->fromHost = true;
    if (session->state.isValid()) prepareState (session->state, session->state, Origin::session);
    prepareWindow (session->window);
    {
        const juce::ScopedLock sl (sessionLock);
        if (waiting != nullptr)
        {
            if (! session->state.isValid()) { session->state = waiting->state; session->ownValues = waiting->ownValues; session->fromHost = waiting->fromHost; session->edited = waiting->edited; }
            if (! session->window.isValid()) { session->window = waiting->window; session->windowGiven = waiting->windowGiven; }
        }
        waiting = session;
        if (session->window.isValid() && ! session->windowGiven) soundHasWindow = false;
        ++arrivals;
    }
    {
        const Turn turnHere (*this);
        if (turnHere.isMine()) putIn();
    }
    tellRestored();
}

/** What apvts.replaceState() does for the sound, without the trees. */
void ProcessorBase::giveToSound (const juce::ValueTree& state)
{
    const auto values = savedParts->valuesIn (state);
    for (auto* p : getParameters())
        if (const auto v = values.find (dynamic_cast<juce::RangedAudioParameter*> (p)); v != values.end())
            if (const float value = v->second; ! juce::approximatelyEqual (value, apvts.getRawParameterValue (v->first->paramID)->load()))
                p->setValueNotifyingHost (v->first->convertTo0to1 (value));
    tellSessionListeners (state);
}

/** Writes what the parameters are now over a state's values. (What it doesn't say it only says afterwards if that isn't the default.) */
void ProcessorBase::keepCurrentValues (juce::ValueTree state) const
{
    const auto values = savedParts->valuesIn (state);
    for (auto* p : getParameters())
    {
        const auto v = values.find (dynamic_cast<juce::RangedAudioParameter*> (p));
        if (v == values.end()) continue;
        const auto& id = v->first->paramID;
        const float now = apvts.getRawParameterValue (id)->load();
        if (juce::approximatelyEqual ((float) v->second, now)) continue;
        auto child = state.getChildWithProperty (idProperty, id);
        if (! child.isValid())
        {
            child = juce::ValueTree (valueType, { { idProperty, id } });
            state.appendChild (child, nullptr);
        }
        child.setProperty (valueProperty, now, nullptr);
    }
}

//==============================================================================
/** What apvts.copyState() gives, with a session that waits; not valid while the state is being changed as a whole. */
juce::ValueTree ProcessorBase::copyLiveState()
{
    takeSession();
    {
        const juce::ScopedLock sl (sessionLock);
        if (incoming.isValid() || (waiting != nullptr && waiting->state.isValid())) return {};
    }
    return apvts.copyState();
}

juce::ValueTree ProcessorBase::copyStateOf (juce::AudioProcessorValueTreeState& s)
{
    auto* p = dynamic_cast<ProcessorBase*> (&s.processor);
    if (p == nullptr) return s.copyState();
    const auto live = p->copyLiveState();
    const juce::ScopedLock sl (p->sessionLock);
    const auto xml = p->stateOnItsWay();                             // (or one that has come just now)
    return xml != nullptr ? juce::ValueTree::fromXml (*xml) : live;
}

bool ProcessorBase::replaceStateOf (juce::AudioProcessorValueTreeState& s, const juce::ValueTree& state, const juce::StringArray& keep)
{
    auto next = state.createCopy();
    const auto keepValues = [&] (const std::map<juce::RangedAudioParameter*, juce::var>& ofSession)
    {
        for (const auto& id : keep)
            if (auto* p = s.getParameter (id))
                if (auto child = next.getChildWithProperty (idProperty, id); child.isValid())
                {
                    const auto its = ofSession.find (p);
                    child.setProperty (valueProperty, its != ofSession.end() ? its->second : juce::var (p->convertFrom0to1 (p->getValue())), nullptr);
                }
    };
    auto* p = dynamic_cast<ProcessorBase*> (&s.processor);
    if (p == nullptr)
    {
        keepValues ({});
        s.replaceState (next);
        return true;
    }
    const Turn turnHere (*p);
    if (turnHere.isMine() && p->putIn() < mostInOneGo)
    {
        keepValues ({});
        p->say (next.createCopy());
        s.replaceState (next);
        p->say ({});
        return p->putIn() == 0;
    }
    // whoever is in the middle of another change finds it when that is done
    const auto session = std::make_shared<Session>();
    session->state = next;
    {
        const juce::ScopedLock sl (p->sessionLock);
        const auto last = p->waiting;
        if (last != nullptr && last->state.isValid() && last->ownValues) keepValues (p->savedParts->valuesIn (last->state));
        else keepValues ({});
        if (last != nullptr) { session->window = last->window; session->windowGiven = last->windowGiven; }
        p->waiting = session;
    }
    p->tellRestored();
    return false;
}

uint32_t ProcessorBase::getArrivals (juce::AudioProcessorValueTreeState& s)
{
    auto* p = dynamic_cast<ProcessorBase*> (&s.processor);
    if (p == nullptr) return 0;
    const juce::ScopedLock sl (p->sessionLock);
    return p->arrivals;
}

void ProcessorBase::setPropertiesOf (juce::AudioProcessorValueTreeState& s, const juce::NamedValueSet& properties, uint32_t arrived)
{
    for (const auto& property : properties) s.state.setProperty (property.name, property.value, nullptr);
    auto* p = dynamic_cast<ProcessorBase*> (&s.processor);
    if (p == nullptr) return;
    const juce::ScopedLock sl (p->sessionLock);
    if (p->waiting == nullptr || p->waiting == p->taken || ! p->waiting->state.isValid() || p->arrivals != arrived) return;
    // (whoever has the turn may be reading that tree: another takes its place)
    auto named = p->waiting->state.createCopy();
    for (const auto& property : properties) named.setProperty (property.name, property.value, nullptr);
    p->waiting->state = named;
    p->waiting->edited = true;
}

/** In one's turn, before the first value is set: what a host that saves meanwhile gets, whatever has been set by then. */
void ProcessorBase::say (const juce::ValueTree& stateOnItsWay)
{
    const juce::ScopedLock sl (sessionLock);
    incoming = stateOnItsWay;
    if (incoming.isValid()) incomingSaved = false;
}

/** The state as it is now, without writing late values into the tree: that would be a step in the history. */
juce::ValueTree ProcessorBase::copySavedState() const
{
    const auto xml = savedParts->createXml (savedParts->getState(), false);
    return xml != nullptr ? juce::ValueTree::fromXml (*xml) : juce::ValueTree();
}

//==============================================================================
/** Whether the state is another one than the host knows, apart from the values: those it hears of itself. */
bool ProcessorBase::isNews() const
{
    const auto now = savedParts->getState();
    return known.isValid() && known != now && ! known.isEquivalentTo (now);
}

void ProcessorBase::tellNews()
{
    {
        const juce::ScopedLock sl (sessionLock);
        if (waiting != nullptr || incoming.isValid())                // in the middle of something: a session may still replace it
        {
            notice->soon();
            return;
        }
    }
    if (isNews()) tellHost();
}

/** (The latency hasn't changed, but JUCE tells the hosts of an AU nothing without it.) */
void ProcessorBase::tellHost()
{
    const auto before = std::exchange (known, savedParts->getState());
    const bool named = before.isValid() && PresetManager::getNameIn (before) != PresetManager::getNameIn (known);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged (true).withLatencyChanged (true).withProgramChanged (named));
}

void ProcessorBase::changeQuietly (const std::function<void()>& change)
{
    const bool news = isNews();                                      // (an edit from just before: that is told as it is)
    change();
    if (! news) known = savedParts->getState();
}

void ProcessorBase::changeQuietly (juce::AudioProcessorValueTreeState& s, const std::function<void()>& change)
{
    if (auto* p = dynamic_cast<ProcessorBase*> (&s.processor)) p->changeQuietly (change);
    else change();
}

//==============================================================================
/** One step sets many values, and a host is called with each: if it saves then, it gets the state from before the step, and is told
    afterwards that there is a newer one. */
void ProcessorBase::inHistory (const std::function<void()>& step)
{
    bool saved = false;
    {
        const Turn turnHere (*this);
        if (! turnHere.isMine() || putIn() == mostInOneGo) return;
        say (copySavedState());
        step();
        say ({});
        {
            const juce::ScopedLock sl (sessionLock);
            saved = std::exchange (incomingSaved, false);
        }
        if (putIn() > 0) saved = false;                              // (that is newer than the step, and the host's own if it was a session)
    }
    if (saved) tellHost();
}

void ProcessorBase::undoLastStep()
{
    inHistory ([this]
    {
        apvts.copyState();
        undoManager.undo();
        dropRounding();
    });
}

void ProcessorBase::jumpInHistory (int steps)
{
    inHistory ([this, steps]
    {
        for (int i = steps; i < 0; ++i) undoManager.undo();
        for (int i = steps; i > 0; --i) undoManager.redo();
        dropRounding();
    });
}

/** Right after a step in the history: a value that went to 0..1 and back can differ in its last digit, or was between two steps of its
    parameter. Written a moment later that would be a step of its own and end the redo list, so the state gets it now, past the history.
    What differs by more has been moved by somebody else meanwhile: that is an edit. */
void ProcessorBase::dropRounding()
{
    for (auto child : apvts.state)
    {
        if (! savedParts->isValue (child) || ! child.hasProperty (valueProperty)) continue;
        const auto id = child[idProperty].toString();
        const auto& p = *apvts.getParameter (id);
        const auto now = apvts.getRawParameterValue (id)->load(), written = (float) child[valueProperty];
        const auto made = p.convertFrom0to1 (p.convertTo0to1 (written));
        if (! juce::exactlyEqual (now, written) && std::abs (p.convertTo0to1 (now) - p.convertTo0to1 (made)) <= 1.0e-6f)
            child.setProperty (valueProperty, now, nullptr);
    }
}

} // namespace st
