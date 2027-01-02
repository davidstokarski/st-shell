#pragma once

// What a plug-in costs the computer while it runs, as a DAW's performance meter or the task manager shows it: the real
// editor in a real window, audio at the speed it would play, the processor time of the whole program and of the two
// threads that matter. Test tools only, never in a plug-in build.
//
//   st::LoadTest load (processor);
//   load.run ("window closed", false, false);     // name, window open, audio playing
//   load.run ("playing", true, true);
//
// Numbers are percent of one core. "window" is the message thread (analysers, drawing), "audio" the audio thread,
// "all" the whole program: the graphics library's own threads are in there too. On a Mac the instructions executed are the
// steadier measure for comparing two versions: the processor time also changes with the clock and the kind of core.
#include <st_shell/st_shell.h>
#include "st_test_app.h"

#if JUCE_MAC || JUCE_LINUX
 #include <ctime>
 #include <sys/resource.h>
#endif
#if JUCE_MAC
 #include <libproc.h>
#endif

namespace st
{
/** Processor seconds used so far, by the calling thread or by the whole program. */
namespace cputime
{
   #if JUCE_WINDOWS
    // Windows' own times for threads grow in steps of about 16 ms, too coarse for work done once per frame: count cycles.
    inline double cyclesPerSecond()
    {
        static const double rate = []
        {
            double best = 0.0;
            for (int i = 0; i < 8; ++i)     // (a pause of this thread makes one round slower, never faster)
            {
                ULONG64 c0 = 0, c1 = 0;
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                QueryThreadCycleTime (GetCurrentThread(), &c0);
                while (juce::Time::getMillisecondCounterHiRes() - t0 < 10.0) {}
                QueryThreadCycleTime (GetCurrentThread(), &c1);
                best = juce::jmax (best, 1000.0 * (double) (c1 - c0) / (juce::Time::getMillisecondCounterHiRes() - t0));
            }
            return best;
        }();
        return rate;
    }
    inline double thread()  { ULONG64 c = 0; return QueryThreadCycleTime (GetCurrentThread(), &c) ? (double) c / cyclesPerSecond() : 0.0; }
    inline double process() { ULONG64 c = 0; return QueryProcessCycleTime (GetCurrentProcess(), &c) ? (double) c / cyclesPerSecond() : 0.0; }
   #else
    inline double clock (clockid_t id) { timespec t {}; clock_gettime (id, &t); return (double) t.tv_sec + 1.0e-9 * (double) t.tv_nsec; }
    inline double thread()  { return clock (CLOCK_THREAD_CPUTIME_ID); }
    inline double process() { return clock (CLOCK_PROCESS_CPUTIME_ID); }
   #endif

    /** Instructions the whole program has executed, where the system counts them (else 0). Unlike the processor time they don't
        depend on how fast the processor happens to run or on which kind of core: compare two versions by them. */
    inline double instructions()
    {
       #if JUCE_MAC
        rusage_info_v4 info {};
        if (proc_pid_rusage (getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*> (&info)) == 0) return (double) info.ri_instructions;
       #endif
        return 0.0;
    }
}

class LoadTest
{
public:
    struct Result { double all = 0.0, window = 0.0, audio = 0.0, framesPerSecond = 0.0, instructions = 0.0; };

    explicit LoadTest (juce::AudioProcessor& p, double rate = 48000.0, int block = 512) : proc (p), sampleRate (rate), blockSize (block)
    {
        // some seconds of something like music, made beforehand: a beat, a bass line, chords and air
        music.setSize (2, (int) sampleRate * 4);
        juce::Random rng (11);
        float low = 0.0f, mid = 0.0f;
        for (int i = 0; i < music.getNumSamples(); ++i)
        {
            const double t = (double) i / sampleRate, beat = std::fmod (t, 0.5), off = std::fmod (t + 0.25, 0.5);
            const float white = rng.nextFloat() * 2.0f - 1.0f;
            low += 0.02f * (white - low);
            mid += 0.25f * (white - mid);
            const double kick = std::exp (-beat * 14.0) * std::sin (juce::MathConstants<double>::twoPi * (52.0 * beat + 9.0 * (1.0 - std::exp (-beat * 40.0))));
            const double notes[] = { 55.0, 65.4, 49.0, 73.4 };
            const double root = notes[(int) t % 4];
            double tone = 0.18 * std::sin (juce::MathConstants<double>::twoPi * root * t);
            for (double k : { 4.0, 5.0, 6.0, 8.0, 12.0 }) tone += 0.035 * std::sin (juce::MathConstants<double>::twoPi * root * k * t);
            const float v = (float) (0.45 * kick + tone) + 0.35f * low + 0.05f * mid + 0.12f * (float) std::exp (-off * 60.0) * white;
            music.setSample (0, i, 0.7f * v + 0.02f * mid);
            music.setSample (1, i, 0.7f * v - 0.02f * mid);
        }
    }

