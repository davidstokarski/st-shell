// ST Shell modulation tests. Console app; exit code = number of failed checks.

#include <st_shell/st_shell.h>
#include <st_shell/testing/st_gestures.h>
#include <st_shell/testing/st_test_app.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>

//==============================================================================
// Allocation tracking (best effort: counts operator new while armed, on the thread that armed it: JUCE's timer and message
// threads allocate now and then, and that is not the audio path).
static thread_local bool gTrackAllocs = false;
static std::atomic<bool> gTrackOthers { false };   // for information: allocations on other threads meanwhile
static std::atomic<int> gOtherAllocs { 0 };
static std::atomic<int> gAllocCount { 0 };

static void noteAlloc()
{
    if (gTrackAllocs) gAllocCount.fetch_add (1);
    else if (gTrackOthers.load (std::memory_order_relaxed)) gOtherAllocs.fetch_add (1);
}

void* operator new (std::size_t n)
{
    noteAlloc();
    if (void* p = std::malloc (n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
void* operator new[] (std::size_t n)
{
    noteAlloc();
    if (void* p = std::malloc (n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept                 { std::free (p); }
void operator delete[] (void* p) noexcept               { std::free (p); }
void operator delete (void* p, std::size_t) noexcept    { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept  { std::free (p); }

namespace
{
int gChecks = 0, gFailures = 0;

void check (bool ok, const std::string& what)
{
    ++gChecks;
    if (! ok)
        ++gFailures;
    std::printf ("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
}

std::string fmt (const char* f, ...)
{
    char buf[512];
    va_list args;
    va_start (args, f);
    std::vsnprintf (buf, sizeof (buf), f, args);
    va_end (args);
    return buf;
}

using namespace st::mod;

juce::AudioProcessorValueTreeState::ParameterLayout makeLayout (const Config& cfg)
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (st::params::makeFloat ("drive", "Drive", st::params::linear (0.0f, 10.0f), 5.0f));
    layout.add (st::params::makeFloat ("mix", "Mix", st::params::linear (0.0f, 100.0f), 100.0f));
    layout.add (st::params::makeFloat ("tone", "Tone", st::params::linear (-1.0f, 1.0f), 0.0f));
    ModMatrix::addParameters (layout, cfg);
    return layout;
}

struct TestProcessor : juce::AudioProcessor
{
    explicit TestProcessor (const Config& cfg)
        : apvts (*this, &undo, "STATE", makeLayout (cfg)) {}
    TestProcessor (const Config&, juce::AudioProcessorValueTreeState::ParameterLayout layout)
        : apvts (*this, &undo, "STATE", std::move (layout)) {}

    const juce::String getName() const override { return "Test"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    juce::UndoManager undo;
    juce::AudioProcessorValueTreeState apvts;
};

void setParam (juce::AudioProcessorValueTreeState& s, const juce::String& id, float plain)
{
    auto* p = s.getParameter (id);
    p->setValueNotifyingHost (p->convertTo0to1 (plain));
}

constexpr double kSr = 48000.0;
constexpr int kChunk = 64;

/** Runs the matrix and measures the frequency of LFO 1 from interpolated upward zero crossings. */
double measureLfoHz (ModMatrix& m, double seconds, bool transport, double bpm = 120.0)
{
    const int hostBlock = 512;
    const auto total = (std::int64_t) (seconds * kSr);
    double prevV = 0.0, prevT = 0.0;
    double firstCross = -1.0, lastCross = -1.0;
    int crossings = 0;
    bool first = true;

    for (std::int64_t pos = 0; pos < total; pos += hostBlock)
    {
        juce::AudioPlayHead::PositionInfo info;
        info.setIsPlaying (transport);
        info.setBpm (bpm);
        info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
        info.setPpqPosition ((double) pos / kSr * bpm / 60.0);
        m.setTransport (info);

        for (int off = 0; off < hostBlock; off += kChunk)
        {
            m.advance (kChunk);
            const double t = (double) (pos + off) / kSr;
            const double v = m.getSourceValue (0);
            if (! first && prevV < 0.0 && v >= 0.0)
            {
                const double tc = prevT + (t - prevT) * (-prevV / (v - prevV));
                if (firstCross < 0.0) firstCross = tc;
                lastCross = tc;
                ++crossings;
            }
            prevV = v;
            prevT = t;
            first = false;
        }
    }

    return crossings > 1 ? (double) (crossings - 1) / (lastCross - firstCross) : 0.0;
}

//==============================================================================
void testPersistence()
{
    std::printf ("Routing persistence / replaceState / undo\n");
    Config cfg;
    TestProcessor proc (cfg);
    ModMatrix m (proc.apvts, cfg);
    const int drive = m.addTarget ("drive");
    const int mix = m.addTarget ("mix");
    m.prepare (kSr, 512);

    check (drive == 0 && mix == 1, "target indices");
    check (m.addRouting (SourceId::lfo (0), "drive", 0.5f), "add routing lfo1->drive");
    check (m.addRouting (SourceId::macro (1), "mix", -0.3f), "add routing macro2->mix");
    check (! m.addRouting (SourceId::lfo (0), "tone", 0.5f), "unregistered target rejected");
    check (! m.addRouting (SourceId::lfo (7), "drive", 0.5f), "invalid source rejected");
    check (m.getNumRoutings() == 2, "two routings");
    check (m.getRoutingsForTarget ("drive").size() == 1, "routings for target");
    check (m.getRoutingsForSource (SourceId::macro (1)).size() == 1, "routings for source");

    auto saved = proc.apvts.copyState();
    const auto xml = saved.toXmlString();
    check (xml.contains ("MODULATION") && xml.contains ("lfo1") && xml.contains ("macro2"), "routings serialised in apvts.state");

    // Undo / redo of an edit
    proc.undo.beginNewTransaction();
    m.setRoutingDepth (SourceId::lfo (0), "drive", 0.9f);
    m.setRoutingDepth (SourceId::lfo (0), "drive", 0.8f);
    check (std::abs (m.getRouting (SourceId::lfo (0), "drive")->depth - 0.8f) < 1e-6f, "depth set");
    proc.undo.undo();
    check (std::abs (m.getRouting (SourceId::lfo (0), "drive")->depth - 0.5f) < 1e-6f, "depth drags coalesce into one undo step");
    m.removeRouting (SourceId::macro (1), "mix");
    check (m.getNumRoutings() == 1, "removed");
    proc.undo.undo();
    check (m.getNumRoutings() == 2, "undo remove restores routing");

    // Replace with an empty state (e.g. preset without modulation)
    juce::ValueTree empty ("STATE");
    proc.apvts.replaceState (empty);
    check (m.getNumRoutings() == 0, "replaceState with no MODULATION clears routings");

    m.advance (kChunk);
    check (! m.isTargetModulated (drive), "audio side cleared after replaceState");

    // Restore saved state
    proc.apvts.replaceState (saved.createCopy());
    check (m.getNumRoutings() == 2, "replaceState restores routings");
    auto r = m.getRouting (SourceId::macro (1), "mix");
    check (r.has_value() && std::abs (r->depth + 0.3f) < 1e-6f, "restored depth");

    m.advance (kChunk);
    check (m.isTargetModulated (drive) && m.isTargetModulated (mix), "audio side picks up restored routings");

    // A second matrix built from a saved state (session reload) sees routings immediately.
    TestProcessor proc2 (cfg);
    proc2.apvts.replaceState (saved.createCopy());
    ModMatrix m2 (proc2.apvts, cfg);
    m2.addTarget ("drive");
    m2.addTarget ("mix");
    check (m2.getNumRoutings() == 2, "routings loaded on construction");

    // maxRoutings
    Config small;
    small.maxRoutings = 2;
    TestProcessor proc3 (small);
    ModMatrix m3 (proc3.apvts, small);
    m3.addTarget ("drive"); m3.addTarget ("mix"); m3.addTarget ("tone");
    m3.addRouting (SourceId::lfo (0), "drive");
    m3.addRouting (SourceId::lfo (1), "mix");
    check (! m3.addRouting (SourceId::lfo (2), "tone"), "maxRoutings enforced");
}

void testLfoFrequency()
{
    std::printf ("LFO frequency accuracy\n");
    Config cfg;
    TestProcessor proc (cfg);
    ModMatrix m (proc.apvts, cfg);
    m.addTarget ("drive");
    m.prepare (kSr, 512);

    for (float hz : { 0.5f, 2.0f, 7.3f })
    {
        setParam (proc.apvts, "mod_lfo1_rate", hz);
        m.reset();
        const double f = measureLfoHz (m, 12.0, false);
        check (std::abs (f - hz) / hz < 0.002, fmt ("free-run %.2f Hz measured %.4f Hz", hz, f));
    }

    setParam (proc.apvts, "mod_lfo1_sync", 1.0f);
    const auto divs = getLfoDivisionNames();
    struct Case { const char* div; double hz; };
    for (auto c : { Case { "1/4", 2.0 }, Case { "1/8T", 6.0 }, Case { "1 Bar", 0.5 }, Case { "1/16.", 16.0 / 3.0 } })
    {
        setParam (proc.apvts, "mod_lfo1_division", (float) divs.indexOf (c.div));
        m.reset();
        const double f = measureLfoHz (m, 12.0, true, 120.0);
        check (std::abs (f - c.hz) / c.hz < 0.002, fmt ("synced %s @120 BPM: expected %.3f Hz, measured %.4f Hz", c.div, c.hz, f));
    }

    // Synced but transport stopped: free-runs at the tempo rate.
    setParam (proc.apvts, "mod_lfo1_division", (float) divs.indexOf ("1/4"));
    m.reset();
    const double fs = measureLfoHz (m, 12.0, false, 120.0);
    check (std::abs (fs - 2.0) / 2.0 < 0.002, fmt ("synced, stopped transport: measured %.4f Hz", fs));

    // Phase lock: at the start of a beat the phase is 0 (+ offset).
    for (float offsetDeg : { 0.0f, 90.0f })
    {
        setParam (proc.apvts, "mod_lfo1_phase", offsetDeg);
        juce::AudioPlayHead::PositionInfo info;
        info.setIsPlaying (true);
        info.setBpm (120.0);
        info.setPpqPosition (37.0);
        m.setTransport (info);
        m.advance (kChunk);
        const float expected = offsetDeg / 360.0f;
        check (std::abs (m.getLfoPhase (0) - expected) < 1e-4f, fmt ("phase locked to PPQ (offset %.0f): %.5f", offsetDeg, m.getLfoPhase (0)));
    }
    setParam (proc.apvts, "mod_lfo1_phase", 0.0f);

    // Unipolar sine stays in 0..1 and random shapes stay in range.
    setParam (proc.apvts, "mod_lfo1_sync", 0.0f);
    setParam (proc.apvts, "mod_lfo1_rate", 5.0f);
    setParam (proc.apvts, "mod_lfo1_unipolar", 1.0f);
    float lo = 1.0f, hi = 0.0f;
    for (int i = 0; i < 4000; ++i) { m.advance (kChunk); lo = std::min (lo, m.getSourceValue (0)); hi = std::max (hi, m.getSourceValue (0)); }
    check (lo >= 0.0f && lo < 0.01f && hi <= 1.0f && hi > 0.99f, fmt ("unipolar range [%.3f, %.3f]", lo, hi));
    setParam (proc.apvts, "mod_lfo1_unipolar", 0.0f);

    for (auto shape : { LfoShape::randomStep, LfoShape::randomSmooth })
    {
        setParam (proc.apvts, "mod_lfo1_shape", (float) (int) shape);
        float maxJump = 0.0f, prev = 0.0f, mn = 1.0f, mx = -1.0f;
        int changes = 0;
        m.reset();
        for (int i = 0; i < 7500; ++i) // 10 s @ 5 Hz -> ~50 cycles
        {
            m.advance (kChunk);
            const float v = m.getSourceValue (0);
            if (i > 0) { maxJump = std::max (maxJump, std::abs (v - prev)); if (! juce::exactlyEqual (v, prev)) ++changes; }
            prev = v; mn = std::min (mn, v); mx = std::max (mx, v);
        }
        check (mn >= -1.0f && mx <= 1.0f && mx - mn > 0.5f, fmt ("random shape %d range [%.2f, %.2f]", (int) shape, mn, mx));
        if (shape == LfoShape::randomStep)
            check (changes >= 45 && changes <= 51, fmt ("random step changes once per cycle (%d changes)", changes));
        else
            check (maxJump < 0.1f, fmt ("random smooth is continuous (max jump %.3f)", maxJump));
    }
}

void testEnvelope()
{
    std::printf ("Envelope follower response\n");
    Config cfg;
    TestProcessor proc (cfg);
    ModMatrix m (proc.apvts, cfg);
    m.addTarget ("drive");
    m.prepare (kSr, 512);
    setParam (proc.apvts, "mod_env1_attack", 10.0f);
    setParam (proc.apvts, "mod_env1_release", 100.0f);
    setParam (proc.apvts, "mod_env1_gain", 0.0f);

    const int envIdx = cfg.numLfos; // flat source index of ENV 1
    std::vector<float> ones (kChunk, 1.0f), zeros (kChunk, 0.0f), quarter (kChunk, 0.25f);
    auto run = [&] (const std::vector<float>& sig, double ms)
    {
        const float* ch[2] = { sig.data(), sig.data() };
        const int n = (int) std::lround (ms * 0.001 * kSr / kChunk);
        for (int i = 0; i < n; ++i) { m.feedEnvelopeInput (0, ch, 2, kChunk); m.advance (kChunk); }
        return m.getSourceValue (envIdx);
    };

    // Output maps the follower level to 0..1 over a 48 dB range (0 dBFS + 0 dB gain = 1).
    auto expectedOut = [] (double level) { return (float) std::clamp ((48.0 + 20.0 * std::log10 (level)) / 48.0, 0.0, 1.0); };
    auto actualMs = [] (double ms) { return (double) std::lround (ms * 0.001 * kSr / kChunk) * kChunk / kSr * 1000.0; };

    check (run (zeros, 50.0) <= 0.0f, "silence -> 0");
    const float atTau = run (ones, 10.0);
    const float expA = expectedOut (1.0 - std::exp (-actualMs (10.0) / 10.0));
    check (std::abs (atTau - expA) < 0.005f, fmt ("attack: value after ~10 ms = %.4f (expect %.4f)", atTau, expA));
    const float settled = run (ones, 200.0);
    check (settled > 0.995f, fmt ("full-scale input settles at 1 (%.4f)", settled));
    const float rel = run (zeros, 100.0);
    const float expR = expectedOut (std::exp (-actualMs (100.0) / 100.0));
    check (std::abs (rel - expR) < 0.005f, fmt ("release: value after ~100 ms = %.4f (expect %.4f)", rel, expR));
    const float gone = run (zeros, 1500.0);
    check (gone < 0.01f, fmt ("decays to 0 (%.4f)", gone));

    setParam (proc.apvts, "mod_env1_gain", 12.0f);
    const float boosted = run (quarter, 300.0);
    check (boosted > 0.99f, fmt ("-12 dBFS input + 12 dB gain -> ~1 (%.4f)", boosted));
    setParam (proc.apvts, "mod_env1_gain", 0.0f);
    const float plain = run (quarter, 300.0);
    check (std::abs (plain - 0.75f) < 0.01f, fmt ("-12 dBFS input -> 0.75 (%.4f)", plain));
    check (m.getEnvelopeInputChoice (0) == 0, "envelope input choice");
}

void testClamping()
{
    std::printf ("Modulated value clamping / display\n");
    Config cfg;
    TestProcessor proc (cfg);
    ModMatrix m (proc.apvts, cfg);
    const int drive = m.addTarget ("drive");
    m.prepare (kSr, 512);

    m.addRouting (SourceId::macro (0), "drive", 1.0f);
    m.addRouting (SourceId::macro (1), "drive", 0.25f);
    setParam (proc.apvts, "mod_macro1", 100.0f);
    setParam (proc.apvts, "mod_macro2", 100.0f);
    m.advance (kChunk);

    check (std::abs (m.getOffset (drive) - 1.25f) < 1e-5f, "offsets sum across routings");
    check (juce::exactlyEqual (m.getModulatedNormalised (drive, 0.8f), 1.0f), "clamped to 1");
    check (m.getModulatedNormalised (drive, -0.5f) >= 0.0f, "clamped >= 0");
    check (juce::exactlyEqual (m.getModulatedNormalised (42, 0.3f), 0.3f), "unknown target returns base");
    check (juce::exactlyEqual (m.getModulatedNormalised (-1, 0.3f), 0.3f), "negative target returns base");

    m.setRoutingDepth (SourceId::macro (0), "drive", -1.0f);
    m.removeRouting (SourceId::macro (1), "drive");
    m.advance (kChunk);
    check (juce::exactlyEqual (m.getModulatedNormalised (drive, 0.2f), 0.0f), "clamped to 0");

    setParam (proc.apvts, "mod_macro1", 50.0f);
    m.advance (kChunk);
    check (std::abs (m.getModulatedNormalised (drive, 0.6f) - 0.1f) < 1e-5f, "macro 50% * depth -1 -> -0.5");
    setParam (proc.apvts, "drive", 6.0f); // normalised 0.6
    check (std::abs (m.getModulatedPlain (drive) - 1.0f) < 1e-4f, fmt ("modulated plain value %.4f", m.getModulatedPlain (drive)));

    auto d = m.getDisplay ("drive", 0.6f);
    check (d.active && std::abs (d.lo - 0.0f) < 1e-5f && std::abs (d.hi - 0.6f) < 1e-5f, fmt ("display range [%.3f, %.3f]", d.lo, d.hi));
    check (std::abs (d.current - 0.1f) < 1e-5f, "display current");

    // Bipolar LFO depth 0.3 around 0.5 -> [0.2, 0.8]
    m.clearRoutings();
    m.addRouting (SourceId::lfo (0), "drive", 0.3f);
    d = m.getDisplay ("drive", 0.5f);
    check (d.active && std::abs (d.lo - 0.2f) < 1e-5f && std::abs (d.hi - 0.8f) < 1e-5f, fmt ("bipolar display [%.3f, %.3f]", d.lo, d.hi));
    check (! m.getDisplay ("mix", 0.5f).active, "unregistered target not active");

    m.setRoutingEnabled (SourceId::lfo (0), "drive", false);
    m.advance (kChunk);
    check (! m.isTargetModulated (drive) && ! m.getDisplay ("drive", 0.5f).active, "disabled routing ignored");
}

void testNoAllocation()
{
    std::printf ("No allocation in audio paths\n");
    Config cfg;
    TestProcessor proc (cfg);
    ModMatrix m (proc.apvts, cfg);
    const int drive = m.addTarget ("drive");
    m.addTarget ("mix");
    m.prepare (kSr, 512);
    for (int i = 0; i < cfg.numLfos; ++i)
        m.addRouting (SourceId::lfo (i), i % 2 ? "drive" : "mix", 0.2f);
    m.addRouting (SourceId::envelope (0), "drive", 0.4f);
    setParam (proc.apvts, "mod_lfo2_sync", 1.0f);
    setParam (proc.apvts, "mod_lfo3_shape", (float) (int) LfoShape::randomSmooth);

    std::vector<float> sig (kChunk, 0.5f);
    const float* ch[2] = { sig.data(), sig.data() };
    juce::AudioPlayHead::PositionInfo info;
    info.setIsPlaying (true);
    info.setBpm (128.0);
    float sink = 0.0f;

    // routing change pending -> must be picked up without allocating
    m.setRoutingDepth (SourceId::lfo (0), "mix", 0.7f);

    // Sanity check that the tracker sees allocations at all.
    gAllocCount = 0;
    gTrackAllocs = true;
    { auto* probe = new juce::String ("probe"); delete probe; }
    gTrackAllocs = false;
    check (gAllocCount.load() > 0, "allocation tracker is armed");

    gAllocCount = 0;
    gOtherAllocs = 0;
    gTrackOthers = true;
    gTrackAllocs = true;
    for (int block = 0; block < 2000; ++block)
    {
        info.setPpqPosition (block * 0.02);
        m.setTransport (info);
        for (int s = 0; s < 8; ++s)
        {
            m.feedEnvelopeInput (0, ch, 2, kChunk);
            m.advance (kChunk);
            sink += m.getModulatedNormalised (drive, 0.5f) + m.getModulatedPlain (drive) + (m.isTargetModulated (drive) ? 1.0f : 0.0f);
        }
    }
    gTrackAllocs = false;
    gTrackOthers = false;
    std::printf ("  (other threads meanwhile: %d)\n", gOtherAllocs.load());
    check (gAllocCount.load() == 0, fmt ("allocations during 16000 advance() calls: %d", gAllocCount.load()));
    check (std::isfinite (sink), "outputs finite");
}

void testUi()
{
    std::printf ("UI smoke test (panel, binder, knob drop + menu)\n");
    Config cfg;
    TestProcessor proc (cfg);
    ModMatrix m (proc.apvts, cfg);
    m.addTarget ("drive");
    m.prepare (kSr, 512);

    juce::Component root;
    root.setBounds (0, 0, 800, 400);
    st::Knob driveKnob (*proc.apvts.getParameter ("drive"), &proc.undo);
    st::Knob mixKnob (*proc.apvts.getParameter ("mix"), &proc.undo);
    st::ModulationPanel panel (m);
    root.addAndMakeVisible (driveKnob);
    root.addAndMakeVisible (mixKnob);
    root.addAndMakeVisible (panel);
    driveKnob.setBounds (10, 10, 70, 80);
    mixKnob.setBounds (90, 10, 70, 80);
    panel.setBounds (0, 120, 720, st::ModulationPanel::preferredHeight);

    st::ModulationBinder binder (m, root, &panel);
    check (driveKnob.onModulationDropped != nullptr, "registered knob bound");
    check (mixKnob.onModulationDropped == nullptr, "unregistered knob not bound");

    int src = -1;
    juce::Colour col;
    check (st::Knob::parseModulationDrag (st::Knob::makeModulationDragDescription (5, juce::Colours::red), src, col)
               && src == 5 && col == juce::Colours::red, "drag description round trip");
    check (! st::Knob::parseModulationDrag ("something", src, col), "foreign drag rejected");

    driveKnob.onModulationDropped (1); // drop LFO 2
    check (m.getRouting (SourceId::lfo (1), "drive").has_value(), "drop creates routing");
    check (panel.getSelectedSource() == 1, "drop selects source");
    m.dispatchPendingMessages();

    juce::PopupMenu menu;
    driveKnob.extendContextMenu (menu);
    check (menu.getNumItems() >= 3, fmt ("context menu has modulation items (%d)", menu.getNumItems()));

    // Paint every editor type with live data.
    for (int i = 0; i < m.getNumSources(); ++i)
    {
        panel.selectSource (i);
        m.addRouting (m.getSourceId (i), "drive", 0.1f * (float) (i + 1) - 0.5f);
        m.dispatchPendingMessages();
        m.advance (kChunk);
        juce::Image img (juce::Image::ARGB, 800, 400, true);
        juce::Graphics g (img);
        root.paintEntireComponent (g, false);
    }
    check (true, "panel painted for all sources");

    // Optional snapshots for visual review: ST_MOD_SNAPSHOT_DIR=/some/dir
    if (auto dir = juce::SystemStats::getEnvironmentVariable ("ST_MOD_SNAPSHOT_DIR", {}); dir.isNotEmpty())
    {
        setParam (proc.apvts, "mod_lfo1_shape", 1.0f);
        setParam (proc.apvts, "mod_macro1", 65.0f);
        for (int i = 0; i < 300; ++i)
        {
            std::vector<float> sig (kChunk, 0.5f * (float) std::abs (std::sin (i * 0.05)));
            const float* ch[1] = { sig.data() };
            m.feedEnvelopeInput (0, ch, 1, kChunk);
            m.advance (kChunk);
        }
        for (int i : { 0, 4, 6, 1 })
        {
            if (i == 1) // show drop-target feedback in the last snapshot
            {
                driveKnob.setBounds (10, 10, 70, 80);
                driveKnob.itemDragEnter ({ st::Knob::makeModulationDragDescription (1, panel.getSourceColour (1)), nullptr, {} });
            }
            panel.selectSource (i);
            m.dispatchPendingMessages();
            for (int k = 0; k < 60; ++k)
            {
                for (int a = 0; a < 18; ++a)
                {
                    std::vector<float> sig (kChunk, 0.6f * (float) std::abs (std::sin ((double) (k * 18 + a) * 0.02)));
                    const float* ch[1] = { sig.data() };
                    m.feedEnvelopeInput (0, ch, 1, kChunk);
                    m.advance (kChunk);
                }
                juce::MessageManager::getInstance()->runDispatchLoopUntil (25); // lets the panel timer tick
            }
            const float scale = 2.0f;
            juce::Image img (juce::Image::ARGB, (int) (root.getWidth() * scale), (int) (root.getHeight() * scale), true);
            {
                juce::Graphics g (img);
                g.fillAll (st::Theme::get().bg0);
                g.addTransform (juce::AffineTransform::scale (scale));
                root.paintEntireComponent (g, false);
            }
            juce::PNGImageFormat png;
            juce::File f (dir + "/mod_panel_" + juce::String (i) + ".png");
            f.deleteFile();
            juce::FileOutputStream os (f);
            png.writeImageToStream (img, os);
        }
    }

    binder.refresh();
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout makeStripLayout (const Config& cfg)
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    for (auto* id : { "mix", "feedback", "freq", "dynamics", "drive", "tone", "level" })
        layout.add (st::params::makeFloat (id, juce::String (id).toUpperCase(), st::params::linear (0.0f, 1.0f), 0.5f));
    ModMatrix::addParameters (layout, cfg);
    return layout;
}

struct StripProcessor : TestProcessor
{
    explicit StripProcessor (const Config& cfg) : TestProcessor (cfg, makeStripLayout (cfg)) {}
};

/** Dark backdrop + a glass band panel so snapshots show the strip in context. */
struct MockEditor : juce::Component
{
    juce::Rectangle<float> panel;

    void paint (juce::Graphics& g) override
    {
        const auto& t = st::Theme::get();
        const auto r = getLocalBounds().toFloat();
        juce::ColourGradient grad (t.displayTop, 0.0f, 0.0f, t.bg0, 0.0f, r.getHeight() * 0.72f, false);
        g.setGradientFill (grad);
        g.fillRect (r);
        juce::ColourGradient col (t.displayGlow.withAlpha (0.22f), r.getCentreX(), 120.0f, t.displayGlow.withAlpha (0.0f), r.getCentreX() + 260.0f, 120.0f, true);
        g.setGradientFill (col);
        g.fillRect (r.withHeight (300.0f));
        if (! panel.isEmpty())
            st::paint::glass (g, panel, 6.0f);
    }
};

int countEnabledItems (const juce::PopupMenu& menu)
{
    int n = 0;
    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        if (! it.getItem().isSectionHeader && ! it.getItem().isSeparator && it.getItem().isEnabled)
            ++n;
    return n;
}

/** Double-click types, Cmd-click resets: on every kind of control that holds a number. */
void testGestures()
{
    using namespace st::testing;
    Config cfg;
    TestProcessor proc (cfg);
    juce::Component root;
    root.setSize (700, 200);
    auto& drive = *proc.apvts.getParameter ("drive");
    auto& mix = *proc.apvts.getParameter ("mix");
    auto report = [] (bool ok, const juce::String& what) { check (ok, what.toRawUTF8()); };

    st::Knob knob (drive, &proc.undo, "Drive"), dial (drive, &proc.undo, "Drive");
    st::NumberBox box (mix, &proc.undo, "Mix"), flat (mix, &proc.undo, "Mix");
    st::Fader fader (mix, &proc.undo, "Mix");
    flat.setFlatStyle (true);
    dial.setLook (st::Knob::Look::dial);
    dial.setRimParameter (&mix, "Mix");
    int x = 10;
    for (juce::Component* c : { (juce::Component*) &knob, (juce::Component*) &box, (juce::Component*) &flat, (juce::Component*) &fader, (juce::Component*) &dial })
    {
        root.addAndMakeVisible (*c);
        c->setBounds (x, 10, c == &dial ? 170 : 80, c == &dial ? 180 : c == &box || c == &flat ? 24 : 110);
        x += c->getWidth() + 10;
    }
    check (checkGestures (root, report) == 5, "every control was tried");

    // the ring of a dial is a value of its own
    const auto d = dial.getDialBounds();
    checkGesturesAt (dial, d.getCentre().translated (0.0f, -d.getHeight() * 0.5f + 5.0f), mix, report);

    // Escape leaves the value alone, Alt-click always resets, and the other way round still works
    drive.setValueNotifyingHost (0.9f);
    const float kept = drive.getValue();
    doubleClick (knob, knob.getDialBounds().getCentre());
    if (auto* field = openField (knob)) { field->setText ("1", false); field->onEscapeKey(); }
    check (juce::exactlyEqual (drive.getValue(), kept), "Escape keeps the value");
    click (box, { 20.0f, 12.0f }, juce::ModifierKeys::altModifier);
    check (std::abs (mix.getValue() - mix.getDefaultValue()) < 1.0e-4f, "Alt-click resets a number box");
    st::Knob::setDoubleClickEntersValue (false);
    doubleClick (knob, knob.getDialBounds().getCentre());
    check (std::abs (drive.getValue() - drive.getDefaultValue()) < 1.0e-4f, "swapped: double-click resets");
    st::Knob::setDoubleClickEntersValue (true);
}

void testStrip()
{
    std::printf ("Modulation strip / trails / source visibility\n");
    Config cfg;
    StripProcessor proc (cfg);
    ModMatrix m (proc.apvts, cfg);
    for (auto* id : { "mix", "feedback", "freq", "dynamics", "drive", "tone", "level" })
        m.addTarget (id);
    m.prepare (kSr, 512);

    const int lfo1 = m.getSourceIndex (SourceId::lfo (0)), lfo2 = m.getSourceIndex (SourceId::lfo (1));
    const int env1 = m.getSourceIndex (SourceId::envelope (0)), mac1 = m.getSourceIndex (SourceId::macro (0));
    const int mac2 = m.getSourceIndex (SourceId::macro (1));

    // --- visibility model
    check (m.getShownSources() == std::vector<int> { lfo1, env1, mac1 }, "fresh state shows LFO 1, ENV 1, MACRO 1");
    check (! m.isSourceShown (SourceId::lfo (1)), "LFO 2 hidden by default");
    m.setSourceShown (SourceId::lfo (1), true);
    check (m.getShownSources() == std::vector<int> { lfo1, env1, mac1, lfo2 }, "shown source appended in display order");

    auto saved = proc.apvts.copyState();
    proc.apvts.replaceState (juce::ValueTree ("STATE"));
    check (m.getShownSources() == std::vector<int> { lfo1, env1, mac1 }, "replaceState without MODULATION -> defaults");
    proc.apvts.replaceState (saved.createCopy());
    check (m.isSourceShown (SourceId::lfo (1)) && m.getShownSources().size() == 4, "visibility restored by replaceState");

    m.setSourceShown (SourceId::envelope (0), false);
    check (! m.isSourceShown (SourceId::envelope (0)), "hide ENV 1");
    m.addRouting (SourceId::envelope (0), "drive", 0.3f);
    check (m.isSourceShown (SourceId::envelope (0)), "routed source always shown");
    m.removeRouting (SourceId::envelope (0), "drive");
    check (! m.isSourceShown (SourceId::envelope (0)), "hidden again once unrouted");

    proc.undo.beginNewTransaction();
    m.beginUndoTransaction ("show");
    m.setSourceShown (SourceId::macro (2), true);
    check (m.isSourceShown (SourceId::macro (2)), "show MACRO 3");
    proc.undo.undo();
    check (! m.isSourceShown (SourceId::macro (2)), "showing a source is undoable");

    // back to defaults for the UI part
    proc.apvts.replaceState (juce::ValueTree ("STATE"));
    m.dispatchPendingMessages();

    // --- strip + binder + trails
    MockEditor root;
    root.setBounds (0, 0, 1000, 470);
    root.panel = { 190.0f, 128.0f, 620.0f, 128.0f };

    struct K { const char* id; const char* label; int x, w, h; st::Knob::Size size; };
    const K defs[] = {
        { "mix", "Mix", 200, 70, 86, st::Knob::Size::medium },
        { "feedback", "Feedback", 275, 80, 86, st::Knob::Size::medium },
        { "freq", "Freq", 355, 70, 86, st::Knob::Size::medium },
        { "dynamics", "Dynamics", 430, 84, 86, st::Knob::Size::medium },
        { "drive", "Drive", 520, 100, 112, st::Knob::Size::large },
        { "tone", "Tone", 630, 70, 86, st::Knob::Size::medium },
        { "level", "Level", 715, 80, 92, st::Knob::Size::medium },
    };
    juce::OwnedArray<st::Knob> knobs;
    for (auto& d : defs)
    {
        auto* k = knobs.add (new st::Knob (*proc.apvts.getParameter (d.id), &proc.undo, d.label));
        k->setSize (d.size);
        if (juce::String (d.id) == "drive" || juce::String (d.id) == "level")
            k->setLook (st::Knob::Look::ringed);
        root.addAndMakeVisible (k);
        k->setBounds (d.x, 256 - d.h - 6 + (d.size == st::Knob::Size::large ? 14 : 0), d.w, d.h);
    }

    st::ModulationStrip strip (m);
    root.addAndMakeVisible (strip);
    strip.setBounds (0, root.getHeight() - st::ModulationStrip::preferredHeight - 8, root.getWidth(), st::ModulationStrip::preferredHeight);

    st::ModulationBinder binder (m, root);
    binder.attachStrip (&strip);
    st::ModulationTrails trails (m, strip, root);
    check (trails.getParentComponent() == &root && trails.getBounds() == root.getLocalBounds(), "trails overlay covers root");
    check (! trails.hitTest (100, 100), "trails are mouse-transparent");

    check (strip.getShownSources().size() == 3, "strip shows the default sources");
    check (strip.getConnectorPosition (lfo1).has_value() && ! strip.getConnectorPosition (lfo2).has_value(), "connector positions");

    const int hidden = m.getNumSources() - 3;
    auto addMenu = strip.createAddMenu();
    check (countEnabledItems (addMenu) == hidden, fmt ("+ menu lists the %d hidden sources (%d)", hidden, countEnabledItems (addMenu)));

    // Trigger the first "+" item (LFO 2) like a click would.
    for (juce::PopupMenu::MenuItemIterator it (addMenu); it.next();)
        if (! it.getItem().isSectionHeader && it.getItem().action) { it.getItem().action(); break; }
    check (m.isSourceShown (SourceId::lfo (1)) && strip.getConnectorPosition (lfo2).has_value(), "+ menu shows a source");
    check (countEnabledItems (strip.createAddMenu()) == hidden - 1, "+ menu no longer lists it");
    strip.showSource (mac2);

    // Drop from a connector onto knobs
    auto* mixKnob = knobs[0];
    check (mixKnob->onModulationDropped != nullptr, "binder bound knob next to strip");
    mixKnob->onModulationDropped (lfo1);
    check (m.getRouting (SourceId::lfo (0), "mix").has_value(), "drop creates routing");
    check (strip.getSelectedSource() == lfo1, "drop selects the strip source");
    m.addRouting (SourceId::lfo (0), "dynamics", 0.3f);
    m.addRouting (SourceId::lfo (0), "feedback", -0.2f);
    m.addRouting (SourceId::envelope (0), "drive", 0.4f);
    m.addRouting (SourceId::envelope (0), "tone", 0.25f);
    m.addRouting (SourceId::macro (0), "level", 0.5f);
    m.dispatchPendingMessages();
    check (strip.createSourceMenu (lfo1).getNumItems() >= 4, "source menu");

    // Popover
    strip.showPopover (lfo1);
    check (strip.getPopover() != nullptr && strip.getPopover()->getParentComponent() == &root, "popover opens in the root component");
    check (root.getLocalBounds().contains (strip.getPopover()->getBounds().reduced (22)), "popover inside the root");
    strip.closePopover();
    check (strip.getPopover() == nullptr, "popover closes");

    // a row's buttons act a message later, and not if the window has closed by then
    for (bool closes : { true, false })
    {
        strip.showPopover (lfo1);
        std::function<st::IconButton* (juce::Component&)> find = [&find] (juce::Component& c) -> st::IconButton*
        {
            if (auto* b = dynamic_cast<st::IconButton*> (&c); b != nullptr && b->getTooltip() == "Remove this modulation") return b;
            for (auto* child : c.getChildren()) if (auto* b = find (*child)) return b;
            return nullptr;
        };
        const int before = m.getNumRoutings();
        if (auto* b = find (*strip.getPopover())) b->onClick();
        if (closes) strip.closePopover();
        st::pumpMessages (0.1);
        check (m.getNumRoutings() == before - (closes ? 0 : 1), closes ? "a closed window's message does nothing" : "a modulation is removed by its button");
    }
    strip.closePopover();
    m.addRouting (SourceId::lfo (0), "mix", 0.5f);
    m.addRouting (SourceId::lfo (0), "dynamics", 0.3f);
    m.addRouting (SourceId::lfo (0), "feedback", -0.2f);
    m.dispatchPendingMessages();

    // Paint with live data
    {
        juce::Image img (juce::Image::ARGB, 1000, 470, true);
        juce::Graphics g (img);
        root.paintEntireComponent (g, false);
        check (true, "strip + trails painted");
    }

    // Hide / remove
    strip.removeSource (lfo2);
    check (! m.isSourceShown (SourceId::lfo (1)), "remove hides the source");

    // Optional snapshots for visual review: ST_MOD_SNAPSHOT_DIR=/some/dir
    if (auto dir = juce::SystemStats::getEnvironmentVariable ("ST_MOD_SNAPSHOT_DIR", {}); dir.isNotEmpty())
    {
        setParam (proc.apvts, "mod_lfo1_shape", 0.0f);
        setParam (proc.apvts, "mod_macro1", 62.0f);
        setParam (proc.apvts, "mod_macro2", 30.0f);
        strip.showSource (lfo2);
        setParam (proc.apvts, "mod_lfo2_shape", 2.0f);

        auto run = [&] (int frames)
        {
            for (int k = 0; k < frames; ++k)
            {
                for (int a = 0; a < 12; ++a)
                {
                    std::vector<float> sig (kChunk, 0.7f * (float) std::abs (std::sin ((double) (k * 12 + a) * 0.015)));
                    const float* ch[1] = { sig.data() };
                    m.feedEnvelopeInput (0, ch, 1, kChunk);
                    m.advance (kChunk);
                }
                juce::MessageManager::getInstance()->runDispatchLoopUntil (17);
            }
        };

        auto snap = [&] (const juce::String& name)
        {
            const float scale = 2.0f;
            juce::Image img (juce::Image::ARGB, (int) ((float) root.getWidth() * scale), (int) ((float) root.getHeight() * scale), true);
            {
                juce::Graphics g (img);
                g.addTransform (juce::AffineTransform::scale (scale));
                root.paintEntireComponent (g, false);
            }
            juce::PNGImageFormat png;
            juce::File f (dir + "/" + name + ".png");
            f.deleteFile();
            juce::FileOutputStream os (f);
            png.writeImageToStream (img, os);
        };

        run (90);
        snap ("strip_trails");
        strip.showPopover (lfo1);
        run (30);
        snap ("strip_popover_lfo");
        strip.showPopover (mac1);
        run (20);
        snap ("strip_popover_macro");
        strip.closePopover();
    }
}

/** A number box takes modulation like a knob, also below the strip (a footer), and a switch to listen with. */
void testNumberBoxModulation()
{
    using namespace st::testing;
    std::printf ("Number box: modulation; a switch that listens while held\n");
    Config cfg;
    StripProcessor proc (cfg);
    ModMatrix m (proc.apvts, cfg);
    m.addTarget ("mix");
    m.addTarget ("level");
    m.prepare (kSr, 512);
    const int mac1 = m.getSourceIndex (SourceId::macro (0));

    MockEditor root;
    root.setBounds (0, 0, 1000, 400);
    st::NumberBox mix (*proc.apvts.getParameter ("mix"), &proc.undo, "Mix"), plain (*proc.apvts.getParameter ("tone"), &proc.undo, "Tone");
    st::Knob level (*proc.apvts.getParameter ("level"), &proc.undo, "Level");
    st::ModulationStrip strip (m);
    mix.setFlatStyle (true);
    root.addAndMakeVisible (strip);
    strip.setBounds (0, 190, 1000, st::ModulationStrip::preferredHeight);
    root.addAndMakeVisible (mix);
    root.addAndMakeVisible (plain);
    root.addAndMakeVisible (level);
    mix.setBounds (800, 360, 90, 40);
    plain.setBounds (700, 360, 90, 24);
    level.setBounds (400, 40, 80, 92);

    auto binder = std::make_unique<st::ModulationBinder> (m, root);
    binder->attachStrip (&strip);
    st::ModulationTrails trails (m, strip, root);
    const juce::DragAndDropTarget::SourceDetails drag (st::Knob::makeModulationDragDescription (mac1, strip.getSourceColour (mac1)), &strip, {});
    check (mix.isInterestedInDragSource (drag) && ! plain.isInterestedInDragSource (drag), "only a target's number box takes a source");
    check (! mix.isInterestedInDragSource ({ "something", &strip, {} }), "and nothing else");

    auto picture = [&root] (juce::Rectangle<int> area) { return root.createComponentSnapshot (area, true, 1.0f); };
    auto differs = [] (const juce::Image& a, const juce::Image& b)
    {
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) return true;
        return false;
    };
    const auto resting = picture (mix.getBounds()), plainResting = picture (plain.getBounds());
    strip.onSourceDrag (mac1);
    check (differs (resting, picture (mix.getBounds())) && ! differs (plainResting, picture (plain.getBounds())), "a dragged source shows where it can go");
    mix.itemDragEnter (drag);
    mix.itemDragExit (drag);
    strip.onSourceDrag (-1);
    check (! differs (resting, picture (mix.getBounds())), "the hint is gone after the drag");

    mix.itemDragEnter (drag);
    mix.itemDropped (drag);
    m.dispatchPendingMessages();
    check (m.getRouting (SourceId::macro (0), "mix").has_value(), "a drop makes the routing");
    check (strip.getSelectedSource() == mac1, "and selects the source");

    // the bar: from the value to where the macro takes it
    auto live = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (150); };
    auto depth = [&m] { const auto r = m.getRouting (SourceId::macro (0), "mix"); return r.has_value() ? r->depth : 0.0f; };
    m.setRoutingDepth (SourceId::macro (0), "mix", 0.25f);
    live();
    const float width = 90.0f - 12.0f;
    auto bar = mix.getModulationBar();
    check (std::abs (bar.getX() - (6.0f + 0.5f * width)) < 0.6f && std::abs (bar.getWidth() - 0.25f * width) < 0.6f, "the bar shows the range");
    check (mix.getLocalBounds().toFloat().contains (bar) && plain.getModulationBar().isEmpty(), "inside the box, and only there");

    const auto end = bar.getCentre().withX (bar.getRight());
    auto dragBy = [&] (juce::Point<float> from, float x, int mods)
    {
        mix.mouseDown (mouseEvent (mix, from));
        mix.mouseDrag (mouseEvent (mix, from.translated (x, 0.0f), 1, mods));
        mix.mouseUp (mouseEvent (mix, from.translated (x, 0.0f), 1, mods));
    };
    dragBy (end, 0.1f * width, 0);
    check (std::abs (depth() - 0.35f) < 0.002f, fmt ("dragging the bar's end sets the depth: %.3f", (double) depth()));
    live();
    dragBy (mix.getModulationBar().getCentre().withX (mix.getModulationBar().getRight()), -0.1f * width, juce::ModifierKeys::shiftModifier);
    check (std::abs (depth() - 0.33f) < 0.002f, fmt ("Shift is fine: %.3f", (double) depth()));
    check (std::abs (proc.apvts.getParameter ("mix")->getValue() - 0.5f) < 1.0e-4f, "the value itself stays");
    mix.mouseDown (mouseEvent (mix, { 45.0f, 18.0f }));
    mix.mouseDrag (mouseEvent (mix, { 45.0f, -12.0f }));
    mix.mouseUp (mouseEvent (mix, { 45.0f, -12.0f }));
    check (proc.apvts.getParameter ("mix")->getValue() > 0.55f && std::abs (depth() - 0.33f) < 0.002f, "beside the bar the value is dragged");

    // the trail goes down to it from the source's lower end; the one to the knob above goes up
    m.addRouting (SourceId::macro (0), "level", 0.3f);
    m.dispatchPendingMessages();
    auto overlay = [&]
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (900);
        juce::Image img (juce::Image::ARGB, root.getWidth(), root.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (img);
        trails.paint (g);
        return img;
    };
    auto strongest = [] (const juce::Image& img, juce::Rectangle<int> area)
    {
        int a = 0;
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x) a = juce::jmax (a, (int) img.getPixelAt (x, y).getAlpha());
        return a;
    };
    const auto lower = (*strip.getLowerEnd (mac1) + strip.getPosition().toFloat()).toInt();
    const auto both = overlay();
    const juce::Rectangle<int> between (lower.x, lower.y + 2, mix.getBounds().getCentreX() - lower.x, mix.getY() + 8 - lower.y - 2);
    check (strongest (both, between) > 20 && strongest (both, { 420, 140, 200, 40 }) > 20, "trails to the box below and the knob above");
    check (strongest (both, root.getLocalBounds().withTop (mix.getY() + 24)) < 60, "a trail ends at the top of the number");
    m.removeRouting (SourceId::macro (0), "level");
    m.dispatchPendingMessages();
    check (strongest (overlay(), { 0, 0, 1000, 290 }) < 20, "the trail to the box stays below the tiles");

    if (auto dir = juce::SystemStats::getEnvironmentVariable ("ST_MOD_SNAPSHOT_DIR", {}); dir.isNotEmpty())
    {
        juce::FileOutputStream os (juce::File (dir + "/number_box.png"));
        os.setPosition (0);
        juce::PNGImageFormat().writeImageToStream (root.createComponentSnapshot (root.getLocalBounds(), true, 2.0f), os);
    }

    m.removeRouting (SourceId::macro (0), "mix");
    m.dispatchPendingMessages();
    live();
    check (mix.getModulationBar().isEmpty(), "without a routing there is no bar");
    binder.reset();
    check (! mix.isInterestedInDragSource (drag), "without the binder it is a plain number box again");

    // ---- a listening switch: a click switches, a long press lasts until released
    auto& p = *proc.apvts.getParameter ("tone");
    p.setValueNotifyingHost (0.0f);
    st::ToggleChip chip (p, &proc.undo, "Delta");
    chip.setPressAndHold (true);
    chip.setBounds (0, 0, 60, 24);
    auto press = [&] (bool held, juce::Point<float> up)
    {
        chip.mouseDown (mouseEvent (chip, { 30.0f, 12.0f }));
        const bool on = p.getValue() > 0.5f;
        if (held) juce::Thread::sleep (400);
        chip.mouseUp (mouseEvent (chip, up));
        return on;
    };
    check (press (false, { 30.0f, 12.0f }) && p.getValue() > 0.5f, "a click switches on, at the press");
    check (press (false, { 30.0f, 12.0f }) && p.getValue() < 0.5f, "the next one off");
    check (press (true, { 30.0f, 12.0f }) && p.getValue() < 0.5f, "pressed and held it is on until released");
    check (press (false, { 30.0f, 90.0f }) && p.getValue() < 0.5f, "released elsewhere nothing has changed");
    struct Gestures : juce::AudioProcessorParameter::Listener
    {
        int open = 0;
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool begins) override { open += begins ? 1 : -1; }
    } gestures;
    p.addListener (&gestures);
    for (const float was : { 0.0f, 1.0f })
    {
        p.setValueNotifyingHost (was);
        auto closing = std::make_unique<st::ToggleChip> (p, &proc.undo, "Delta");
        closing->setPressAndHold (true);
        closing->setBounds (0, 0, 60, 24);
        closing->mouseDown (mouseEvent (*closing, { 30.0f, 12.0f }));
        closing.reset();
        check (juce::exactlyEqual (p.getValue(), was) && gestures.open == 0, "gone with the window while it is held: as it was, and no gesture stays open");
    }
    p.removeListener (&gestures);
}

//==============================================================================
juce::Component* withTooltip (juce::Component& c, const juce::String& part)
{
    if (auto* tips = dynamic_cast<juce::SettableTooltipClient*> (&c); tips != nullptr && tips->getTooltip().contains (part)) return &c;
    for (auto* child : c.getChildren())
        if (auto* hit = withTooltip (*child, part)) return hit;
    return nullptr;
}

/** The modulation's own controls move at the family's speed (Gestures.h), as the knobs in ShellTests do. */
void testFeel()
{
    using namespace st::testing;
    std::printf ("How the modulation's controls feel\n");
    Config cfg;
    StripProcessor proc (cfg);
    ModMatrix m (proc.apvts, cfg);
    for (auto* id : { "mix", "drive" }) m.addTarget (id);
    m.prepare (kSr, 512);
    juce::Component root;
    root.setBounds (0, 0, 1000, 470);
    st::ModulationStrip strip (m);
    st::ModulationPanel panel (m);
    root.addAndMakeVisible (strip);
    root.addAndMakeVisible (panel);
    strip.setBounds (0, 370, 1000, st::ModulationStrip::preferredHeight);
    panel.setBounds (0, 200, 720, st::ModulationPanel::preferredHeight);
    st::Knob dial (*proc.apvts.getParameter ("mix"), &proc.undo, "Mix");
    dial.setLook (st::Knob::Look::dial);
    dial.setRimParameter (proc.apvts.getParameter ("drive"), "Drive");
    root.addAndMakeVisible (dial);
    dial.setBounds (0, 0, 170, 190);
    st::ModulationBinder binder (m, root, &panel);

    const int shift = juce::ModifierKeys::shiftModifier;
    auto drag = [] (juce::Component& c, juce::Point<float> at, juce::Point<float> by, int mods = 0)
    {
        c.mouseDown (mouseEvent (c, at));
        for (int i = 1; i <= 24; ++i) c.mouseDrag (mouseEvent (c, at, 1, mods).withNewPosition (at + by * ((float) i / 24.0f)));
        c.mouseUp (mouseEvent (c, at).withNewPosition (at + by));
    };
    auto wheel = [] (juce::Component& c, juce::Point<float> at, float y, int mods = 0, bool smooth = false, bool inertial = false)
    {
        c.mouseWheelMove (mouseEvent (c, at, 1, mods), { 0.0f, y, false, smooth, inertial });
    };
    auto steps = [&proc] { proc.apvts.copyState(); return proc.undo.getUndoDescriptions().size(); };

    // a macro's tile (it starts to turn after a few pixels: a click opens its editor)
    if (auto* tile = withTooltip (strip, "drag the fader"))
    {
        auto& macro = *proc.apvts.getParameter (m.getParamId (SourceId::macro (0), ""));
        const auto at = juce::Point<float> ((float) tile->getWidth() * 0.5f, (float) tile->getHeight() * 0.5f);
        auto by = [&] (float pixels, int mods) { macro.setValueNotifyingHost (0.2f); drag (*tile, at, { 0.0f, -pixels }, mods); return macro.getValue() - 0.2f; };
        const float coarse = by (240.0f, 0), fine = by (240.0f, shift);
        check (std::abs (coarse - 230.0f / 480.0f) < 0.002f && std::abs (fine - 46.0f / 480.0f) < 0.002f, fmt ("a macro: 480 px are its range, Shift a fifth (%.3f, %.3f)", (double) coarse, (double) fine));
        macro.setValueNotifyingHost (0.2f);
        wheel (*tile, at, 0.25f);
        const float notch = macro.getValue();
        wheel (*tile, at, 0.25f, 0, true, true);
        check (std::abs (notch - 0.205f) < 1.0e-4f && juce::exactlyEqual (macro.getValue(), notch), "a macro takes the wheel");
    }
    else check (false, "a macro's tile");

    // depth on the two arcs of a dial
    m.addRouting (SourceId::lfo (0), "mix", 0.1f);
    m.addRouting (SourceId::lfo (0), "drive", 0.1f);
    m.dispatchPendingMessages();
    for (int i = 0; i < 5; ++i) { m.advance (kChunk); juce::MessageManager::getInstance()->runDispatchLoopUntil (40); }
    const auto d = dial.getDialBounds();
    for (const auto& [id, r] : { std::pair { "mix", 0.9333f }, { "drive", 0.866f } })
    {
        const auto at = d.getCentre().translated (0.0f, -d.getHeight() * 0.5f * r);
        auto depth = [&, target = id] { return m.getRouting (SourceId::lfo (0), target)->depth; };
        m.setRoutingDepth (SourceId::lfo (0), id, 0.1f);
        drag (dial, at, { 0.0f, -96.0f });
        const float coarse = depth() - 0.1f;
        m.setRoutingDepth (SourceId::lfo (0), id, 0.1f);
        drag (dial, at, { 0.0f, -96.0f }, shift);
        check (std::abs (coarse - 0.2f) < 0.002f && std::abs (depth() - 0.14f) < 0.002f, fmt ("depth of %s on its arc: 480 px are 100 %% (%.3f, with Shift %.3f)", id, (double) coarse, (double) depth() - 0.1));
    }
    wheel (dial, d.getCentre().translated (0.0f, -d.getHeight() * 0.5f * 0.7f), 0.25f);
    check (std::abs (proc.apvts.getParameter ("drive")->getValue() - 0.505f) < 1.0e-4f && std::abs (proc.apvts.getParameter ("mix")->getValue() - 0.5f) < 1.0e-4f, "the wheel over the ring turns the ring");

    // the amount in the panel
    panel.selectSource (0);
    m.dispatchPendingMessages();
    if (auto* slider = withTooltip (panel, "Depth: drag"))
    {
        auto depth = [&] { return m.getRouting (SourceId::lfo (0), "mix")->depth; };
        auto set = [&] (float v) { m.setRoutingDepth (SourceId::lfo (0), "mix", v); m.dispatchPendingMessages(); proc.undo.clearUndoHistory(); };
        const juce::Point<float> at (30.0f, (float) slider->getHeight() * 0.5f);
        set (0.0f);
        drag (*slider, at, { 96.0f, 0.0f });
        const float coarse = depth();
        set (0.0f);
        drag (*slider, at, { 96.0f, 0.0f }, shift);
        check (std::abs (coarse - 0.4f) < 0.002f && std::abs (depth() - 0.08f) < 0.002f, fmt ("the amount: 480 px are its range, Shift a fifth (%.3f, %.3f)", (double) coarse, (double) depth()));
        set (0.0f);
        wheel (*slider, at, 0.25f);
        const float notch = depth();
        wheel (*slider, at, 0.25f);
        const int n = steps();
        set (0.0f);
        wheel (*slider, at, 0.25f, shift);
        const float fine = depth();
        set (0.0f);
        for (int i = 0; i < 64; ++i) wheel (*slider, at, 1.0f / 512.0f, 0, true);
        check (std::abs (notch - 0.01f) < 1.0e-4f && n == 1 && std::abs (fine - 0.0025f) < 1.0e-4f && std::abs (depth() - 0.04f) < 0.001f,
               fmt ("a notch is 1 %% (%.4f), with Shift a quarter (%.4f), a turn one undo step (%d), small moves get out of the detent (%.4f)", (double) notch, (double) fine, n, (double) depth()));
    }
    else check (false, "the amount's slider");
}

//==============================================================================
void testUpdateCheck()
{
    std::printf ("\nUpdate check\n");
    using U = st::UpdateCheck;
    check (U::isNewer ("0.3.0", "0.2.9") && U::isNewer ("0.10.0", "0.9.2") && U::isNewer ("1.0", "0.9.9") && U::isNewer ("0.2.0.1", "0.2.0"), "newer versions");
    check (! U::isNewer ("0.2.0", "0.2.0") && ! U::isNewer ("0.2", "0.2.0") && ! U::isNewer ("0.1.9", "0.2.0"), "same and older versions");
    check (! U::isNewer ("", "0.2.0") && ! U::isNewer ("9.x", "0.2.0") && ! U::isNewer ("0.3.0", "") && ! U::isNewer (".9", "0.2.0"), "not versions");

    const juce::String json (R"({"plugins":{"st-eq":{"name":"ST EQ","version":"0.2.1"},"st-dc":{"name":"ST DC","version":"<b>9</b>"}}})");
    check (U::findVersion (json, "ST EQ") == "0.2.1", "version found by product name");
    check (U::findVersion (json, "ST Guitar").isEmpty() && U::findVersion (json, "ST DC").isEmpty(), "unknown plug-in, bad version");
    check (U::findVersion ("<html>Sign in to the Wi-Fi</html>", "ST EQ").isEmpty() && U::findVersion ("[1]", "ST EQ").isEmpty()
           && U::findVersion ({}, "ST EQ").isEmpty(), "answers that aren't ours");

    check (U::hasPassed (0, 100, 60) && U::hasPassed (40, 100, 60) && ! U::hasPassed (41, 100, 60) && U::hasPassed (200, 100, 60), "time between checks");

    // a click anywhere on the popup or on Update opens the page, Later and x only close it
    st::UpdateNotice notice ("ST EQ", "0.3.0", "0.2.1");
    const auto size = st::UpdateNotice::getIdealSize();
    notice.setSize (size.x, size.y);
    int updates = 0, closes = 0;
    notice.onUpdate = [&] { ++updates; };
    notice.onClose = [&] { ++closes; };
    int buttons = 0;
    for (auto* c : notice.getChildren())
        if (auto* b = dynamic_cast<juce::Button*> (c))
        {
            const int before = updates;
            b->onClick();
            ++buttons;
            check ((updates > before) == (b->getButtonText() == "Update"), "button \"" + b->getButtonText().toStdString() + "\"");
        }
    check (buttons == 3 && updates == 1 && closes == 3, "every button closes the popup");
    const auto middle = notice.getLocalBounds().getCentre().toFloat();
    const auto now = juce::Time::getCurrentTime();
    notice.mouseUp (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), middle, juce::ModifierKeys::leftButtonModifier,
                                      0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &notice, &notice, now, middle, now, 1, false));
    check (updates == 2 && closes == 4, "a click on the popup itself");
}

} // namespace

int main()
{
    {
        juce::ScopedJuceInitialiser_GUI juceInit;

        testPersistence();
        testLfoFrequency();
        testEnvelope();
        testClamping();
        testNoAllocation();
        testUi();
        testGestures();
        testStrip();
        testNumberBoxModulation();
        testFeel();
        testUpdateCheck();
    }

    std::printf ("\n%d checks, %d failures\n", gChecks, gFailures);
    std::fflush (stdout);
    // Skip static destructors: st::fonts' function-local Typeface cache is destroyed after
    // JUCE's own typeface cache and aborts at exit (pre-existing, see theme/Theme.cpp).
    std::_Exit (gFailures);
}
