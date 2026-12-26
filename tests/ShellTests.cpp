// ST Shell tests of what every plug-in shares around its sound: saving, undo, factory presets, the header, prompts, typed values
// and eased values. Console app; exit code = number of failed checks.
//   StShellTests [--only part,part] [--seconds n] [--shots folder]      parts: header save arrival restore undo prompt typed presets eased multiview
//   (seconds: how long the restore test goes on, twice)

#include <st_shell/st_shell.h>
#include <st_shell/testing/st_gestures.h>
#include <st_shell/testing/st_pictures.h>
#include <st_shell/testing/st_test_app.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace
{
int gChecks = 0, gFailures = 0;
double gSeconds = 0.5;
juce::String gShots;

void check (bool ok, const juce::String& what)
{
    ++gChecks;
    if (! ok) ++gFailures;
    std::printf ("  %s %s\n", ok ? "ok  " : "FAIL", what.toRawUTF8());
}

//==============================================================================
/** A plug-in with one parameter of each kind. */
struct Plugin : st::ProcessorBase
{
    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        using namespace st::params;
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        l.add (makeFloat ("gain", "Gain", linear (-60.0f, 12.0f), 0.0f, dbAttributes()));
        l.add (makeFloat ("freq", "Frequency", logarithmic (20.0f, 20000.0f), 1000.0f, hzAttributes()));
        l.add (makeFloat ("mix", "Mix", linear (0.0f, 100.0f), 50.0f, percentAttributes()));
        l.add (makeFloat ("time", "Time", linear (0.0f, 2000.0f), 100.0f, msAttributes()));
        l.add (makeFloat ("ratio", "Ratio", linear (1.0f, 100.0f), 4.0f, ratioAttributes()));
        l.add (makeChoice ("kind", "Kind", { "Room", "Hall", "Plate" }, 1));
        // as some plug-ins write theirs: a word for one end, a reader of their own, "not a number" for what it can't read
        l.add (makeFloat ("cut", "Low Cut", linear (0.0f, 500.0f), 80.0f, juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v <= 0.0f ? juce::String ("Off") : juce::String (v, 1) + " Hz"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.containsIgnoreCase ("off") ? 0.0f : s.retainCharacters (".0123456789").getFloatValue(); })));
        l.add (makeFloat ("strict", "Strict", linear (0.0f, 10.0f), 5.0f, juce::AudioParameterFloatAttributes()
            .withValueFromStringFunction ([] (const juce::String& s) { return s.containsOnly (".0123456789") ? s.getFloatValue() : std::numeric_limits<float>::quiet_NaN(); })));
        return l;
    }

    explicit Plugin (juce::AudioProcessorValueTreeState::ParameterLayout l = layout())
        : ProcessorBase (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo()).withOutput ("Out", juce::AudioChannelSet::stereo()), std::move (l), "ST Shell Tests")
    {
        presets.addFactoryPreset ("Loud", "Test", { { "gain", 6.0f } });
        presets.addFactoryPreset ("Dark", "Test", { { "freq", 200.0f }, { "mix", 80.0f } });
        presets.addFactoryPreset ("Wired", "Test", { { "gain", -3.0f } }, [] (juce::ValueTree& s) { s.appendChild (juce::ValueTree ("WIRES", { { "count", 3 } }), nullptr); });
    }

    void prepareToPlay (double rate, int) override { prepareShell (rate); }
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }

    float plain (const juce::String& id) { return apvts.getRawParameterValue (id)->load(); }
    void set (const juce::String& id, float v) { auto& p = param (id); p.setValueNotifyingHost (p.convertTo0to1 (v)); }
    /** As a moment later: what was changed is in the state, and the history starts here. */
    void settle() { apvts.copyState(); undoManager.clearUndoHistory(); }
    int steps() { return undoManager.getUndoDescriptions().size(); }

    /** The saved state as XML. */
    std::unique_ptr<juce::XmlElement> saved()
    {
        juce::MemoryBlock data;
        getStateInformation (data);
        return getXmlFromBinary (data.getData(), (int) data.getSize());
    }
    std::unique_ptr<juce::XmlElement> savedElsewhere()
    {
        std::unique_ptr<juce::XmlElement> xml;
        std::thread ([&] { xml = saved(); }).join();
        return xml;
    }
};

bool near (float a, float b, float tolerance = 1.0e-3f) { return std::abs (a - b) <= tolerance; }

/** A window that is on no screen but behaves like the one in front: clicks and the keyboard focus take JUCE's own way. */
struct Window : juce::Component
{
    struct Peer : juce::ComponentPeer
    {
        using ComponentPeer::ComponentPeer;
        using ComponentPeer::localToGlobal;
        using ComponentPeer::globalToLocal;
        bool focused = false;
        juce::Rectangle<int> area { 0, 0, 1000, 300 };

       #if JUCE_LINUX
        // X11 sets the mouse cursor on the window itself and ends the program when there is none: a real one, never shown
        struct Hidden : juce::Component
        {
            Hidden() { setSize (1, 1); addToDesktop (juce::ComponentPeer::windowIsTemporary); }
        };
        Hidden hidden;
        void* getNativeHandle() const override { return hidden.getWindowHandle(); }
       #else
        void* getNativeHandle() const override { return nullptr; }
       #endif
        void setVisible (bool) override {}
        void setTitle (const juce::String&) override {}
        void setBounds (const juce::Rectangle<int>& b, bool) override { area = b; }
        juce::Rectangle<int> getBounds() const override { return area; }
        juce::Point<float> localToGlobal (juce::Point<float> p) override { return p + area.getPosition().toFloat(); }
        juce::Point<float> globalToLocal (juce::Point<float> p) override { return p - area.getPosition().toFloat(); }
        void setMinimised (bool) override {}
        bool isMinimised() const override { return false; }
        bool isShowing() const override { return true; }
        void setFullScreen (bool) override {}
        bool isFullScreen() const override { return false; }
        void setIcon (const juce::Image&) override {}
        bool contains (juce::Point<int> p, bool) const override { return area.withZeroOrigin().contains (p); }
        OptionalBorderSize getFrameSizeIfPresent() const override { return {}; }
        juce::BorderSize<int> getFrameSize() const override { return {}; }
        bool setAlwaysOnTop (bool) override { return true; }
        void toFront (bool) override {}
        void toBehind (juce::ComponentPeer*) override {}
        bool isFocused() const override { return focused; }
        void grabFocus() override { if (! focused) { focused = true; handleFocusGain(); } }
        void repaint (const juce::Rectangle<int>&) override {}
        void performAnyPendingRepaintsNow() override {}
        void setAlpha (float) override {}
        juce::StringArray getAvailableRenderingEngines() override { return { "None" }; }
        void textInputRequired (juce::Point<int>, juce::TextInputTarget&) override {}
    };

    Window()
    {
        setBounds (0, 0, 1000, 300);
        setWantsKeyboardFocus (true);
        setVisible (true);
        addToDesktop (juce::ComponentPeer::windowIsTemporary);
        grabKeyboardFocus();
    }
    ~Window() override { deleteAllChildren(); }
    juce::ComponentPeer* createNewPeer (const juce::DesktopWindowOptions& o) override { return new Peer (*this, o.getStyleFlags()); }

    void click (juce::Component& c, juce::Point<float> p)
    {
        static juce::int64 time = juce::Time::currentTimeMillis();
        const auto at = getLocalPoint (&c, p);
        using M = juce::ModifierKeys;
        for (int buttons : { 0, (int) M::leftButtonModifier, 0 })
            getPeer()->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, at, M (buttons), 0.0f, 0.0f, time += 700);
    }
};

template <class Kind> Kind* childOf (juce::Component& c)
{
    for (auto* child : c.getChildren())
    {
        if (auto* k = dynamic_cast<Kind*> (child)) return k;
        if (auto* k = childOf<Kind> (*child)) return k;
    }
    return nullptr;
}

//==============================================================================
void testHeader()
{
    std::printf ("Header\n");
    Plugin p;
    st::HeaderBar header (p);
    header.setSize (1000, 44);
    int n = 0;
    juce::StringArray takers;
    for (auto* c : header.getChildren())
        if (auto* b = dynamic_cast<juce::Button*> (c))
        {
            ++n;
            if (b->getWantsKeyboardFocus()) takers.add (b->getName());
        }
    check (n >= 8 && takers.isEmpty(), "none of the " + juce::String (n) + " buttons takes the keyboard " + takers.joinIntoString (", "));

    // the same with a click: Return and Space go on to the host
    Window window;
    window.addAndMakeVisible (header);
    header.setBounds (0, 0, 1000, 44);
    int clicked = 0;
    juce::StringArray moved;
    for (auto* c : header.getChildren())
        if (auto* b = dynamic_cast<juce::Button*> (c); b != nullptr && b->isVisible())
        {
            b->setEnabled (true);
            b->onClick = [&clicked] { ++clicked; };
            window.click (*b, b->getLocalBounds().toFloat().getCentre());
            if (! window.hasKeyboardFocus (false)) { moved.add (b->getName()); window.grabKeyboardFocus(); }
        }
    check (clicked >= 8 && moved.isEmpty(), juce::String (clicked) + " clicked: the keyboard stays where it was " + moved.joinIntoString (", "));
    window.removeChildComponent (&header);
}