    ~LoadTest() { close(); }

    /** What the window is set to before it is measured (a view, a selection); called with the open editor. */
    std::function<void (juce::AudioProcessorEditor&)> prepareEditor;
    double settleSeconds = 1.0, measureSeconds = 3.0;
    bool playNotes = false;     // for instruments: chords, two a second, instead of the music
    float windowScale = 1.0f;

    Result run (const juce::String& name, bool windowOpen, bool playing)
    {
        if (windowOpen) open(); else close();

        Audio audio (*this, playing);
        audio.startThread (juce::Thread::Priority::highest);
        pumpMessages (settleSeconds);
        if (windowOpen && ! playing) waitUntilStill();

       #if ST_PROFILE
        profile::reset();
       #endif
        const double all0 = cputime::process(), window0 = cputime::thread(), audio0 = audio.used.load(), work0 = cputime::instructions(), t0 = now();
        const int frames0 = window != nullptr ? window->frames : 0;
        pumpMessages (measureSeconds);
        const double seconds = now() - t0;
        Result r;
        r.all = 100.0 * (cputime::process() - all0) / seconds;
        r.window = 100.0 * (cputime::thread() - window0) / seconds;
        r.audio = 100.0 * (audio.used.load() - audio0) / seconds;
        r.instructions = (cputime::instructions() - work0) / seconds;
        r.framesPerSecond = window != nullptr ? (window->frames - frames0) / seconds : 0.0;
        audio.stopThread (2000);

        std::cout << "  " << name.paddedRight (' ', 44) << " all " << juce::String (r.all, 1).paddedLeft (' ', 6) << " %   window "
                  << juce::String (r.window, 1).paddedLeft (' ', 6) << " %   audio " << juce::String (r.audio, 2).paddedLeft (' ', 5) << " %";
        if (windowOpen) std::cout << "   " << juce::String (r.framesPerSecond, 1) << " frames/s, " << juce::String (r.framesPerSecond > 0.5 ? r.window * 10.0 / r.framesPerSecond : 0.0, 2) << " ms each";
        if (r.instructions > 0.0) std::cout << "   " << juce::String (juce::roundToInt (r.instructions * 1.0e-6)) << " M instructions/s";
        std::cout << std::endl;
       #if ST_PROFILE
        for (auto* e : profile::entries())
            if (e->calls > 0) std::cout << "        " << juce::String (e->name).paddedRight (' ', 34) << juce::String (e->ms / e->calls, 3).paddedLeft (' ', 8) << " ms x "
                                        << juce::String (e->calls / seconds, 0).paddedLeft (' ', 4) << "/s = " << juce::String (0.1 * e->ms / seconds, 2).paddedLeft (' ', 6) << " %" << std::endl;
       #endif
        return r;
    }

    void close() { window.reset(); }

private:
    /** Silent: until an analyser has fallen and nothing moves any more (or 6 s: then something does all the time). */
    void waitUntilStill()
    {
        for (int i = 0, before = window->frames; i < 12; ++i, before = window->frames)
        {
            pumpMessages (0.5);
            if (window->frames - before <= 3) return;
        }
    }

    static double now() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

    /** Holds the editor like a host's window does, and counts how often something in it is drawn. */
    struct Window : juce::Component
    {
        Window (juce::AudioProcessorEditor* e, float scale) : editor (e)
        {
            setOpaque (true);
            if (auto* st = dynamic_cast<EditorBase*> (e); st != nullptr && ! juce::exactlyEqual (scale, 1.0f)) st->setScale (st->getScale() * scale);
            addAndMakeVisible (*editor);
            setSize (editor->getWidth(), editor->getHeight());
            addToDesktop (juce::ComponentPeer::windowHasTitleBar);
            setTopLeftPosition (60, 60);
            setVisible (true);
            toFront (false);
        }
        ~Window() override
        {
            if (auto* owner = editor->getAudioProcessor()) owner->editorBeingDeleted (editor.get());
            editor.reset();
        }
        void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
        void paintOverChildren (juce::Graphics&) override { ++frames; }
        std::unique_ptr<juce::AudioProcessorEditor> editor;
        int frames = 0;
    };

