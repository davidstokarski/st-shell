#pragma once

namespace st
{

/** For what a sound needs from the state besides its parameters. A host may restore a session on a thread of its own and render at
    once; apvts.state follows a moment later, on the message thread. A listener is given the session's state right then, by the
    thread that restores: read what the sound needs from it, and don't touch apvts.state there. When apvts.state has it, the tree's
    own listeners hear of it as of any other change. (st::mod::ModMatrix is one, by itself.) */
class SessionListener
{
public:
    virtual ~SessionListener() = default;
    virtual void sessionArrived (const juce::ValueTree& state) = 0;

    /** Implemented by st::ProcessorBase. */
    class Source
    {
    public:
        virtual ~Source() = default;
        void addSessionListener (SessionListener* l)    { const juce::ScopedLock sl (lock); listeners.addIfNotAlreadyThere (l); }
        void removeSessionListener (SessionListener* l) { const juce::ScopedLock sl (lock); listeners.removeFirstMatchingValue (l); }

    protected:
        void tellSessionListeners (const juce::ValueTree& state)
        {
            const juce::ScopedLock sl (lock);
            for (auto* l : listeners) l->sessionArrived (state);
        }

    private:
        juce::CriticalSection lock;
        juce::Array<SessionListener*> listeners;
    };
};

} // namespace st