//==============================================================================
/** Notes on which thread the trees are touched. */
struct Watcher : juce::ValueTree::Listener
{
    const std::thread::id home = std::this_thread::get_id();
    std::atomic<int> elsewhere { 0 };
    void note() { if (std::this_thread::get_id() != home) ++elsewhere; }
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { note(); }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override { note(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override { note(); }
    void valueTreeRedirected (juce::ValueTree&) override { note(); }
};

juce::String describe (const juce::XmlElement* xml)
{
    // the order of the children means nothing
    if (xml == nullptr) return "nothing";
    juce::StringArray lines;
    for (auto* part : xml->getChildIterator())
    {
        juce::StringArray attributes;
        for (int i = 0; i < part->getNumAttributes(); ++i) attributes.add (part->getAttributeName (i) + "=" + part->getAttributeValue (i));
        attributes.sort (false);
        lines.add (part->getTagName() + " " + attributes.joinIntoString (" "));
        for (auto* child : part->getChildIterator()) lines.add (part->getTagName() + "/" + child->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()));
    }
    lines.sort (false);
    return lines.joinIntoString ("\n");
}

void testSaving()
{
    std::printf ("Saving on another thread\n");
    {
        Plugin p;
        p.settle();
        Watcher watcher;
        p.apvts.state.addListener (&watcher);
        p.uiState.addListener (&watcher);

        p.set ("gain", -12.5f);
        const auto away = p.savedElsewhere();
        check (watcher.elsewhere == 0, "it touches none of the live trees (" + juce::String (watcher.elsewhere.load()) + " changes from the host's thread)");
        check (! p.undoManager.canUndo(), "and leaves the undo history alone");
        check (describe (away.get()).contains ("id=\"gain\" value=\"-12.5"), "a value changed just now is in it");
        p.apvts.state.removeListener (&watcher);
        p.uiState.removeListener (&watcher);
    }
    {
        Plugin p;
        p.presets.loadPreset (3);
        p.set ("freq", 440.0f);
        p.uiState.setProperty ("scale", 1.25, nullptr);
        p.uiState.getOrCreateChildWithName ("VIEW", nullptr).setProperty ("tab", 2, nullptr);
        auto routes = p.apvts.state.getOrCreateChildWithName ("MODULATION", nullptr);
        routes.appendChild (juce::ValueTree ("ROUTE", { { "source", "lfo1" }, { "depth", 0.5 } }), nullptr);
        routes.getChild (0).setProperty ("depth", 0.75, nullptr);
        p.apvts.state.appendChild (juce::ValueTree ("PARAM", { { "id", "from_a_newer_version" }, { "value", 0.25 } }), nullptr);
        const auto away = describe (p.savedElsewhere().get()), here = describe (p.saved().get());
        check (away == here, "it saves what the message thread saves" + (away == here ? juce::String() : "\n--- elsewhere\n" + away + "\n--- here\n" + here));
        check (away.contains ("depth=\"0.75\"") && away.contains ("WIRES") && away.contains ("from_a_newer_version") && away.contains ("Wired"), "the other parts of the state are in it");

        juce::MemoryBlock data;
        p.getStateInformation (data);
        Plugin q;
        juce::String restored;
        std::thread ([&] { q.setStateInformation (data.getData(), (int) data.getSize()); restored = describe (q.saved().get()); }).join();
        check (restored == away, "restored and saved again on another thread: the same");
        st::pumpMessages (0.05);
        check (describe (q.savedElsewhere().get()) == describe (q.saved().get()), "and after the message thread has seen it");
        q.apvts.state.getChildWithName ("MODULATION").removeAllChildren (nullptr);
        check (! describe (q.savedElsewhere().get()).contains ("ROUTE"), "changes to the restored state are followed");
    }
    {
        // the message thread edits while two others save
        Plugin p;
        std::atomic<bool> stop { false };
        std::atomic<int> saves { 0 }, broken { 0 };
        auto save = [&]
        {
            while (! stop)
            {
                const auto xml = p.saved();
                const auto* state = xml != nullptr ? xml->getChildByName ("STATE") : nullptr;
                int params = 0;
                if (state != nullptr) for (auto* c : state->getChildIterator()) params += c->hasTagName ("PARAM") ? 1 : 0;
                if (params != 8) ++broken;
                ++saves;
            }
        };
        std::thread one (save), two (save);
        auto routes = p.apvts.state.getOrCreateChildWithName ("MODULATION", &p.undoManager);
        const auto end = juce::Time::getMillisecondCounter() + 400;
        for (int i = 0; juce::Time::getMillisecondCounter() < end; ++i)
        {
            p.undoManager.beginNewTransaction();
            routes = p.apvts.state.getOrCreateChildWithName ("MODULATION", &p.undoManager);
            routes.appendChild (juce::ValueTree ("ROUTE", { { "source", "lfo" + juce::String (i) } }), &p.undoManager);
            if (routes.getNumChildren() > 8) routes.removeChild (0, &p.undoManager);
            p.set ("mix", (float) (i % 100));
            p.uiState.setProperty ("tab", i, nullptr);
            if (i % 5 == 0) p.undoManager.undo();
            if (i % 50 == 0) p.presets.loadPreset (i / 50 % 4);
            p.apvts.copyState();
        }
        stop = true;
        one.join();
        two.join();
        check (saves > 10 && broken == 0, juce::String (saves.load()) + " saves while the state was edited, " + juce::String (broken.load()) + " broken");
    }
}

//==============================================================================
/** A plug-in with more than values in its sessions: a modulation route, a tree of its own and a window that remembers things. */
struct Rich : Plugin
{
    static st::mod::Config config()
    {
        st::mod::Config c;
        c.numLfos = c.numEnvelopes = 0;
        c.numMacros = 1;
        return c;
    }
    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        auto l = Plugin::layout();
        st::mod::ModMatrix::addParameters (l, config());
        return l;
    }
    Rich() : Plugin (layout()) { matrix.addTarget ("freq"); }
    void stateRestored() override { restored.fetch_add (1, std::memory_order_relaxed); }     // (relaxed: it must not put the threads in order)

    /** Two different ones: preset 1 with a route of 0.25, preset 2 with one of 0.5, and so on. */
    juce::MemoryBlock session (int which)
    {
        presets.loadPreset (which);
        matrix.addRouting (macro, "freq", 0.25f * (float) which);
        auto parts = apvts.state.getOrCreateChildWithName ("PARTS", nullptr);
        parts.removeAllChildren (nullptr);
        for (int i = 0; i < 6; ++i) parts.appendChild (juce::ValueTree ("PART", { { "name", "part " + juce::String (which) } }), nullptr);
        uiState.setProperty ("scale", 1.0 + 0.25 * which, nullptr);
        uiState.setProperty ("tab", "tab " + juce::String (which), nullptr);
        uiState.getOrCreateChildWithName ("VIEW", nullptr).setProperty ("open", "view " + juce::String (which), nullptr);
        juce::MemoryBlock data;
        getStateInformation (data);
        return data;
    }
    /** Everything that a window reads, straight from the live trees as the plug-ins do. How many of these are none of a session's. */
    int look()
    {
        int wrong = 0;
        const auto one = [&wrong] (const juce::String& text, const char* start) { if (! text.startsWith (start)) ++wrong; };
        const auto name = presets.getCurrentName();
        if (name != "Loud" && name != "Dark" && name != "Kept") ++wrong;
        one (uiState["tab"].toString(), "tab ");
        for (const auto& child : uiState) one (child["open"].toString(), "view ");
        for (const auto& part : apvts.state.getChildWithName ("PARTS")) one (part["name"].toString(), "part ");
        if (undoManager.canUndo() && undoManager.getUndoDescriptions().isEmpty()) ++wrong;
        if (undoManager.canRedo() && undoManager.getRedoDescriptions().isEmpty()) ++wrong;
        if (matrix.getNumRoutings() > 1) ++wrong;
        juce::ignoreUnused (getUiScale(), matrix.getShownSources());
        return wrong;
    }

    void addToSession (juce::ValueTree& window) const override { if (learned.isNotEmpty()) window.setProperty ("learned", learned, nullptr); }
    float routeDepth() const { const auto r = matrix.getRouting (macro, "freq"); return r.has_value() ? r->depth : 0.0f; }

    static constexpr auto macro = st::mod::SourceId::macro (0);
    juce::String learned;
    st::mod::ModMatrix matrix { apvts, config() };
    std::atomic<int> restored { 0 };
};