    /** The host's audio thread: a block each time one is due. */
    struct Audio : juce::Thread
    {
        Audio (LoadTest& l, bool p) : juce::Thread ("host audio"), owner (l), playing (p) {}
        void run() override
        {
            juce::AudioBuffer<float> io (juce::jmax (2, owner.proc.getTotalNumInputChannels(), owner.proc.getTotalNumOutputChannels()), owner.blockSize);
            juce::MidiBuffer midi;
            const double base = cputime::thread(), start = now();
            juce::int64 done = 0;
            while (! threadShouldExit())
            {
                io.clear();
                if (playing && owner.playNotes)
                {
                    const auto every = (juce::int64) (owner.sampleRate * 0.5);
                    const auto at = (done + every - 1) / every * every;      // the next beat, if it falls into this block
                    if (at < done + owner.blockSize)
                    {
                        const int root = 48 + (int) ((at / every * 5) % 12), offset = (int) (at - done);
                        for (int n : { 0, 4, 7 }) if (at > 0) midi.addEvent (juce::MidiMessage::noteOff (1, 48 + (int) ((at / every * 5 + 7) % 12) + n), offset);
                        for (int n : { 0, 4, 7 }) midi.addEvent (juce::MidiMessage::noteOn (1, root + n, 0.8f), offset);
                    }
                }
                else if (playing)
                    for (int c = 0; c < 2; ++c)
                        for (int i = 0; i < owner.blockSize; ++i)
                            io.setSample (c, i, owner.music.getSample (c, (int) ((done + i) % owner.music.getNumSamples())));
                {
                    const juce::ScopedLock lock (owner.proc.getCallbackLock());
                    if (! owner.proc.isSuspended()) owner.proc.processBlock (io, midi);
                }
                midi.clear();
                done += owner.blockSize;
                used.store (cputime::thread() - base);
                const double wait = start + (double) done / owner.sampleRate - now();
                if (wait > 0.0) juce::Thread::sleep (juce::jmax (1, (int) (wait * 1000.0)));
            }
        }
        LoadTest& owner;
        const bool playing;
        std::atomic<double> used { 0.0 };
    };

    void open()
    {
        if (window == nullptr) window = std::make_unique<Window> (proc.createEditorIfNeeded(), windowScale);
        if (prepareEditor) prepareEditor (*window->editor);
    }

    juce::AudioProcessor& proc;
    const double sampleRate;
    const int blockSize;
    juce::AudioBuffer<float> music;
    std::unique_ptr<Window> window;
};

/** The usual measurement as a mode of a plug-in's test program (`--load`): the window closed and open, playing and silent, then
    each of `states` (a name, and what sets the plug-in up for it) playing.
      --only closed,open,<state>   some of them          --playing          without the silent run
      --wake                       silent and then playing again in the same window, each state too: 1 as the result if one of
                                   them stands still then (what rests in silence has to move with the first sound)
      --preset <number>            with that preset      --seconds, --scale how long, and how large the window is */
inline int runLoadTool (ProcessorBase& p, const juce::StringArray& args, const std::vector<std::pair<juce::String, std::function<void()>>>& states = {})
{
    auto value = [&args] (const char* name) { return args.contains (name) ? args[args.indexOf (name) + 1] : juce::String(); };
    auto only = juce::StringArray::fromTokens (value ("--only"), ",", "");
    if (only.isEmpty() && args.contains ("--only")) only.add ({});
    juce::StringArray there { "closed", "open" };
    for (auto& s : states) there.add (s.first);
    if (! partsExist (only, there)) return 2;

    const bool instrument = p.getTotalNumInputChannels() == 0;
    p.setPlayConfigDetails (instrument ? 0 : 2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    if (args.contains ("--preset")) p.presets.loadPreset (value ("--preset").getIntValue());

    LoadTest load (p);
    load.playNotes = instrument;
    if (args.contains ("--seconds")) load.measureSeconds = value ("--seconds").getDoubleValue();
    if (args.contains ("--scale")) load.windowScale = value ("--scale").getFloatValue();
    auto part = [&only] (const juce::String& name) { return only.isEmpty() || only.contains (name); };

    const bool wake = args.contains ("--wake");
    int asleep = 0;
    auto again = [&] (const juce::String& name)
    {
        load.run (name + ", silent", true, false);
        const double settle = std::exchange (load.settleSeconds, 0.3);
        const auto after = load.run (name + ", playing again", true, true);
        load.settleSeconds = settle;
        if (after.framesPerSecond >= 10.0) return;
        ++asleep;
        std::cout << "  " << name << ": DOES NOT WAKE UP" << std::endl;
    };

    if (part ("closed")) load.run ("window closed, playing", false, true);
    if (part ("open"))
    {
        load.run ("window open, playing", true, true);
        if (wake) again ("window open");
        else if (! args.contains ("--playing")) load.run ("window open, silent", true, false);
        load.close();
    }
    for (auto& [name, setUp] : states)
    {
        if (setUp) setUp();                 // (always: a later one may build on it)
        if (! part (name)) continue;
        load.run (name + ", playing", true, true);
        if (wake) again (name);
        load.close();
    }
    return asleep > 0 ? 1 : 0;
}
} // namespace st
