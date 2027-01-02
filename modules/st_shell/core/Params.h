#pragma once

namespace st::params
{

/** Ranges ------------------------------------------------------------------ */
inline juce::NormalisableRange<float> linear (float min, float max, float interval = 0.0f)
{
    return { min, max, interval };
}

/** Logarithmic (frequency-style) range. */
inline juce::NormalisableRange<float> logarithmic (float min, float max)
{
    return { min, max,
             [] (float s, float e, float t) { return s * std::pow (e / s, t); },
             [] (float s, float e, float v) { return std::log (v / s) / std::log (e / s); },
             [] (float s, float e, float v) { return juce::jlimit (s, e, v); } };
}

/** Range with a skew so that `centre` sits at the middle of the knob travel. */
inline juce::NormalisableRange<float> skewed (float min, float max, float centre, float interval = 0.0f)
{
    juce::NormalisableRange<float> r (min, max, interval);
    r.setSkewForCentre (centre);
    return r;
}

/** Text formatting ---------------------------------------------------------- */
juce::String formatHz (float hz, bool withUnit = true);
juce::String formatDb (float db, int decimals = 1, bool withUnit = true, bool showPlus = true);
juce::String formatPercent (float pct, bool bipolar = false);
juce::String formatMs (float ms);
juce::String formatRatio (float ratio);
/** "1k", "1.5 kHz", "1,5k", "250" and note names ("A4" = 440 Hz, "C#3+13" with cents). 0 if there is no number in it. */
float parseHz (const juce::String&);
/** "-6", "+3.5 dB", "-3,5", "-inf", and amplitude ratios: "2x" = +6 dB, "50%" = -6 dB. 0 if there is no number in it. */
float parseDb (const juce::String&);

/** Rewrites the numbers in a typed text with a decimal point, without group marks and with a plain minus, for a parser that
    knows only those: "-3,5 dB" -> "-3.5 dB", "1.250,5" -> "1250.5". One comma before exactly three digits ("1,250") can mean
    either; the caller says what it is. */
enum class LoneComma { decimal, group, leave };
juce::String plainNumbers (const juce::String&, LoneComma = LoneComma::decimal);

/** What a typed text means to a parameter (0..1), or nothing when it says nothing to it: no number in it and no word that the
    parameter knows ("Off", "-inf", an entry of a list). Reads decimal commas also for parsers that don't. */
std::optional<float> readValue (const juce::RangedAudioParameter&, const juce::String& typed);

/** The plain value of a parameter that a second one continues below its minimum (Knob::setLowerRange): the second one's while the
    first is at its minimum and the second below its own maximum, otherwise the first one's. Any thread. */
float joinedValue (const juce::RangedAudioParameter& main, const juce::RangedAudioParameter& lower) noexcept;
bool isInLowerRange (const juce::RangedAudioParameter& main, const juce::RangedAudioParameter& lower) noexcept;

/** Attribute presets for juce::AudioParameterFloat */
juce::AudioParameterFloatAttributes hzAttributes();
juce::AudioParameterFloatAttributes dbAttributes (int decimals = 1);
juce::AudioParameterFloatAttributes percentAttributes (bool bipolar = false);
juce::AudioParameterFloatAttributes msAttributes();
juce::AudioParameterFloatAttributes ratioAttributes();

/** Builders. The parameters of a first release have version hint 1 and keep it, so hosts keep automation across updates. Those a
    later version adds get a higher one: the parameter list of an Audio Unit is sorted by it, and the old ones stay where they are. */
std::unique_ptr<juce::AudioParameterFloat> makeFloat (const juce::String& id, const juce::String& name,
                                                      juce::NormalisableRange<float> range, float def,
                                                      juce::AudioParameterFloatAttributes attrs = {}, int versionHint = 1);
std::unique_ptr<juce::AudioParameterBool>  makeBool (const juce::String& id, const juce::String& name, bool def, int versionHint = 1);
std::unique_ptr<juce::AudioParameterChoice> makeChoice (const juce::String& id, const juce::String& name,
                                                        const juce::StringArray& choices, int def, int versionHint = 1);

/** Cached raw-value pointer for fast audio-thread reads. */
struct Ref
{
    std::atomic<float>* ptr = nullptr;
    juce::RangedAudioParameter* param = nullptr;

    void bind (juce::AudioProcessorValueTreeState& s, const juce::String& id)
    {
        ptr = s.getRawParameterValue (id);
        param = s.getParameter (id);
        jassert (ptr != nullptr && param != nullptr);
    }

    float get() const noexcept      { return ptr->load (std::memory_order_relaxed); }
    int   getInt() const noexcept   { return (int) std::lround (get()); }
    bool  getBool() const noexcept  { return get() >= 0.5f; }
};

/** Tells the audio thread whether any parameter has changed since it last asked: for processors with hundreds of
    parameters that would otherwise read them all in every block to find them as they were.

        if (changes.take()) readSettings();       // the first time always true

    Make it a member after everything the parameters are created with. Not for parameters that are modulated. */
class ChangeWatcher : private juce::AudioProcessorValueTreeState::Listener
{
public:
    explicit ChangeWatcher (juce::AudioProcessorValueTreeState& s) : state (s) { forAll ([this] (const juce::String& id) { state.addParameterListener (id, this); }); }
    ~ChangeWatcher() override { forAll ([this] (const juce::String& id) { state.removeParameterListener (id, this); }); }

    /** True if something has changed since the last call. Any thread, no locks. */
    bool take() noexcept { return changed.load (std::memory_order_relaxed) && changed.exchange (false, std::memory_order_acq_rel); }
    void mark() noexcept { gen.fetch_add (1, std::memory_order_release); changed.store (true, std::memory_order_release); }
    /** Monotonic change counter (for background workers to skip polling when idle). */
    uint32_t generation() const noexcept { return gen.load (std::memory_order_acquire); }
    /** Optional worker thread to notify immediately on message-thread parameter edits (never called from audio thread). */
    void setWakeThread (juce::Thread* t) noexcept { wakeThread.store (t, std::memory_order_release); }

private:
    // a listener of the state (not of the parameter itself): called after the value that Ref reads has been written
    void parameterChanged (const juce::String&, float) override
    {
        mark();
        if (auto* t = wakeThread.load (std::memory_order_acquire))
            if (auto* mm = juce::MessageManager::getInstanceWithoutCreating())
                if (mm->isThisTheMessageThread())
                    t->notify();
    }

    template <typename F> void forAll (F&& f)
    {
        for (auto* p : state.processor.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
                if (state.getParameter (r->paramID) != nullptr) f (r->paramID);
    }

    juce::AudioProcessorValueTreeState& state;
    std::atomic<bool> changed { true };
    std::atomic<uint32_t> gen { 1 };
    std::atomic<juce::Thread*> wakeThread { nullptr };
};

} // namespace st::params