/** What is true between a restore on another thread and the message thread's hearing of it. */
void testArrival()
{
    std::printf ("A session that arrives on another thread\n");
    Rich source;
    const auto loud = source.session (1), dark = source.session (2);
    const auto elsewhere = [] (auto&& what) { std::thread (what).join(); };
    const auto give = [&elsewhere] (Rich& p, const juce::MemoryBlock& m) { elsewhere ([&] { p.setStateInformation (m.getData(), (int) m.getSize()); }); };
    // (a tree keeps a preset's "200.0", where the parameter's nearest is 200.00002)
    const auto rounded = [] (std::unique_ptr<juce::XmlElement> xml)
    {
        for (auto* part : xml->getChildIterator())
            for (auto* x : part->getChildWithTagNameIterator ("PARAM")) x->setAttribute ("value", juce::String (x->getDoubleAttribute ("value"), 3));
        return xml;
    };
    const auto depthOf = [] (Rich& p) { return (double) p.apvts.state.getChildWithName ("MODULATION").getChild (0)["depth"]; };
    {
        Rich p;
        p.setStateInformation (loud.getData(), (int) loud.getSize());
        st::pumpMessages (0.02);
        p.restored = 0;
        Watcher watcher;
        p.apvts.state.addListener (&watcher);
        p.uiState.addListener (&watcher);
        give (p, dark);
        check (near (p.plain ("freq"), 200.0f, 0.01f) && near (p.plain ("gain"), 0.0f) && near (p.routeDepth(), 0.5f), "the sound has its values and its modulation at once");
        check (p.presets.getCurrentName() == "Loud" && p.uiState["tab"] == "tab 1" && p.restored == 0, "the trees still are what they were");
        check (p.getProgramName (0) == "Dark" && p.copyUiState()["tab"] == "tab 2", "the host is told the new name, and the new window can be asked for");
        elsewhere ([&] { p.set ("time", 1234.0f); });
        juce::String away, before;
        elsewhere ([&] { away = describe (p.saved().get()); before = describe (rounded (p.saved()).get()); });
        check (away.contains ("Dark") && away.contains ("tab 2") && away.contains ("1234"), "saved right then, it is the new session with what the host has changed since");
        st::pumpMessages (0.02);
        check (watcher.elsewhere == 0, "the trees are changed by the message thread alone (" + juce::String (watcher.elsewhere.load()) + " times by the host's)");
        check (p.restored == 1 && p.presets.getCurrentName() == "Dark" && p.presets.getCurrentIndex() == 2 && p.uiState["tab"] == "tab 2" && near (p.getUiScale(), 1.5f)
               && near ((float) depthOf (p), 0.5f), "then they have it");
        check (near (p.plain ("time"), 1234.0f, 0.01f) && near (p.plain ("freq"), 200.0f, 0.01f) && ! p.undoManager.canUndo(), "what the host has changed since stays, with nothing to undo");
        const auto here = describe (rounded (p.saved()).get());
        check (here == before, "and it saves the same" + (here == before ? juce::String() : "\n--- before\n" + before + "\n--- now\n" + here));
        p.apvts.state.removeListener (&watcher);
        p.uiState.removeListener (&watcher);
    }
    {
        Rich p;
        give (p, loud);
        give (p, dark);
        const auto here = describe (p.saved().get());
        check (here.contains ("Dark") && p.presets.getCurrentName() == "Dark" && p.uiState["tab"] == "tab 2", "saved on the message thread before it has heard of two of them: the last one");
        st::pumpMessages (0.02);
        check (p.restored == 1 && describe (p.saved().get()) == here, "it is told once, and nothing changes");
    }
    {
        Rich p;
        give (p, dark);
        p.presets.loadPreset (1);
        st::pumpMessages (0.02);
        check (p.presets.getCurrentName() == "Loud" && near (p.plain ("gain"), 6.0f) && near (p.plain ("freq"), 1000.0f, 0.1f) && near (p.routeDepth(), 0.0f) && p.uiState["tab"] == "tab 2",
               "a preset loaded in between counts, with the session's window");
    }
    {
        Rich p;
        p.presets.loadPreset (1);
        give (p, dark);
        p.ab.toggle();                  // B starts as a copy
        p.set ("freq", 5000.0f);
        p.ab.toggle();
        st::pumpMessages (0.02);
        check (p.presets.getCurrentName() == "Dark" && near (p.plain ("freq"), 200.0f, 0.01f) && near (p.routeDepth(), 0.5f), "A/B in between: A is the session");
    }
    {
        Rich p;
        p.set ("gain", -6.0f);
        p.settle();
        p.undoManager.beginNewTransaction();
        p.set ("gain", -12.0f);
        p.apvts.copyState();
        give (p, dark);
        p.undoLastStep();
        check (near (p.plain ("gain"), 0.0f) && p.presets.getCurrentName() == "Dark", "undo in between takes nothing of the session back");
    }
    {
        const auto only = [] (const juce::MemoryBlock& m, const char* gone)
        {
            auto xml = juce::AudioProcessor::getXmlFromBinary (m.getData(), (int) m.getSize());
            xml->deleteAllChildElementsWithTagName (gone);
            juce::MemoryBlock out;
            juce::AudioProcessor::copyXmlToBinary (*xml, out);
            return out;
        };
        Rich p;
        p.setStateInformation (loud.getData(), (int) loud.getSize());
        give (p, only (dark, "UI"));
        juce::String away;
        elsewhere ([&] { away = describe (p.saved().get()); });
        check (away.contains ("Dark") && away.contains ("tab 1"), "a session without a window: saved with the one there is");
        st::pumpMessages (0.02);
        check (p.presets.getCurrentName() == "Dark" && p.uiState["tab"] == "tab 1", "and that one stays");
        p.setStateInformation (loud.getData(), (int) loud.getSize());
        give (p, only (dark, "STATE"));
        check (p.getProgramName (0) == "Loud", "one with nothing but a window leaves the name");
        st::pumpMessages (0.02);
        check (p.presets.getCurrentName() == "Loud" && near (p.plain ("gain"), 6.0f) && near (p.routeDepth(), 0.25f) && p.uiState["tab"] == "tab 2", "and the sound");
        elsewhere ([&] { p.setStateInformation ("rubbish", 7); p.setStateInformation (nullptr, 0); });
        st::pumpMessages (0.02);
        check (p.presets.getCurrentName() == "Loud", "rubbish is none");
    }
    {
        Rich p;
        p.learned = "a noise";
        juce::String away;
        elsewhere ([&] { away = describe (p.saved().get()); });
        check (away.contains ("a noise") && describe (p.saved().get()).contains ("a noise") && ! p.uiState.hasProperty ("learned"), "what only the sound knows is saved on any thread, and the live window is left alone");
    }
    {
        struct Editor : st::EditorBase
        {
            explicit Editor (Rich& r) : EditorBase (r, 600, 400), tab (r.uiState["tab"].toString()) { relayout(); }
            void layout (juce::Rectangle<int>) override {}
            juce::String tab;
        };
        Rich p;
        give (p, dark);
        Editor editor (p);
        check (editor.tab == "tab 2", "a window opened in between starts as the session left it");
        {
            auto gone = std::make_unique<Rich>();
            give (*gone, loud);
        }
        st::pumpMessages (0.02);
        check (true, "an instance removed in between isn't told");
    }
}

/** Some hosts restore on a thread of their own while the window is open. What goes wrong there is a use of freed memory, which a
    normal build may survive: run this one with address and thread sanitizers too (docs/QUALITY.md). */
void testRestoring()
{
    std::printf ("Restoring on another thread\n");
    Rich p;
    const juce::MemoryBlock sessions[] = { p.session (1), p.session (2) };
    const auto restore = [&] (int i) { p.setStateInformation (sessions[i].getData(), (int) sessions[i].getSize()); };
    const auto kept = p.presets.getUserDirectory().getChildFile (juce::String ("Kept") + st::PresetManager::fileExtension);

    for (const bool busy : { false, true })
    {
        const juce::String when = busy ? " (while the host saves and automates, and the window edits)" : "";
        std::atomic<bool> stop { false };
        std::atomic<int> wrong { 0 };
        int restores = 0, rounds = 0;

        std::thread host ([&]
        {
            juce::MemoryBlock saved;
            for (; ! stop; ++restores)
            {
                restore (restores % 2);
                for (int i = 0; busy && i < 10; ++i)
                {
                    const auto name = p.getProgramName (0);
                    if (name != "Loud" && name != "Dark" && name != "Kept") ++wrong;
                    p.getStateInformation (saved);
                }
                std::this_thread::sleep_for (std::chrono::microseconds (50));
            }
        });
        std::thread automation ([&]
        {
            for (int i = 0; busy && ! stop; ++i)
            {
                p.set ("time", (float) (i % 10));
                std::this_thread::sleep_for (std::chrono::microseconds (20));
            }
        });

        const auto end = juce::Time::getMillisecondCounterHiRes() + gSeconds * 1000.0;
        for (; juce::Time::getMillisecondCounterHiRes() < end; ++rounds)
        {
            for (int i = 0; i < 100; ++i) wrong += p.look();
            if (busy)
            {
                switch (rounds % 8)
                {
                    case 0: p.presets.loadPreset (1 + rounds / 8 % 2); break;
                    case 1: p.matrix.addRouting (Rich::macro, "freq", 0.75f); break;
                    case 2: p.uiState.setProperty ("tab", "tab " + juce::String (rounds), nullptr); break;
                    case 3: p.undoLastStep(); break;
                    case 4: p.undoManager.redo(); break;
                    case 5: p.ab.toggle(); break;
                    case 6: p.matrix.removeRouting (Rich::macro, "freq"); break;
                    case 7: if (rounds % 64 == 7) p.presets.saveUserPreset ("Kept"); break;
                    default: break;
                }
            }
            st::pumpMessages (0.001);
        }
        stop = true;
        automation.join();
        host.join();
        st::pumpMessages (0.05);
        p.restored = 0;
        std::thread ([&] { restore (1); ++restores; }).join();
        for (int i = 0; i < 500 && p.restored == 0; ++i) st::pumpMessages (0.01);

        check (restores > 10 && rounds > 10 && wrong == 0, juce::String (restores) + " restores, " + juce::String (rounds * 100) + " looks at everything, " + juce::String (wrong.load()) + " wrong" + when);
        check (p.restored > 0 && p.presets.getCurrentName() == "Dark" && p.presets.getCurrentIndex() == 2, "the last session's preset is the current one" + when);
        check (near (p.plain ("freq"), 200.0f, 0.01f) && ! p.undoManager.canUndo(), "its values are set, and there is nothing to undo" + when);
        const auto route = p.matrix.getRouting (Rich::macro, "freq");
        check (route.has_value() && near (route->depth, 0.5f) && p.uiState["tab"] == "tab 2" && near (p.getUiScale(), 1.5f), "its modulation and its window, too" + when);
    }
    kept.deleteFile();
    kept.getParentDirectory().deleteFile();                         // (a folder only goes when it is empty)
    kept.getParentDirectory().getParentDirectory().deleteFile();
}

//==============================================================================
void testUndo()
{
    std::printf ("Undo\n");
    using namespace st::testing;
    Plugin p;
    juce::Component root;
    root.setSize (600, 200);
    st::Knob gain (p.param ("gain"), &p.undoManager, "Gain"), dial (p.param ("freq"), &p.undoManager, "Frequency");
    st::Fader mix (p.param ("mix"), &p.undoManager, "Mix");
    dial.setLook (st::Knob::Look::dial);
    dial.setRimParameter (&p.param ("time"), "Time");
    int x = 0;
    for (juce::Component* c : { (juce::Component*) &gain, (juce::Component*) &mix, (juce::Component*) &dial })
    {
        root.addAndMakeVisible (c);
        c->setBounds (x, 0, 170, 180);
        x += 180;
    }
    const auto reset = juce::ModifierKeys::commandModifier;
    const auto rim = dial.getDialBounds().getCentre().translated (0.0f, -dial.getDialBounds().getHeight() * 0.5f + 5.0f);
    auto away = [&p] { p.set ("gain", -20.0f); p.set ("mix", 10.0f); p.set ("freq", 300.0f); p.set ("time", 900.0f); p.settle(); };

    away();
    click (gain, gain.getDialBounds().getCentre(), reset);
    p.undoManager.undo();
    check (near (p.plain ("gain"), -20.0f), "undo right after a click takes it back (" + juce::String (p.plain ("gain")) + ")");

    away();
    click (gain, gain.getDialBounds().getCentre(), reset);
    click (mix, { 85.0f, 60.0f }, reset);
    p.undoLastStep();
    check (near (p.plain ("mix"), 10.0f) && near (p.plain ("gain"), 0.0f), "two clicks at once are two steps: undo takes back the second only (gain " + juce::String (p.plain ("gain")) + ", mix " + juce::String (p.plain ("mix")) + ")");
    p.undoLastStep();
    check (near (p.plain ("gain"), -20.0f), "then the first");

    away();
    click (dial, dial.getDialBounds().getCentre(), reset);
    click (dial, rim, reset);
    check (p.steps() == 2, "the middle of a dial and its ring: " + juce::String (p.steps()) + " steps");
    check (p.undoManager.getUndoDescription().startsWith ("Time"), "named after the last: " + p.undoManager.getUndoDescription());

    away();
    const auto from = mix.getLocalBounds().toFloat().getCentre();
    auto drag = [] (juce::Component& c, juce::Point<float> at, float by)
    {
        c.mouseDown (mouseEvent (c, at));
        c.mouseDrag (mouseEvent (c, at.translated (0.0f, -by * 0.5f)));
        c.mouseDrag (mouseEvent (c, at.translated (0.0f, -by)));
        c.mouseUp (mouseEvent (c, at.translated (0.0f, -by)));
    };
    drag (mix, from, 30.0f);
    drag (gain, gain.getDialBounds().getCentre(), 30.0f);
    drag (dial, rim, 30.0f);
    check (p.steps() == 3, "three drags at once: " + juce::String (p.steps()) + " steps");

    // what the host automates between two edits isn't part of the second one
    away();
    p.set ("time", 1500.0f);
    click (gain, gain.getDialBounds().getCentre(), reset);
    p.undoLastStep();
    check (near (p.plain ("time"), 1500.0f, 0.1f) && near (p.plain ("gain"), -20.0f), "a value the host had changed before stays (" + juce::String (p.plain ("time")) + ")");
}

//==============================================================================
void testPrompt()
{
    std::printf ("Text prompt\n");
    const juce::KeyPress escape (juce::KeyPress::escapeKey, {}, 27);
    Window root;
    int confirmed = 0;
    auto open = [&] { st::TextPrompt::show (root, "Name", "My Sound", "Save", [&] (const juce::String&) { ++confirmed; }); return childOf<st::TextPrompt> (root); };

    auto* prompt = open();
    check (prompt != nullptr && prompt->isVisible(), "it is open");
    if (prompt == nullptr) return;
    // one of its buttons has the keyboard, as after a Tab
    if (auto* button = childOf<juce::Button> (*prompt)) { button->setWantsKeyboardFocus (true); button->grabKeyboardFocus(); }
    check (dynamic_cast<juce::Button*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr, "a button has the keyboard");
    root.getPeer()->handleKeyPress (escape);
    check (! prompt->isVisible() && confirmed == 0, "Esc closes it all the same, and confirms nothing");
    st::pumpMessages (0.05);
    check (childOf<st::TextPrompt> (root) == nullptr, "and it is gone");

    if (auto* again = open())
    {
        check (! again->keyPressed (juce::KeyPress ('a')) && again->isVisible(), "other keys are not its own");
        childOf<juce::TextEditor> (*again)->onEscapeKey();
        check (! again->isVisible() && confirmed == 0, "Esc in the field");
    }
    st::pumpMessages (0.05);
}

//==============================================================================
/** Types into a control through its double-click. */
void type (juce::Component& c, juce::Point<float> at, const juce::String& text)
{
    st::testing::doubleClick (c, at);
    if (auto* field = st::testing::openField (c)) { field->setText (text, false); field->onReturnKey(); }
    st::pumpMessages (0.01);
}

void testTyped()
{
    std::printf ("Typed values\n");
    using namespace st::testing;
    Plugin p;

    {
        juce::Component root;
        root.setSize (1200, 200);
        struct Case { const char *id, *text; float expected; };
        const float stays = -12345.0f;
        const juce::String minus = juce::String::charToString (0x2212);
        const auto withMinus = minus + "7,5";
        const Case cases[] = {
            { "gain", "abc", stays }, { "gain", "", stays }, { "gain", "nan", stays }, { "gain", "dB", stays }, { "gain", "-", stays },
            { "gain", "-6", -6.0f }, { "gain", "-3,5", -3.5f }, { "gain", "+3,25 dB", 3.25f }, { "gain", "-inf", -60.0f }, { "gain", "2x", 6.0206f }, { "gain", "50%", -6.0206f },
            { "gain", withMinus.toRawUTF8(), -7.5f }, { "gain", "0,5x", -6.0206f }, { "gain", "-3,125", -3.125f },
            { "freq", "hello", stays }, { "freq", "a", stays }, { "freq", "kHz", stays }, { "freq", "1,5k", 1500.0f }, { "freq", "1.5 kHz", 1500.0f }, { "freq", "250,5", 250.5f },
            { "freq", "A4", 440.0f }, { "freq", "1,250", 1250.0f }, { "freq", "1,250k", 1250.0f }, { "freq", "1,250.5", 1250.5f }, { "freq", "1.250,5", 1250.5f }, { "freq", "12 000", 12000.0f },
            { "mix", "x", stays }, { "mix", "12,5", 12.5f }, { "mix", "12,5 %", 12.5f }, { "mix", "0", 0.0f }, { "mix", "33", 33.0f },
            { "time", "soon", stays }, { "time", "12,5 ms", 12.5f }, { "time", "1,5 s", 1500.0f }, { "time", "1,250 s", 1250.0f }, { "time", "1,250", 1250.0f }, { "time", "20", 20.0f },
            { "ratio", "to one", stays }, { "ratio", "2,5:1", 2.5f }, { "ratio", "inf", 100.0f }, { "ratio", "8", 8.0f },
            { "kind", "Plate", 2.0f }, { "kind", "room", 0.0f }, { "kind", "Garage", stays }, { "kind", "7", stays },
            { "cut", "off", 0.0f }, { "cut", "of", stays }, { "cut", "high", stays }, { "cut", "120,5", 120.5f }, { "cut", "90", 90.0f },
            { "strict", "7.5", 7.5f }, { "strict", "7,5", 7.5f }, { "strict", "7 or 8", stays }, { "strict", "much", stays },
        };
        for (const auto& c : cases)
        {
            st::Knob knob (p.param (c.id), &p.undoManager, "Knob");
            st::NumberBox box (p.param (c.id), &p.undoManager, "Box");
            root.addAndMakeVisible (knob);
            root.addAndMakeVisible (box);
            knob.setBounds (0, 0, 80, 110);
            box.setBounds (100, 0, 120, 24);
            const auto text = juce::String::fromUTF8 (c.text);
            for (juce::Component* control : { (juce::Component*) &knob, (juce::Component*) &box })
            {
                p.set (c.id, juce::String (c.id) == "kind" ? 1.0f : 3.0f + (juce::String (c.id) == "freq" ? 700.0f : 0.0f));
                p.settle();
                const float before = p.plain (c.id), expected = juce::exactlyEqual (c.expected, stays) ? before : c.expected;
                type (*control, control == &knob ? knob.getDialBounds().getCentre() : box.getLocalBounds().toFloat().getCentre(), text);
                p.apvts.copyState();
                const float now = p.plain (c.id);
                const bool ok = near (now, expected, juce::jmax (0.002f, std::abs (expected) * 1.0e-4f)) && p.steps() == (near (before, expected, 1.0e-4f) ? 0 : 1);
                if (! ok || control == &knob) check (ok, juce::String (c.id) + (control == &knob ? " knob" : " box") + ", \"" + text + "\": " + juce::String (now) + ", expected " + juce::String (expected) + ", " + juce::String (p.steps()) + " steps");
            }
        }
    }
    {
        // the same value once more is no edit: no step, and the last one keeps its name
        juce::Component root;
        root.setSize (400, 200);
        st::Knob gain (p.param ("gain"), &p.undoManager, "Gain");
        root.addAndMakeVisible (gain);
        gain.setBounds (0, 0, 80, 110);
        p.set ("gain", 3.0f);
        p.settle();
        p.undoManager.beginNewTransaction ("Something else");
        p.apvts.state.setProperty ("other", 1, &p.undoManager);
        type (gain, gain.getDialBounds().getCentre(), "3");
        type (gain, gain.getDialBounds().getCentre(), "+3.0");
        type (gain, gain.getDialBounds().getCentre(), "what");
        p.apvts.copyState();
        check (p.steps() == 1 && p.undoManager.getUndoDescription() == "Something else", "typing the value it has: " + juce::String (p.steps()) + " step, \"" + p.undoManager.getUndoDescription() + "\"");
    }
    {
        // every kind of field closes when something else is clicked, and what was typed counts
        Window window;
        auto* panel = new juce::Component();         // what a click beside the controls goes to: the parent of the field's owner
        window.addAndMakeVisible (panel);
        panel->setBounds (window.getLocalBounds());
        auto* knob = new st::Knob (p.param ("gain"), &p.undoManager, "Gain");
        auto* box = new st::NumberBox (p.param ("gain"), &p.undoManager, "Gain");
        auto* fader = new st::Fader (p.param ("gain"), &p.undoManager, "Gain");
        auto* curve = new st::ToneCurve ({ { &p.param ("gain"), "Low", {} }, { &p.param ("mix"), "High", {} } }, &p.undoManager);
        auto* dial = new st::Knob (p.param ("time"), &p.undoManager, "Time");
        dial->setLook (st::Knob::Look::dial);
        dial->setRimParameter (&p.param ("gain"), "Gain");
        auto* scale = new st::FrequencyScale (p.param ("freq"), p.param ("gain"), &p.undoManager);
        auto* other = new st::Fader (p.param ("mix"), &p.undoManager, "Mix");
        int x = 0;
        for (juce::Component* c : { (juce::Component*) knob, (juce::Component*) box, (juce::Component*) fader, (juce::Component*) curve, (juce::Component*) dial, (juce::Component*) other, (juce::Component*) scale })
        {
            panel->addAndMakeVisible (c);
            c->setBounds (x, 20, c == scale ? 320 : 100, c == box ? 24 : 160);
            x += 110;
        }
        struct Field { const char* name; juce::Component* owner; std::function<void()> open; };
        const Field fields[] = { { "knob", knob, [&] { knob->showTextEntry(); } }, { "number box", box, [&] { doubleClick (*box, { 50.0f, 12.0f }); } },
                                 { "fader", fader, [&] { doubleClick (*fader, { 50.0f, 60.0f }); } }, { "tone curve", curve, [&] { curve->showTextEntry (0); } },
                                 { "ring of a dial", dial, [&] { dial->showRimTextEntry(); } } };
        for (const auto& f : fields)
        {
            p.set ("gain", 3.0f);
            p.set ("mix", 50.0f);
            p.settle();
            f.open();
            auto* field = openField (*f.owner);
            check (field != nullptr, juce::String (f.name) + ": the field is open");
            if (field == nullptr) continue;
            field->setText ("-9", false);
            window.click (*field, field->getLocalBounds().toFloat().getCentre());
            check (openField (*f.owner) == field && near (p.plain ("gain"), 3.0f), juce::String (f.name) + ": a click into the field leaves it open");
            window.click (*panel, { 990.0f, 280.0f });
            st::pumpMessages (0.01);
            check (openField (*f.owner) == nullptr && near (p.plain ("gain"), -9.0f), juce::String (f.name) + ": a click beside it closes it and takes the value (" + juce::String (p.plain ("gain")) + ")");

            // onto another control: two steps, the typed value first
            p.settle();
            f.open();
            if (auto* second = openField (*f.owner)) second->setText ("-12", false);
            window.click (*other, { 50.0f, 60.0f });
            click (*other, { 50.0f, 60.0f }, juce::ModifierKeys::altModifier);
            const auto from = juce::Point<float> (50.0f, 60.0f);
            other->mouseDown (mouseEvent (*other, from));
            other->mouseDrag (mouseEvent (*other, from.translated (0.0f, 20.0f)));
            other->mouseUp (mouseEvent (*other, from.translated (0.0f, 20.0f)));
            st::pumpMessages (0.01);
            check (openField (*f.owner) == nullptr && near (p.plain ("gain"), -12.0f), juce::String (f.name) + ": so does a click on another control");
            p.undoLastStep();
            check (near (p.plain ("mix"), 50.0f) && near (p.plain ("gain"), -12.0f), juce::String (f.name) + ": and its edit is a step of its own");

            // untouched, it changes nothing: what it shows is rounded
            p.set ("gain", 1.2345f);
            p.settle();
            f.open();
            window.click (*panel, { 990.0f, 280.0f });
            st::pumpMessages (0.01);
            check (juce::exactlyEqual (p.plain ("gain"), p.param ("gain").convertFrom0to1 (p.param ("gain").getValue())) && near (p.plain ("gain"), 1.2345f, 1.0e-5f) && p.steps() == 0,
                   juce::String (f.name) + ": only looked at, it changes nothing");
        }
    }
    {
        juce::Component root;
        root.setSize (400, 200);
        st::FrequencyScale scale (p.param ("freq"), p.param ("ratio"), &p.undoManager);
        root.addAndMakeVisible (scale);
        scale.setBounds (0, 0, 320, 160);
        // the marker in the middle is over the ruler
        juce::Point<float> at { 160.0f, 0.0f };
        while (at.y < 160.0f && ! scale.hitTest ((int) at.x, (int) at.y)) at.y += 1.0f;
        at.y += 60.0f;
        while (at.y > 0.0f && ! scale.hitTest ((int) at.x, (int) at.y)) at.y -= 1.0f;
        for (const auto& [text, hz, steps] : { std::tuple { "words", 1000.0f, 0 }, { "2,5k", 2500.0f, 1 }, { "2.5 kHz", 2500.0f, 0 }, { "440", 440.0f, 1 } })
        {
            p.undoManager.clearUndoHistory();
            if (steps == 0 && juce::String (text) == "words") { p.set ("freq", 1000.0f); p.settle(); }
            type (scale, at, text);
            check (near (p.plain ("freq"), hz, 0.05f) && p.steps() == steps, "frequency scale, \"" + juce::String (text) + "\": " + juce::String (p.plain ("freq")) + " Hz, " + juce::String (p.steps()) + " steps");
        }
    }
    check (near (st::params::parseHz ("1,5k"), 1500.0f) && near (st::params::parseHz ("440"), 440.0f) && near (st::params::parseHz ("words"), 0.0f), "parseHz");
    check (near (st::params::parseDb ("-3,5 dB"), -3.5f) && near (st::params::parseDb ("words"), 0.0f), "parseDb");
}

//==============================================================================
void testPresets()
{
    std::printf ("Factory presets\n");
    Plugin a, b;
    const auto &one = a.presets.getPresets(), &two = b.presets.getPresets();
    check (one.size() == 4 && two.size() == 4, "Init and three more");
    int shared = 0;
    for (size_t i = 0; i < juce::jmin (one.size(), two.size()); ++i) shared += one[i].state.isValid() && one[i].state == two[i].state ? 1 : 0;
    check (shared == (int) one.size(), juce::String (shared) + " of " + juce::String ((int) one.size()) + " are the same object in both instances");

    a.presets.loadPreset (3);
    a.set ("gain", 9.0f);
    if (auto wires = a.apvts.state.getChildWithName ("WIRES"); wires.isValid()) wires.setProperty ("count", 99, nullptr);
    a.apvts.copyState();
    b.presets.loadPreset (3);
    check (near (b.plain ("gain"), -3.0f) && (int) b.apvts.state.getChildWithName ("WIRES")["count"] == 3, "what one instance does with a preset never reaches the other");
    b.presets.loadPreset (1);
    check (near (b.plain ("gain"), 6.0f) && b.presets.getCurrentName() == "Loud" && ! b.presets.isModified(), "loading");

    // the same name with another content
    a.presets.addFactoryPreset ("Own", "Test", { { "gain", 1.0f } });
    b.presets.addFactoryPreset ("Own", "Test", { { "gain", 2.0f } });
    int which = 7;
    a.presets.addFactoryPreset ("Made", "Test", { { "gain", 1.0f } }, [&which] (juce::ValueTree& s) { s.setProperty ("which", which, nullptr); });
    which = 8;
    b.presets.addFactoryPreset ("Made", "Test", { { "gain", 1.0f } }, [&which] (juce::ValueTree& s) { s.setProperty ("which", which, nullptr); });
    a.presets.loadPreset (4);
    b.presets.loadPreset (4);
    check (near (a.plain ("gain"), 1.0f) && near (b.plain ("gain"), 2.0f), "one that differs between instances stays its own");
    check ((int) a.presets.getPresets()[5].state["which"] == 7 && (int) b.presets.getPresets()[5].state["which"] == 8, "also when only its own part differs");

    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    std::vector<std::unique_ptr<std::thread>> threads;
    std::atomic<int> good { 0 };
    for (int t = 0; t < 4; ++t)
        threads.push_back (std::make_unique<std::thread> ([&]
        {
            for (int i = 0; i < 10; ++i)
            {
                st::PresetManager m (a.apvts, "ST Shell Tests", "ST Plugin");
                m.addFactoryPreset ("Loud", "Test", { { "gain", 6.0f } });
                if (m.getPresets().size() == 2 && near ((float) m.getPresets()[1].state.getChildWithProperty ("id", "gain")["value"], 6.0f)) ++good;
            }
        }));
    for (auto& t : threads) t->join();
    check (good == 40, "instances made on several threads at once (" + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 1) + " ms)");
}

//==============================================================================
void testEased()
{
    std::printf ("Eased values\n");
    for (const double rate : { 60.0, 120.0, 240.0 })
        for (const float target : { 1.0f, 0.0f, 300.0f, 1000.0f, -4000.0f, 20000.0f })
            for (const float speed : { 4.0f, 14.0f, 60.0f })
            {
                st::Animated a;
                a.snap (juce::exactlyEqual (target, 0.0f) ? 1.0f : 0.0f);
                a.setTarget (target);
                int ticks = 0;
                while (a.tick (1.0 / rate, speed) && ticks < 20000) ++ticks;
                const bool ok = juce::exactlyEqual (a.current, target) && ! a.tick (1.0 / rate, speed);
                if (! ok || (juce::exactlyEqual (speed, 14.0f) && juce::exactlyEqual (rate, 120.0)))
                    check (ok, "to " + juce::String (target) + " at " + juce::String (rate, 0) + " Hz, speed " + juce::String (speed) + ": arrives (" + juce::String (a.current, 6) + " after " + juce::String (ticks) + " ticks)");
            }

    // a window repaints while tick() says that it moves: what it painted last has to be the end
    bool painted = true;
    for (const double dt : { 1.0 / 240.0, 1.0 / 60.0, 0.05, 0.1 })
        for (const float speed : { 4.0f, 14.0f, 60.0f, 100.0f })
        {
            st::Animated a;
            a.snap (0.0f);
            a.setTarget (1.0f);
            float last = a.current;
            for (int i = 0; i < 20000 && a.tick (dt, speed); ++i) last = a.current;
            if (std::abs (last - 1.0f) > 1.0e-4f) { painted = false; std::printf ("       dt %.4f, speed %.0f: painted last at %f\n", dt, speed, last); }
        }
    check (painted, "the last move is told, too");

    st::Animated still;
    still.snap (0.5f);
    check (! still.tick (1.0 / 60.0), "at rest it doesn't move");
    still.setTarget (0.6f);
    check (still.tick (0.0) && juce::exactlyEqual (still.current, 0.5f), "no time, no way");
}

//==============================================================================
/** An instance on a track whose card has a handle and five knobs. */
struct OnTrack : Plugin
{
    struct View : st::CardView
    {
        explicit View (OnTrack& p) : CardView (p), plug (p) {}
        OnTrack& plug;
        int menus = 0;
        void paintPicture (juce::Graphics& g, juce::Rectangle<float> r, Mode m) override
        {
            if (m != Mode::small) st::card::grid (g, r, m == Mode::open);
            g.setColour (st::Theme::get().curve);
            const float y = r.getCentreY() - plug.plain ("gain");
            g.strokePath (st::card::line (60, [&] (float x) { return juce::Point<float> (r.getX() + x * r.getWidth(), y + 12.0f * std::sin (9.0f * x)); }), juce::PathStrokeType (2.0f));
            if (m != Mode::small) st::card::pill (g, { r.getCentreX(), y }, st::Theme::get().modulation, true, m == Mode::open);
        }
        Heading getHeading() const override { return { "Bell", "1 of 2", st::Theme::get().modulation, [this] { ++const_cast<View*> (this)->menus; } }; }
        std::vector<Handle> getHandles (juce::Rectangle<float> r) const override
        {
            const float cy = r.getCentreY();
            return { { juce::Rectangle<float> (34.0f, 20.0f).withCentre ({ r.getCentreX(), cy - plug.plain ("gain") }), "Gain", nullptr, plug.apvts.getParameter ("gain"),
                       {}, [cy] (float y) { return cy - y; }, {} } };
        }
        std::vector<KnobSpec> getKnobs() const override
        {
            std::vector<KnobSpec> k;
            for (auto [id, name] : { std::pair<const char*, const char*> { "freq", "Freq" }, { "gain", "Gain" }, { "mix", "Mix" }, { "time", "Time" }, { "ratio", "Ratio" } })
                k.push_back ({ plug.apvts.getParameter (id), name, {}, false, {} });
            return k;
        }
    };

    OnTrack (const juce::String& track, const juce::String& words = {}) : style (words)
    {
        juce::AudioProcessor::TrackProperties t;
        t.name = track;
        updateTrackProperties (t);
    }
    juce::String style;
    std::unique_ptr<juce::Component> createStripView() override { return std::make_unique<View> (*this); }
    int getStripWidth (int h) const override { return st::CardView::widthFor (h, 1.0f, 5); }
    st::InstanceRegistry::Card getCard() const override { return { "Test", "M1.5 10.5C5 10.5 5.6 4 8.6 4S11.6 13 14 13S16 10.5 16.5 10.5", style }; }
    juce::RangedAudioParameter* getCardBypass() const override { return apvts.getParameter ("strict"); }
};

void shoot (juce::Component& c, const char* name)
{
    if (gShots.isEmpty()) return;
    const auto file = juce::File (gShots).getChildFile (juce::String ("multiview-") + name + ".png");
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f), out);
}

void testMultiView()
{
    std::printf ("Multiview\n");
    using MV = st::MultiView;
    {
        auto& t = st::Theme::get();     // as the plug-ins look
        t.style = st::Theme::Style::silk;
        t.bg0 = juce::Colour (0xff111013);  t.bg1 = juce::Colour (0xff18171b);  t.bg2 = juce::Colour (0xff232228);  t.displayTop = juce::Colour (0xff27252c);
        t.text = juce::Colour (0xffeeedf1);  t.textDim = juce::Colour (0xffa3a1aa);  t.textFaint = juce::Colour (0xff8f8d97);
        t.curve = juce::Colour (0xfff5f1ec);  t.accent = juce::Colour (0xffc9c6d3);
    }
    std::vector<std::unique_ptr<OnTrack>> all;
    for (int i = 0; i < 24; ++i)
        for (int k = 0; k <= i % 5; ++k)
            all.push_back (std::make_unique<OnTrack> ("Track " + juce::String (i + 1), i == 7 && k == 1 ? "Warm Valve" : ""));
    auto uid = [&] (size_t i) { return all[i]->getInstanceUid(); };

    Window window;
    window.getPeer()->setBounds ({ 0, 0, 1040, 620 }, false);
    window.setBounds (0, 0, 1040, 620);
    auto* mv = new MV (*all[3]);          // (the window deletes it)
    window.addAndMakeVisible (mv);
    mv->setBounds (0, 0, 1040, 620);
    mv->setSmallCards (false);
    auto settle = [&] { for (int i = 0; i < 40; ++i) mv->tick (0.02); };
    settle();
    check (mv->getNumRows() == 24 && mv->getNumModules() == (int) all.size(), "a row for every track, a card for every plug-in");
    shoot (*mv, "rows");

    // the bar: every pixel scrolled moves it a little, never back, never in jumps, over exactly what is on screen
    {
        const float max = mv->getMaxScroll();
        float least = 1.0e9f, most = 0.0f, listMost = 0.0f;
        mv->setScroll (0.0f);
        auto last = mv->getListBar();
        const float firstTop = last.getStart();
        float lastList = mv->getListScroll();
        for (float y = 1.0f; y <= max; y += 1.0f)
        {
            mv->setScroll (y);
            const auto now = mv->getListBar();
            const float d = (now.getStart() + now.getEnd() - last.getStart() - last.getEnd()) * 0.5f;
            least = juce::jmin (least, d);
            most = juce::jmax (most, d);
            listMost = juce::jmax (listMost, mv->getListScroll() - lastList);
            last = now;
            lastList = mv->getListScroll();
        }
        check (max > 500.0f && least > 0.02f && most < 1.0f, "the bar moves with every pixel, smoothly (" + juce::String (least, 3) + " to " + juce::String (most, 3) + " px)");
        check (listMost > 0.0f && listMost < 1.0f && lastList > 10.0f, "a long track list scrolls along to its end (" + juce::String (lastList, 0) + " px)");
        check (last.getEnd() - lastList <= 572.5f && firstTop < 10.0f, "the bar ends at the list's end");
        mv->setScroll (0.0f);
    }
    // the list: a click glides to the track, dragging the bar scrolls
    {
        auto* list = &mv->getTrackList();
        window.click (*list, { 60.0f, 400.0f });
        mv->tick (0.05);
        const float underway = mv->getScroll();
        settle();
        check (underway > 0.0f && underway < mv->getScroll() && mv->getScroll() > 400.0f, "a click in the list glides there");
        mv->setScroll (0.0f);
        const auto bar = mv->getListBar();
        const juce::Point<float> from (60.0f, bar.getStart() + 10.0f);
        const auto down = st::testing::mouseEvent (*list, from);
        list->mouseDown (down);
        float worst = 0.0f;
        for (float d = 4.0f; d <= 200.0f; d += 4.0f)
        {
            const auto e = down.withNewPosition (from.translated (0.0f, d));
            list->mouseDrag (e);
            worst = juce::jmax (worst, std::abs (mv->getListBar().getStart() - mv->getListScroll() - bar.getStart() - d));
        }
        list->mouseUp (down.withNewPosition (from.translated (0.0f, 200.0f)));
        check (worst < 1.6f && mv->getScroll() > 300.0f, "the bar stays under the pointer while dragged (off by " + juce::String (worst, 2) + " px)");
        mv->setScroll (0.0f);
    }

    // the search, typed as in a real window
    {
        auto* field = childOf<juce::TextEditor> (*mv);
        auto typeKeys = [&] (const char* s) { for (; *s != 0; ++s) window.getPeer()->handleKeyPress ((int) *s, (juce::juce_wchar) *s); st::pumpMessages (0.03); };
        window.click (*field, { 30.0f, 8.0f });
        check (field->hasKeyboardFocus (true), "a click in the search gives it the keyboard");
        typeKeys ("track 12");
        int shown = 0;
        for (int i = 0; i < 24; ++i) shown += mv->isRowShown (i) ? 1 : 0;
        check (field->getText() == "track 12" && shown == 1 && mv->isRowShown (11), "typing finds the track");
        settle();
        shoot (*mv, "search");
        window.getPeer()->handleKeyPress (juce::KeyPress::escapeKey, 0);
        st::pumpMessages (0.03);
        check (field->isEmpty() && mv->isRowShown (0), "Esc clears it");
        typeKeys ("warm va");
        shown = 0;
        for (int i = 0; i < 24; ++i) shown += mv->isRowShown (i) ? 1 : 0;
        check (shown == 1 && mv->isRowShown (7), "a style finds the track it is on");
        settle();
        shoot (*mv, "search-style");
        mv->setSearch ("nothing like it");
        shoot (*mv, "search-none");
        mv->setSearch ({});
        settle();
    }

    // opening a card: it widens in its row, the others fold, the row stays about where it was
    const size_t third = 6 + 2, other = 6;     // (track 4 has instances 6..9)
    auto* card = mv->getModuleComponent (uid (third))->getParentComponent();
    auto* neighbour = mv->getModuleComponent (uid (other))->getParentComponent();
    const int before = card->getWidth(), y0 = window.getLocalPoint (card, juce::Point<int>()).y;
    window.click (*card, { 60.0f, 60.0f });
    check (mv->getOpenCard() == uid (third), "a click opens a card");
    int widest = before;
    bool steady = true;
    for (int i = 0; i < 30; ++i)
    {
        mv->tick (0.016);
        steady = steady && card->getWidth() >= widest;
        widest = juce::jmax (widest, card->getWidth());
        if (i == 9) shoot (*mv, "opening");
    }
    settle();
    const int y1 = window.getLocalPoint (card, juce::Point<int>()).y;
    check (steady && card->getWidth() > 600 && neighbour->getWidth() == 34 && card->getHeight() == 148 && y1 <= y0, "it widens steadily, the others fold to tabs");
    shoot (*mv, "open");
    {
        auto* view = dynamic_cast<OnTrack::View*> (mv->getModuleComponent (uid (third)));
        check (view != nullptr && view->getMode() == st::CardView::Mode::open && view->getKnob (0) != nullptr && view->getKnob (0)->isVisible(), "its knobs are there");
        // the handle, with the mouse
        const auto h = view->getHandlesNow()[0].area.getCentre();
        const float g0 = all[third]->plain ("gain");
        const auto down = st::testing::mouseEvent (*view, h);
        view->mouseDown (down);
        view->mouseDrag (down.withNewPosition (h.translated (0.0f, 10.0f)));
        view->mouseUp (down.withNewPosition (h.translated (0.0f, 10.0f)));
        check (near (all[third]->plain ("gain"), g0 - 10.0f, 0.05f), "a handle follows the pointer");
        all[third]->undoLastStep();
        check (near (all[third]->plain ("gain"), g0, 0.05f), "one undo takes the drag back");
        window.click (*view, view->headingArea().getTopLeft().translated (12.0f, 10.0f));
        check (view->menus == 1 && mv->getOpenCard() == uid (third), "the chip opens its menu, the card stays open");
    }
    window.click (*neighbour, { 10.0f, 80.0f });
    settle();
    check (mv->getOpenCard() == uid (other) && card->getWidth() == 34 && neighbour->getWidth() > 600, "a click on a tab opens that one instead");
    window.click (*mv, { 40.0f, 600.0f });
    settle();
    check (mv->getOpenCard() == 0 && card->getWidth() == before, "a click anywhere else closes it");
    mv->openCard (uid (third));
    settle();
    int closed = 0;
    mv->onClose = [&] { ++closed; };
    mv->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    settle();
    check (mv->getOpenCard() == 0 && closed == 0, "Esc closes the card first");
    mv->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    check (closed == 1, "then the multiview");

    // the power button works on a closed card (the first row's only one is wide)
    {
        auto* wide = mv->getModuleComponent (uid (0))->getParentComponent();
        all[0]->set ("strict", 0.0f);
        window.click (*wide, { (float) wide->getWidth() - 17.0f, 16.0f });
        check (all[0]->plain ("strict") > 9.0f && mv->getOpenCard() == 0, "the power button bypasses without opening");
        settle();
        shoot (*mv, "bypassed");
        window.click (*wide, { (float) wide->getWidth() - 17.0f, 16.0f });
        check (all[0]->plain ("strict") < 1.0f, "and turns it on again");
    }
    // small cards, a pin, no list, a small window
    mv->setSmallCards (true);
    settle();
    mv->setRowPinned (4, true);
    settle();
    check (mv->isRowPinned (0) && card->getHeight() == 56, "every card small, a pinned track on top");
    shoot (*mv, "small");
    mv->openCard (uid (0));
    settle();
    shoot (*mv, "small-open");
    mv->openCard (0, false);
    mv->setRowPinned (0, false);
    mv->setSmallCards (false);
    mv->setSize (640, 420);
    settle();
    mv->openCard (uid (third), false);
    settle();
    shoot (*mv, "narrow");
    // an instance that goes away while its card is open
    all.erase (all.begin() + (std::ptrdiff_t) third);
    st::pumpMessages (0.05);
    settle();
    check (mv->getOpenCard() == 0 && mv->getNumModules() == (int) all.size(), "a plug-in that is removed takes its open card along");
}

/** The blur against the plain sum, pixel by pixel. */
void testBlur()
{
    std::cout << "Blur" << std::endl;
    juce::Random random (5);
    for (auto [w, h, r, passes] : { std::array<int, 4> { 40, 23, 1, 2 }, { 7, 5, 4, 3 }, { 64, 3, 4, 1 }, { 1, 9, 2, 2 }, { 33, 30, 60, 1 } })
    {
        juce::Image image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        std::vector<int> plain ((size_t) (w * h * 4));
        {
            juce::Image::BitmapData d (image, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w * 4; ++x) d.getLinePointer (y)[x] = (juce::uint8) (plain[(size_t) (y * w * 4 + x)] = random.nextInt (256));
        }
        for (int pass = 0; pass < passes; ++pass)
            for (bool across : { true, false })
            {
                const auto from = plain;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        for (int c = 0; c < 4; ++c)
                        {
                            int sum = 0;
                            for (int k = -r; k <= r; ++k)
                            {
                                const int xx = across ? x + k : x, yy = across ? y : y + k;
                                if (xx >= 0 && xx < w && yy >= 0 && yy < h) sum += from[(size_t) ((yy * w + xx) * 4 + c)];
                            }
                            plain[(size_t) ((y * w + x) * 4 + c)] = sum / (2 * r + 1);
                        }
            }
        st::trails_detail::boxBlur (image, r, passes);
        const juce::Image::BitmapData d (image, juce::Image::BitmapData::readOnly);
        int wrong = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w * 4; ++x) wrong += d.getLinePointer (y)[x] != plain[(size_t) (y * w * 4 + x)] ? 1 : 0;
        check (wrong == 0, "blur of " + juce::String (w) + " x " + juce::String (h) + ", radius " + juce::String (r) + " (" + juce::String (wrong) + " wrong)");
    }
}

/** The most a colour value of two pictures differs inside `area` (pixels). */
int mostApart (const juce::Image& one, const juce::Image& two, juce::Rectangle<int> area)
{
    const juce::Image::BitmapData a (one, juce::Image::BitmapData::readOnly), b (two, juce::Image::BitmapData::readOnly);
    int most = 0;
    area = area.getIntersection (one.getBounds());
    for (int y = area.getY(); y < area.getBottom(); ++y)
        for (int x = area.getX(); x < area.getRight(); ++x)
            for (int c = 0; c < 4; ++c) most = juce::jmax (most, std::abs ((int) a.getPixelPointer (x, y)[c] - (int) b.getPixelPointer (x, y)[c]));
    return most;
}

/** `c` as a window with this many pixels per unit shows it; with a clip, only that part is painted. */
juce::Image shown (juce::Component& c, float scale, juce::Rectangle<int> clip = {})
{
    juce::Image image (juce::Image::ARGB, juce::roundToInt ((float) c.getWidth() * scale), juce::roundToInt ((float) c.getHeight() * scale), true);
    juce::Graphics g (image);
    g.addTransform (juce::AffineTransform::scale (scale));
    if (! clip.isEmpty()) g.reduceClipRegion (clip);
    c.paintEntireComponent (g, true);
    return image;
}

struct Stripes : juce::Component
{
    void paint (juce::Graphics& g) override
    {
        for (int i = 0; i < 40; ++i)
        {
            g.setColour (juce::Colour::fromHSV ((float) (i * 7 % 40) / 40.0f, 0.8f, 0.9f, 0.8f));
            g.fillRect ((float) i * 11.0f, (float) (i % 5) * 13.0f, 7.0f, 260.0f);
        }
    }
};

/** Glass repainted in part is the same glass, and so is glass with a kept backdrop. */
void testGlass()
{
    std::cout << "Glass" << std::endl;
    juce::Component window;
    window.setSize (420, 300);
    Stripes behind;
    window.addAndMakeVisible (behind);
    behind.setBounds (3, 5, 410, 290);
    int backdrops = 0;
    st::FrostPane pane (behind, [&] (juce::Graphics& g, juce::Rectangle<int> area)
    {
        ++backdrops;
        g.setGradientFill (juce::ColourGradient (juce::Colours::darkblue, 0.0f, 0.0f, juce::Colours::darkred, 400.0f, 290.0f, false));
        g.fillRect (area);
    });
    window.addAndMakeVisible (pane);
    for (const auto glass : { juce::Rectangle<int> (60, 70, 290, 150), { 61, 73, 203, 111 } })
    {
        pane.setGlassBounds (glass);
        for (const float scale : { 1.0f, 1.5f, 2.0f })
        {
            pane.setBackdropStandsStill (false);
            const auto whole = shown (window, scale);
            const auto what = " at scale " + juce::String (scale) + ", glass " + glass.toString();
            for (const bool still : { false, true })
            {
                pane.setBackdropStandsStill (still);
                backdrops = 0;
                const int all = mostApart (whole, shown (window, scale), whole.getBounds());
                check (all <= 1, juce::String (still ? "kept backdrop" : "the same twice") + what + ": " + juce::String (all) + " apart");
                for (const auto clip : { juce::Rectangle<int> (100, 100, 12, 12), { 55, 60, 60, 40 }, { 200, 150, 150, 90 }, { 90, 71, 1, 140 }, { 250, 80, 40, 30 } })
                {
                    const auto p = clip.toFloat() * scale;   // (the pixels that lie in it with all of their area)
                    const auto pixels = juce::Rectangle<float>::leftTopRightBottom (std::ceil (p.getX()), std::ceil (p.getY()), std::floor (p.getRight()), std::floor (p.getBottom())).toNearestInt();
                    const int part = mostApart (whole, shown (window, scale, clip), pixels);
                    check (part <= 3, "part " + clip.toString() + (still ? ", kept backdrop" : "") + what + ": " + juce::String (part) + " apart");
                }
                check (still ? backdrops == 1 : backdrops > 4, "backdrop painted " + juce::String (backdrops) + " times" + what);
            }
        }
    }
}

/** An image inside a path: the same as filling the path with it. */
void testImageInPath()
{
    std::cout << "Image in a path" << std::endl;
    Stripes stripes;
    stripes.setSize (120, 80);
    const auto image = shown (stripes, 1.0f);
    juce::Path path;
    path.addRoundedRectangle (30.0f, 20.0f, 160.0f, 110.0f, 18.0f);
    const auto placed = juce::AffineTransform::scale (2.0f).translated (0.0f, -10.0f);
    for (const float opacity : { 1.0f, 0.4f })
    {
        juce::Image a (juce::Image::ARGB, 240, 160, true), b (juce::Image::ARGB, 240, 160, true);
        {
            juce::Graphics g (a);
            st::paint::fillPathWithImage (g, path, image, placed, opacity);
            g.setColour (juce::Colours::white);
            g.fillRect (0, 0, 10, 10);   // nothing of it stays behind: not the clip, not the opacity
        }
        {
            juce::Graphics g (b);
            juce::FillType fill (image, placed);
            fill.setOpacity (opacity);
            g.setFillType (fill);
            g.fillPath (path);
            g.setColour (juce::Colours::white);
            g.fillRect (0, 0, 10, 10);
        }
        const int inside = mostApart (a, b, { 40, 30, 140, 90 }), corner = mostApart (a, b, { 0, 0, 20, 18 });
        check (inside <= 3 && corner == 0, "opacity " + juce::String (opacity) + ": " + juce::String (inside) + " apart inside, " + juce::String (corner) + " outside");
    }
}

/** A picture of what stands still looks like painting it, wherever it is; it is painted again exactly when its state changes. */
void testStillPicture()
{
    std::cout << "Still picture" << std::endl;
    struct Tile : juce::Component
    {
        int value = 0, painted = 0;
        bool keep = true, onGrid = false;
        st::StillPicture<int> still;
        void content (juce::Graphics& g)
        {
            ++painted;
            g.setColour (juce::Colours::orange.withAlpha (0.6f));
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (3.3f), 9.0f);
            g.setColour (juce::Colours::white);
            g.setFont (st::fonts::medium (13.0f));
            g.drawText ("Tile " + juce::String (value), getLocalBounds(), juce::Justification::centred);
        }
        void paint (juce::Graphics& g) override
        {
            onGrid = st::paint::onPixelGrid (g, *this, getLocalBounds().toFloat());
            if (keep) still.draw (g, *this, getLocalBounds(), value, [this] (juce::Graphics& p) { content (p); });
            else content (g);
        }
    };
    juce::Component window, inner;
    window.setSize (300, 200);
    window.addAndMakeVisible (inner);
    inner.setBounds (0, 0, 300, 200);
    Tile tile;
    inner.addAndMakeVisible (tile);
    for (const float zoom : { 1.0f, 0.75f, 1.3f })
        for (const float scale : { 1.0f, 1.5f, 2.0f })
            for (const auto place : { juce::Rectangle<int> (20, 20, 96, 60), { 33, 27, 91, 57 } })
            {
                inner.setTransform (juce::AffineTransform::scale (zoom));
                tile.setBounds (place);
                const auto what = " at zoom " + juce::String (zoom) + ", scale " + juce::String (scale) + ", " + place.toString();
                tile.keep = false;
                const auto plain = shown (window, scale);
                auto whole = [&] (int v) { const float p = (float) v * zoom * scale; return std::abs (p - std::round (p)) < 0.01f; };
                check (tile.onGrid == (whole (place.getX()) && whole (place.getY()) && whole (place.getRight()) && whole (place.getBottom())), "on whole pixels or not" + what);
                tile.keep = true;
                tile.painted = 0;
                std::array<int, 4> apart {};
                std::array<juce::Image, 4> seen;
                for (size_t i = 0; i < seen.size(); ++i) { seen[i] = shown (window, scale); apart[i] = mostApart (plain, seen[i], plain.getBounds()); }
                check (tile.painted == 2, "painted directly, then for the picture, then no more: " + juce::String (tile.painted) + what);
                const auto numbers = juce::String (apart[0]) + ", " + juce::String (apart[1]) + ", " + juce::String (apart[3]) + " apart" + what;
               #if JUCE_MAC
                check (apart[0] == 0 && apart[1] <= 6 && apart[1] == apart[3], "looks the same: " + numbers);
               #else
                // painted 1.5/256 of a pixel aside, so that the picture is the same: a letter may fall to the next step, a fraction of a pixel on
                check (st::testing::apartByAFraction (seen[0], plain) && st::testing::apartByAFraction (seen[3], plain), "looks the same but for a fraction of a pixel: " + numbers);
                check (mostApart (seen[0], seen[3], plain.getBounds()) <= 6 && mostApart (seen[1], seen[3], plain.getBounds()) == 0, "the picture is what was painted directly: " + numbers);
               #endif
                ++tile.value;
                tile.painted = 0;
                shown (window, scale);
                check (tile.painted == 1, "a change is painted at once" + what);
                tile.keep = false;
                const auto changed = shown (window, scale);
                tile.keep = true;
                const auto kept = shown (window, scale);
                const int after = mostApart (changed, kept, changed.getBounds());
               #if JUCE_MAC
                const bool right = after <= 6;
               #else
                const bool right = st::testing::apartByAFraction (kept, changed);
               #endif
                check (right, "the new picture is the new state: " + juce::String (after) + " apart" + what);
                tile.still.clear();
            }
}

/** The limit for kept pictures off the Mac: a letter or an edge a fraction of a pixel aside passes, what is out of date does not. */
void testPictureLimit()
{
    std::cout << "Limit for kept pictures" << std::endl;
    auto picture = [] (float dx, float dy, const char* text, bool line = true, juce::Colour lamp = juce::Colours::orange)
    {
        juce::Image image (juce::Image::ARGB, 160, 60, true, juce::SoftwareImageType());
        juce::Graphics g (image);
        g.fillAll (juce::Colour (0xff141318));
        g.addTransform (juce::AffineTransform::translation (dx, dy));
        g.setColour (lamp);
        g.fillEllipse (140.0f, 6.0f, 9.0f, 9.0f);
        g.setColour (juce::Colours::white);
        juce::Path letters;
        juce::GlyphArrangement a;
        a.addLineOfText (st::fonts::medium (22.0f), text, 12.0f, 32.0f);
        a.createPath (letters);
        g.fillPath (letters);
        if (line) g.fillRect (12.0f, 44.0f, 120.0f, 1.0f);
        return image;
    };
    const auto anew = picture (0.0f, 0.0f, "GR 0.0");
    auto passes = [&] (const juce::Image& kept) { return st::testing::apartByAFraction (kept, anew); };
    check (passes (picture (0.0f, 0.0f, "GR 0.0")), "the same picture");
    for (const auto& [dx, dy] : { std::pair (0.25f, 0.0f), std::pair (-0.25f, 0.0f), std::pair (0.0f, 0.25f), std::pair (0.004f, -0.004f) })
        check (passes (picture (dx, dy, "GR 0.0")), "a fraction of a pixel aside: " + juce::String (dx, 3) + ", " + juce::String (dy, 3));
    for (const auto& [dx, dy] : { std::pair (1.0f, 0.0f), std::pair (0.0f, 1.0f), std::pair (0.0f, -1.0f) })
        check (! passes (picture (dx, dy, "GR 0.0")), "a whole pixel aside: " + juce::String (dx, 3) + ", " + juce::String (dy, 3));
    check (! passes (picture (0.0f, 0.0f, "GR 0.1")), "another number");
    check (! passes (picture (0.0f, 0.0f, "GR 0.0", false)), "a line is missing");
    check (! passes (picture (0.0f, 0.0f, "GR 0.0", true, juce::Colours::orange.darker (0.15f))), "another colour");
    check (st::testing::apartByAFraction (picture (0.0f, 0.0f, "GR 0.0", false), anew, juce::Rectangle<int> (0, 40, 160, 10)), "a place that is not looked at");
}

/** A clock slower than the display fires as often as asked, with the whole time between two calls. */
void testClock()
{
    std::cout << "Frame clock" << std::endl;
    juce::Component c;
    int slow = 0, full = 0;
    double slowTime = 0.0, fullTime = 0.0;
    st::FrameClock a (c, [&] (double dt) { ++slow; slowTime += dt; }, 20.0);
    st::FrameClock b (c, [&] (double dt) { ++full; fullTime += dt; });
    st::pumpMessages (1.0);
    check (slow >= 12 && slow <= 21, "20 times a second: " + juce::String (slow));
    check (full > slow, "the clock without a rate is faster: " + juce::String (full));
    check (std::abs (slowTime - fullTime) < 0.15, "both saw the same time go by: " + juce::String (slowTime, 3) + " / " + juce::String (fullTime, 3));
}

} // namespace

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);     // a crash still shows how far it got
    juce::StringArray only;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (juce::String (argv[i]) == "--only") only.addTokens (argv[i + 1], ",", {});
        if (juce::String (argv[i]) == "--shots") gShots = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]).getFullPathName();
        if (juce::String (argv[i]) == "--seconds") gSeconds = juce::String (argv[i + 1]).getDoubleValue();
    }
    {
        juce::ScopedJuceInitialiser_GUI juceInit;
        const std::pair<const char*, void (*)()> parts[] = { { "header", testHeader }, { "save", testSaving }, { "arrival", testArrival }, { "restore", testRestoring }, { "undo", testUndo }, { "prompt", testPrompt },
                                                            { "typed", testTyped }, { "presets", testPresets }, { "eased", testEased }, { "multiview", testMultiView }, { "blur", testBlur }, { "clock", testClock },
                                                            { "glass", testGlass }, { "imageinpath", testImageInPath }, { "still", testStillPicture }, { "limit", testPictureLimit } };
        for (const auto& [name, test] : parts)
            if (only.isEmpty() || only.contains (name)) test();
    }
    std::printf ("\n%d checks, %d failures\n", gChecks, gFailures);
    std::_Exit (gFailures);     // (as in ModTests.cpp)
}
