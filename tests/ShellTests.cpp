// ST Shell tests of what every plug-in shares around its sound: saving, undo, factory presets, the header, prompts, typed values
// and eased values. Console app; exit code = number of failed checks.
//   StShellTests [--only part,part] [--seconds n] [--shots folder]      parts: header save arrival restore wait older learned told undo keys prompt typed presets eased gone multiview feel pointer lower
//   (seconds: how long the restore, the wait and the learned test go on, the first two twice)

#include <st_shell/st_shell.h>
#include <st_shell/testing/st_gestures.h>
#include <st_shell/testing/st_pictures.h>
#include <st_shell/testing/st_test_app.h>
#include <st_shell/testing/st_window.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#if JUCE_LINUX
 #include "X11Screen.h"
#endif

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

using st::testing::Window;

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
void removePreset (const juce::File& file)
{
    file.deleteFile();
    file.getParentDirectory().deleteFile();                             // (a folder only goes when it is empty)
    file.getParentDirectory().getParentDirectory().deleteFile();
}

juce::MemoryBlock changed (const juce::MemoryBlock& session, const std::function<void (juce::XmlElement&)>& change)
{
    const auto xml = juce::AudioProcessor::getXmlFromBinary (session.getData(), (int) session.getSize());
    change (*xml);
    juce::MemoryBlock data;
    juce::AudioProcessor::copyXmlToBinary (*xml, data);
    return data;
}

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
    bool isWaiting() const { return isSessionWaiting(); }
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
        p.setStateInformation (loud.getData(), (int) loud.getSize());
        p.presets.saveUserPreset ("Mine");
        const auto file = p.presets.getPresets()[(size_t) p.presets.getCurrentIndex()].file;
        juce::MemoryBlock project;
        p.getStateInformation (project);
        Rich again;
        give (again, project);
        st::pumpMessages (0.02);
        check (p.presets.getCurrentName() == "Mine" && p.getProgramName (0) == "Mine" && again.presets.getCurrentName() == "Mine" && ! again.presets.isModified(), "a preset saved under a new name: the window, the host and the project say so (" + p.getProgramName (0) + ", " + again.presets.getCurrentName() + ")");
        removePreset (file);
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
        Rich p;
        p.undoManager.beginNewTransaction();
        p.set ("gain", -12.0f);
        p.apvts.copyState();
        p.undoLastStep();
        give (p, dark);
        p.redoLastStep();
        check (near (p.plain ("gain"), 0.0f) && p.presets.getCurrentName() == "Dark", "nor does redo bring anything back");
        p.undoManager.beginNewTransaction();
        p.set ("gain", -12.0f);
        p.apvts.copyState();
        juce::Component window;
        window.setSize (900, 400);
        st::HeaderBar header (p);
        window.addAndMakeVisible (header);
        header.setBounds (0, 0, 900, 44);
        header.showUndoHistory();
        give (p, loud);
        header.getUndoHistory()->onJump (-1);
        check (near (p.plain ("gain"), 6.0f) && p.presets.getCurrentName() == "Loud", "nor does a click into the list of steps");
    }
    // the ways through the history that a user has: the gain was 0, then -12, and a session with 6 is on its way
    struct Keys : st::EditorBase
    {
        explicit Keys (Rich& r) : EditorBase (r, 900, 500) { relayout(); }
        void layout (juce::Rectangle<int>) override {}
    };
    for (const juce::String way : { "undo in the header", "redo in the header", "a click on a step", "Cmd-Z", "Cmd-Shift-Z", "Cmd-Y", "Cmd-z", "Cmd-y" })     // (small: as Linux names the keys)
        for (const bool waits : { true, false })
        {
            const bool forth = way.contains ("redo") || way.endsWith ("Shift-Z") || way.endsWithIgnoreCase ("y"), key = way.startsWith ("Cmd");
            Rich p;
            p.undoManager.beginNewTransaction();
            p.set ("gain", -12.0f);
            p.apvts.copyState();
            if (forth) p.undoLastStep();
            juce::Component window;
            window.setSize (900, 600);
            std::unique_ptr<st::HeaderBar> header;
            std::unique_ptr<Keys> editor;
            if (key) editor = std::make_unique<Keys> (p);
            else
            {
                header = std::make_unique<st::HeaderBar> (p);
                window.addAndMakeVisible (*header);
                header->setBounds (0, 0, 900, 44);
                if (way.contains ("click")) header->showUndoHistory();
            }
            if (waits) give (p, loud);
            bool done = false;
            if (key) done = editor->keyPressed (juce::KeyPress ((int) way.getLastCharacter(), juce::ModifierKeys (juce::ModifierKeys::commandModifier | (way.contains ("Shift") ? juce::ModifierKeys::shiftModifier : 0)), 0));
            else if (auto* list = header->getUndoHistory())
            {
                // the last row is where the history starts
                const juce::Point<float> at ((float) list->getWidth() * 0.5f, (float) (list->getHeight() - st::UndoHistoryList::margin) - 16.0f);
                const auto now = juce::Time::getCurrentTime();
                list->mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, list, list, now, at, now, 1, false));
                done = true;
            }
            else
                for (auto* c : header->getChildren())
                    if (auto* b = dynamic_cast<juce::Button*> (c); b != nullptr && ! done && (b->getTooltip().startsWithIgnoreCase (way.substring (0, 4)) || b->getName().startsWithIgnoreCase (way.substring (0, 4)))) { b->onClick(); done = true; }
            const float expected = waits ? 6.0f : forth ? -12.0f : 0.0f;
            check (done && near (p.plain ("gain"), expected), way + (waits ? " leaves a session that waits alone (" : " does its work without one (") + juce::String (p.plain ("gain")) + ")");
        }
    {
        // two in a row before the message thread hears of them, the second with one part only
        const auto without = [&loud] (const char* part) { return changed (loud, [part] (juce::XmlElement& root) { root.deleteAllChildElementsWithTagName (part); }); };
        Rich p, q;
        give (p, dark);
        elsewhere ([&] { p.set ("time", 1234.0f); });
        give (p, without ("STATE"));
        check (near (p.plain ("time"), 1234.0f, 0.01f), "a window alone after a session: what the host has changed since stays");
        st::pumpMessages (0.02);
        check (p.presets.getCurrentName() == "Dark" && near (p.plain ("time"), 1234.0f, 0.01f) && p.uiState["tab"] == "tab 1", "and so does the session's state");
        give (q, dark);
        give (q, without ("UI"));
        st::pumpMessages (0.02);
        check (q.presets.getCurrentName() == "Loud" && q.uiState["tab"] == "tab 2", "a state alone after a session leaves that one's window");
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
/** Calls something from the inside of a host's callback, at the first change it hears of (of one parameter, or of any). */
struct Inside : juce::AudioProcessorListener
{
    explicit Inside (juce::AudioProcessor& p) : proc (p) { proc.addListener (this); }
    ~Inside() override { proc.removeListener (this); }
    void audioProcessorParameterChanged (juce::AudioProcessor*, int i, float) override { if ((only < 0 || i == only) && armed.exchange (false)) then(); }
    // (JUCE tells the hosts of an AU only of these two together)
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override { if (d.nonParameterStateChanged && d.latencyChanged) ++told; }
    juce::AudioProcessor& proc;
    int only = -1;
    std::atomic<int> told { 0 };
    std::function<void()> then;
    std::atomic<bool> armed { false };
};

/** Counts what a host hears of changes that are in no parameter. */
struct Told : juce::AudioProcessorListener
{
    explicit Told (juce::AudioProcessor& p) : proc (p) { proc.addListener (this); }
    ~Told() override { proc.removeListener (this); }
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { if (then) std::exchange (then, {})(); }
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
    {
        if (! d.nonParameterStateChanged) return;
        ++times;
        names += d.programChanged;
        alone += ! d.latencyChanged;             // (JUCE keeps it from the hosts of an AU)
        if (answer) answer();
    }
    /** How often since the last time it was asked, once everything has come to rest. */
    int count() { st::pumpMessages (0.3); return std::exchange (times, 0); }
    juce::AudioProcessor& proc;
    std::function<void()> then, answer;
    int times = 0, names = 0, alone = 0;
};

bool waitFor (const std::atomic<bool>& done, int milliseconds = 3000)
{
    for (int i = 0; i < milliseconds && ! done; ++i) std::this_thread::sleep_for (std::chrono::milliseconds (1));
    return done;
}

/** Which of the sessions of Rich::session() or of the presets something saved is; -1 if it is half one and half another. */
int whichIsIt (const juce::XmlElement* xml)
{
    const auto* state = xml != nullptr ? xml->getChildByName ("STATE") : nullptr;
    if (state == nullptr) return -1;
    const auto name = state->getStringAttribute ("stPresetName");
    const auto is = [state] (const char* id, double v)
    {
        const auto* x = state->getChildByAttribute ("id", id);
        return x != nullptr && std::abs (x->getDoubleAttribute ("value") - v) < 0.01;
    };
    const int which = is ("gain", 6.0) && is ("freq", 1000.0) && is ("mix", 50.0) ? 1 : is ("gain", 0.0) && is ("freq", 200.0) && is ("mix", 80.0) ? 2 : -1;
    if (name != (which == 1 ? "Loud" : "Dark")) return -1;
    // a session has its parts and its route, a preset neither
    const auto* parts = state->getChildByName ("PARTS");
    const auto* routes = state->getChildByName ("MODULATION");
    const auto* route = routes != nullptr ? routes->getFirstChildElement() : nullptr;
    if ((parts != nullptr) != (route != nullptr)) return -1;
    if (parts != nullptr && parts->getFirstChildElement()->getStringAttribute ("name") != "part " + juce::String (which)) return -1;
    if (route != nullptr && std::abs (route->getDoubleAttribute ("depth") - 0.25 * which) > 0.001) return -1;
    return which;
}

/** A host may stop in a callback until a thread of its own is through, and that thread may save, or restore: nobody waits for the
    other for good, and nothing is saved by halves. */
void testWaiting()
{
    std::printf ("A host whose threads wait for each other\n");
    Rich source;
    const juce::MemoryBlock sessions[] = { {}, source.session (1), source.session (2) };
    const auto set = [&sessions] (Rich& p, int which) { p.setStateInformation (sessions[which].getData(), (int) sessions[which].getSize()); };
    const auto elsewhere = [] (auto&& what) { std::thread (what).join(); };

    // it saves on another thread, and waits for that, at the first value it hears of
    const auto savedInside = [&] (const juce::String& what, const std::function<void (Rich&)>& before, const std::function<void (Rich&)>& change)
    {
        Rich p;
        set (p, 1);
        st::pumpMessages (0.02);
        before (p);
        Inside host (p);
        std::thread other;
        std::atomic<bool> done { false };
        bool inTime = false;
        juce::String name;
        std::unique_ptr<juce::XmlElement> saved;
        host.then = [&]
        {
            other = std::thread ([&] { name = p.getProgramName (0); juce::ignoreUnused (p.copyUiState()); saved = p.saved(); done = true; });
            inTime = waitFor (done);
        };
        host.armed = true;
        change (p);
        const bool called = ! host.armed;
        if (other.joinable()) other.join();
        check (called && inTime, what + ": another thread can save meanwhile");
        const int which = whichIsIt (saved.get());
        check (which > 0 && name == (which == 1 ? "Loud" : "Dark"), what + ": it saves all of one state (" + name + ", " + juce::String (which) + ")");
    };
    const auto nothing = [] (Rich&) {};
    savedInside ("a preset", nothing, [] (Rich& p) { p.presets.loadPreset (2); });
    savedInside ("A/B", [&] (Rich& p) { p.ab.toggle(); set (p, 2); }, [] (Rich& p) { p.ab.toggle(); });
    savedInside ("a session on the message thread", nothing, [&] (Rich& p) { set (p, 2); });
    savedInside ("a session on a thread of the host", nothing, [&] (Rich& p) { elsewhere ([&] { set (p, 2); }); });
    for (const bool here : { false, true })
        for (const juce::String what : { "undo", "redo", "a click into the list of steps" })
        {
            Rich p;
            const auto look = [&] (const std::unique_ptr<juce::XmlElement>& xml)
            {
                const auto* s = xml->getChildByName ("STATE");
                const auto v = [s] (const char* id) { return juce::String (s->getChildByAttribute ("id", id)->getDoubleAttribute ("value"), 0); };
                return v ("time") + " " + v ("ratio") + " " + v ("mix") + (s->getChildByName ("WIRES") != nullptr ? " wired" : "");
            };
            p.settle();
            p.undoManager.beginNewTransaction();
            p.set ("time", 700.0f);
            p.set ("ratio", 30.0f);
            p.set ("mix", 20.0f);
            p.apvts.copyState();
            p.apvts.state.appendChild (juce::ValueTree ("WIRES"), &p.undoManager);
            if (what == "redo") p.undoLastStep();
            const auto before = look (p.saved());
            Inside host (p);
            juce::String within, name;
            host.then = [&] { within = look (here ? p.saved() : p.savedElsewhere()); name = p.getProgramName (0); };
            host.armed = true;
            if (what == "undo") p.undoLastStep(); else if (what == "redo") p.redoLastStep(); else p.jumpInHistory (-1);
            const auto after = look (p.saved());
            check (within == before && after != before && name == p.presets.getCurrentName(), "saved in the middle of " + what + " on " + (here ? "the message thread" : "another thread") + ", it is what was there before (" + before + "; " + within + "; " + after + ")");
            check (what == "redo" ? p.undoManager.canUndo() && ! p.undoManager.canRedo() : p.undoManager.canRedo() && ! p.undoManager.canUndo(), "and the history is what it should be");
            check (host.told == 1, "the host is told that there is a newer one (" + juce::String (host.told.load()) + " times)");
            st::pumpMessages (0.2);
            check (host.told == 1, "and only once (" + juce::String (host.told.load()) + ")");
        }
    {
        // what the host has moved just before a step isn't in the trees yet: it is saved all the same, and doesn't end the history
        Rich p;
        p.settle();
        p.undoManager.beginNewTransaction();
        p.set ("time", 700.0f);
        p.apvts.copyState();
        p.undoLastStep();
        elsewhere ([&] { p.set ("mix", 33.0f); });
        Inside host (p);
        double within = 0.0;
        host.then = [&] { within = p.saved()->getChildByName ("STATE")->getChildByAttribute ("id", "mix")->getDoubleAttribute ("value"); };
        host.armed = true;
        p.redoLastStep();
        check (near ((float) within, 33.0f) && near (p.plain ("mix"), 33.0f) && near (p.plain ("time"), 700.0f), "automation just before redo is saved and stays, and redo works (" + juce::String (within) + ", " + juce::String (p.plain ("time")) + ")");
    }

    // it restores on another thread, and waits there for the message thread, which does what it likes; what comes later counts
    const auto meanwhile = [&] (const juce::String& what, const std::function<void (Rich&)>& does, int stays = 2, const std::function<void (Rich&)>& after = {})
    {
        Rich p;
        set (p, 1);
        st::pumpMessages (0.02);
        p.undoManager.beginNewTransaction();
        p.set ("time", 700.0f);
        p.apvts.copyState();
        Inside host (p);
        std::atomic<bool> reached { false }, go { false };
        bool inTime = false;
        host.then = [&] { reached = true; inTime = waitFor (go); };
        host.armed = true;
        std::thread other ([&] { set (p, 2); });
        const bool called = waitFor (reached);
        does (p);
        go = true;
        other.join();
        st::pumpMessages (0.05);
        check (called && inTime, what + " while a session is being restored: the message thread gets on");
        const int which = whichIsIt (p.saved().get());
        check (which == stays && p.presets.getCurrentName() == (stays == 2 ? "Dark" : "Loud") && near (p.plain ("mix"), stays == 2 ? 80.0f : 50.0f) && near (p.plain ("time"), 100.0f)
               && ! p.undoManager.canUndo() && ! p.presets.isModified(), what + ": in the end it is " + (stays == 2 ? "that session" : "what came later") + " (" + juce::String (which) + ")");
        if (after) after (p);
    };
    meanwhile ("undo", [] (Rich& p) { p.undoLastStep(); });
    meanwhile ("a preset", [] (Rich& p) { p.presets.loadPreset (1); }, 1, [] (Rich& p) { check (near (p.routeDepth(), 0.0f), "the sound has its routes, too (" + juce::String (p.routeDepth()) + ")"); });
    meanwhile ("another session on the message thread", [&] (Rich& p) { set (p, 1); }, 1, [] (Rich& p) { check (near (p.routeDepth(), 0.25f), "and its routes (" + juce::String (p.routeDepth()) + ")"); });
    meanwhile ("the window's size", [] (Rich& p) { p.takeSession(); juce::ignoreUnused (p.getUiScale()); });
    {
        std::unique_ptr<juce::XmlElement> saved;
        meanwhile ("saving", [&] (Rich& p) { saved = p.saved(); });
        check (whichIsIt (saved.get()) == 2, "and what is saved then is the session, too (" + juce::String (whichIsIt (saved.get())) + ")");
        meanwhile ("A/B", [&] (Rich& p) { p.ab.copyActiveToOther(); p.ab.toggle(); p.ab.toggle(); }, 2, [] (Rich& p)
        {
            p.ab.toggle();
            check (whichIsIt (p.saved().get()) == 2, "and so is the other one of A/B (" + juce::String (whichIsIt (p.saved().get())) + ")");
        });
        juce::File file;
        meanwhile ("saving a preset", [&] (Rich& p) { p.presets.saveUserPreset ("Dark"); file = p.presets.getPresets()[(size_t) p.presets.getCurrentIndex()].file; });
        const auto preset = juce::XmlDocument::parse (file);
        check (whichIsIt (preset.get()) == 2, "and the preset is all of the session (" + juce::String (whichIsIt (preset.get())) + ")");
        removePreset (file);
    }

    // the rules one by one, while a thread of the host's is held up at the first value of a session
    const auto held = [&] (Rich& p, const juce::MemoryBlock& session, const std::function<void()>& does)
    {
        Inside host (p);
        std::atomic<bool> reached { false }, go { false };
        host.then = [&] { reached = true; waitFor (go, 20000); };
        host.armed = true;
        std::thread other ([&] { p.setStateInformation (session.getData(), (int) session.getSize()); });
        check (waitFor (reached), "(held up)");
        does();
        go = true;
        other.join();
        for (int i = 0; i < 100 && p.isWaiting(); ++i) st::pumpMessages (0.02);
        st::pumpMessages (0.02);
    };
    const auto opened = [&]
    {
        auto p = std::make_unique<Rich>();
        set (*p, 1);
        st::pumpMessages (0.02);
        return p;
    };
    // a preset that leaves a parameter alone: that is what the session says, or its default, not the last project's
    const auto mixless = [&] (bool named)
    {
        return changed (sessions[2], [named] (juce::XmlElement& root)
        {
            auto* s = root.getChildByName ("STATE");
            auto* mix = s->getChildByAttribute ("id", "mix");
            if (named) mix->removeAttribute ("value"); else s->removeChildElement (mix, true);
        });
    };
    const std::pair<juce::MemoryBlock, float> kept[] { { sessions[2], 80.0f }, { mixless (false), 50.0f }, { mixless (true), 50.0f } };
    for (const auto& one : kept)
    {
        const float expected = one.second;
        const auto p = opened();
        p->set ("mix", 10.0f);
        p->apvts.copyState();
        p->presets.keepParameters = { "mix" };
        held (*p, one.first, [&p] { p->presets.loadPreset (1); });
        check (near (p->plain ("mix"), expected) && near (p->plain ("gain"), 6.0f) && p->presets.getCurrentName() == "Loud" && p->uiState["tab"] == "tab 2",
               "a preset that waits leaves the session its window and its " + juce::String (expected) + " (" + juce::String (p->plain ("mix")) + ")");
    }
    // who can't have the turn says so, and sets nothing
    for (const bool jump : { false, true })
    {
        const auto p = opened();
        p->undoManager.beginNewTransaction();
        p->set ("time", 700.0f);
        p->apvts.copyState();
        float then = 0.0f;
        bool taken = true, replaced = true;
        held (*p, sessions[2], [&]
        {
            if (jump) p->jumpInHistory (-1); else p->undoLastStep();
            then = p->plain ("time");
            taken = p->takeSession();
            if (jump) replaced = st::ProcessorBase::replaceStateOf (p->apvts, p->apvts.copyState());
        });
        check (near (then, 700.0f) && ! taken && replaced == ! jump, juce::String (jump ? "a click into the list of steps" : "undo") + " leaves everything alone (" + juce::String (then) + ")");
    }
    // what the host moves while it is held up stays, also when the session gets another name meanwhile
    {
        Rich p;
        p.set ("gain", -6.0f);
        p.set ("mix", 10.0f);
        Inside host (p);
        host.only = p.param ("mix").getParameterIndex();
        std::atomic<bool> reached { false }, go { false };
        host.then = [&] { reached = true; waitFor (go, 20000); };
        host.armed = true;
        std::thread other ([&] { set (p, 2); });
        const bool called = waitFor (reached);
        const float given = p.plain ("gain");
        elsewhere ([&] { p.set ("gain", -20.0f); });
        p.presets.saveUserPreset ("Mine");
        const auto file = p.presets.getPresets()[(size_t) p.presets.getCurrentIndex()].file;
        go = true;
        other.join();
        const float then = p.plain ("gain");
        for (int i = 0; i < 100 && p.isWaiting(); ++i) st::pumpMessages (0.02);
        st::pumpMessages (0.02);
        check (called && near (given, 0.0f) && near (then, -20.0f) && near (p.plain ("gain"), -20.0f) && p.presets.getCurrentName() == "Mine",
               "automation in the middle of a restore stays when a preset is saved (" + juce::String (then) + ", " + p.presets.getCurrentName() + ")");
        removePreset (file);
    }
    // a preset is saved under a new name: that one stays, whatever is still waiting
    for (const bool preset : { false, true })
    {
        const auto p = opened();
        Told host (*p);
        juce::File file;
        held (*p, sessions[2], [&]
        {
            if (preset) p->presets.loadPreset (1);
            p->presets.saveUserPreset ("Mine");
            file = p->presets.getPresets()[(size_t) p->presets.getCurrentIndex()].file;
        });
        const auto name = p->saved()->getChildByName ("STATE")->getStringAttribute ("stPresetName");
        check (p->presets.getCurrentName() == "Mine" && p->getProgramName (0) == "Mine" && name == "Mine" && ! p->presets.isModified() && near (p->plain ("mix"), preset ? 50.0f : 80.0f)
               && p->uiState["tab"] == "tab 2" && p->presets.getPresets()[(size_t) p->presets.getCurrentIndex()].file == file, "saved as Mine while " + juce::String (preset ? "a preset" : "the session") + " waits: that is its name (" + p->presets.getCurrentName() + ")");
        removePreset (file);
        const int times = host.count();
        check (times == 1, "the host is told of it once (" + juce::String (times) + ")");
        // but it isn't that of a session that has come since
        const auto arrived = st::ProcessorBase::getArrivals (p->apvts);
        elsewhere ([&] { set (*p, 2); });
        st::ProcessorBase::setPropertiesOf (p->apvts, { { "stPresetName", "Mine" } }, arrived);
        check (p->getProgramName (0) == "Dark", "one that has come since keeps its own");
    }

    // it restores on another thread from the inside of what the message thread is doing, waits for that, and saves right there
    const auto restoredInside = [&] (const juce::String& what, const std::function<void (Rich&)>& change)
    {
        Rich p;
        set (p, 1);
        st::pumpMessages (0.02);
        p.undoManager.beginNewTransaction();
        p.set ("time", 700.0f);
        p.apvts.copyState();
        Inside host (p);
        std::thread other;
        std::atomic<bool> done { false };
        bool inTime = false;
        std::unique_ptr<juce::XmlElement> saved;
        host.then = [&]
        {
            other = std::thread ([&] { set (p, 2); done = true; });
            inTime = waitFor (done);
            saved = p.saved();
        };
        host.armed = true;
        change (p);
        const bool called = ! host.armed;
        check (near (p.plain ("mix"), 80.0f) && near (p.plain ("time"), 100.0f) && near (p.routeDepth(), 0.5f), "a session restored in the middle of " + what + ": the sound has it when that is through");
        if (other.joinable()) other.join();
        check (called && inTime, "both get on");
        const auto after = p.saved();
        check (whichIsIt (saved.get()) == 2 && whichIsIt (after.get()) == 2, "what is saved right there and after it is that session (" + juce::String (whichIsIt (saved.get())) + ", " + juce::String (whichIsIt (after.get())) + ")");
        st::pumpMessages (0.05);
        check (whichIsIt (p.saved().get()) == 2 && p.presets.getCurrentName() == "Dark" && near (p.plain ("time"), 100.0f) && ! p.undoManager.canUndo() && ! p.undoManager.canRedo(), "and so is what stays");
    };
    restoredInside ("a preset", [] (Rich& p) { p.presets.loadPreset (1); });
    restoredInside ("undo", [] (Rich& p) { p.undoLastStep(); });
    restoredInside ("a click into the list of steps", [] (Rich& p) { p.jumpInHistory (-1); });
    restoredInside ("another session", [&] (Rich& p) { set (p, 1); });

    // one that restores in answer to every value it hears of, those of its own session as well: that has no end, but the window goes on
    for (const int way : { 0, 1, 2, 3 })
    {
        const juce::String what = way == 0 ? "a preset" : way == 1 ? "undo" : way == 2 ? "a session" : "a session on a thread of the host";
        Rich p;
        set (p, 1);
        st::pumpMessages (0.05);
        p.undoManager.beginNewTransaction();
        p.set ("time", 700.0f);
        p.apvts.copyState();
        int restored = 0;
        bool inside = false;
        Inside host (p);
        host.then = [&]
        {
            if (! std::exchange (inside, true) && restored < 2000) { set (p, 1 + ++restored % 2); inside = false; }
            host.armed = true;
        };
        host.armed = true;
        if (way == 0) p.presets.loadPreset (2);
        if (way == 1) p.undoLastStep();
        if (way == 2) set (p, 2);
        if (way == 3) elsewhere ([&] { set (p, 2); });
        const int then = restored;
        check (then > 0 && then < 100, what + " with a host that answers every value with a session: it ends after " + juce::String (then));
        check (whichIsIt (p.saved().get()) == 1 + then % 2, "what is saved is the last one it gave");
        p.presets.loadPreset (1);
        check (restored < then + 100, "a preset opened then ends, too (" + juce::String (restored) + ")");
        host.armed = false;
        host.then = [] {};
        for (int i = 0; i < 2; ++i, st::pumpMessages (0.1))
            check (whichIsIt (p.saved().get()) == 1 && ! st::ProcessorBase::copyStateOf (p.apvts).getChildWithName ("PARTS").isValid(), i == 0 ? "the preset came last: that is saved" : "and stays");
        check (near (p.plain ("mix"), 50.0f) && near (p.routeDepth(), 0.0f) && p.presets.getCurrentName() == "Loud" && ! p.isWaiting(), "the sound and the trees have it");
    }

    // one that takes longer than anybody waits for its turn: who comes later doesn't set anything meanwhile, and counts all the same
    for (const int last : { 0, 1, 2 })
    {
        const juce::String what = last == 0 ? "two sessions at once" : last == 1 ? "two sessions at once, then a preset" : "two sessions at once, then a third";
        Rich p;
        Inside host (p);
        std::atomic<bool> reached { false }, go { false };
        host.then = [&] { reached = true; waitFor (go); };
        host.armed = true;
        std::thread one ([&] { set (p, 1); });
        const bool called = waitFor (reached);
        const float before = p.plain ("mix");
        elsewhere ([&] { set (p, 2); });
        check (called && near (p.plain ("mix"), before) && whichIsIt (p.saved().get()) == 2, what + ": the later one waits, and is what is saved");
        go = true;
        one.join();
        check (near (p.plain ("mix"), 80.0f) && near (p.routeDepth(), 0.5f), "when the first one is through, the sound has it");
        if (last == 1) p.presets.loadPreset (1);
        if (last == 2) elsewhere ([&] { set (p, 1); });
        for (int i = 0; i < 2; ++i, st::pumpMessages (0.1))
            check (whichIsIt (p.saved().get()) == (last == 0 ? 2 : 1) && near (p.plain ("mix"), last == 0 ? 80.0f : 50.0f) && near (p.routeDepth(), last == 0 ? 0.5f : last == 1 ? 0.0f : 0.25f), i == 0 ? "the last one counts" : "and stays");
    }

    // a host that does it from the inside of its own callback, on the same thread
    for (const bool here : { false, true })
        for (const bool preset : { false, true })
        {
            if (preset && ! here) continue;
            const juce::String what = juce::String (preset ? "a preset" : "a session") + " from the inside of another one, on " + (here ? "the message thread" : "a thread of the host");
            Rich p;
            Inside host (p);
            host.then = [&] { if (preset) p.presets.loadPreset (2); else set (p, 2); };
            host.armed = true;
            const auto outer = [&] { if (preset) p.presets.loadPreset (1); else set (p, 1); };
            if (here) outer(); else elsewhere (outer);
            check (near (p.plain ("mix"), 80.0f) && near (p.plain ("gain"), 0.0f) && near (p.routeDepth(), preset ? 0.0f : 0.5f), what + ": the sound has the inner one at once");
            st::pumpMessages (0.05);
            check (whichIsIt (p.saved().get()) == 2 && p.presets.getCurrentName() == "Dark" && ! p.presets.isModified(), "and it stays");
            p.set ("gain", -33.0f);
            const auto its = [] (std::unique_ptr<juce::XmlElement> xml) { return (float) xml->getChildByName ("STATE")->getChildByAttribute ("id", "gain")->getDoubleAttribute ("value"); };
            check (near (its (p.saved()), -33.0f), "what is changed after it is in the state (" + juce::String (its (p.saved())) + ")");
        }

    // a host that lets messages through while it is called, where a session arrives at that very moment
    {
        Rich p;
        elsewhere ([&] { set (p, 1); });
        p.set ("mix", 10.0f);
        set (p, 1);
        p.set ("mix", 10.0f);
        Inside host (p);
        host.then = [&] { elsewhere ([&] { set (p, 2); }); st::pumpMessages (0.12); };
        host.armed = true;
        const int before = p.restored;
        p.presets.loadPreset (1);
        check (! host.armed, "messages let through in the middle of a preset");
        for (int i = 0; i < 40 && p.presets.getCurrentName() != "Dark"; ++i) st::pumpMessages (0.02);
        st::pumpMessages (0.1);
        check (! p.isWaiting() && whichIsIt (p.saved().get()) == 2 && p.presets.getCurrentName() == "Dark" && near (p.routeDepth(), 0.5f), "a session that comes then isn't forgotten (" + p.presets.getCurrentName() + ")");
        check (p.restored > before && ! p.presets.isModified(), "and the plug-in hears of it");
    }

    // what a session doesn't say is the default, from the first moment on
    {
        Rich p;
        p.set ("time", 700.0f);
        const auto old = changed (sessions[2], [] (juce::XmlElement& root) { auto* s = root.getChildByName ("STATE"); s->removeChildElement (s->getChildByAttribute ("id", "time"), true); });
        const auto timeIn = [] (std::unique_ptr<juce::XmlElement> xml) { return (float) xml->getChildByName ("STATE")->getChildByAttribute ("id", "time")->getDoubleAttribute ("value"); };
        const auto format = [] (std::unique_ptr<juce::XmlElement> xml) { return xml->getChildByName ("STATE")->toString(); };
        elsewhere ([&] { p.setStateInformation (old.getData(), (int) old.getSize()); });
        const float heard = p.plain ("time"), saved = timeIn (p.savedElsewhere());
        st::pumpMessages (0.02);
        check (near (heard, 100.0f) && near (saved, 100.0f) && near (p.plain ("time"), 100.0f), "a value a session doesn't have isn't the last project's (" + juce::String (heard) + ", " + juce::String (saved) + ")");
        Rich q;
        q.apvts.replaceState (juce::ValueTree::fromXml (*juce::AudioProcessor::getXmlFromBinary (old.getData(), (int) old.getSize())->getChildByName ("STATE")));
        p.setStateInformation (old.getData(), (int) old.getSize());
        check (format (p.saved()) == format (q.saved()), "and a session is saved again as JUCE does it");
        elsewhere ([&] { p.setStateInformation (old.getData(), (int) old.getSize()); p.set ("time", 300.0f); });
        st::pumpMessages (0.02);
        check (near (p.plain ("time"), 300.0f) && near (timeIn (p.saved()), 300.0f), "what the host sets it to right after that stays (" + juce::String (p.plain ("time")) + ")");
        // (where it is at its default already, JUCE leaves the value out)
        Rich fresh;
        fresh.setStateInformation (old.getData(), (int) old.getSize());
        fresh.presets.saveUserPreset ("Dark");
        const int index = fresh.presets.getCurrentIndex();
        const auto file = fresh.presets.getPresets()[(size_t) index].file;
        const auto written = juce::XmlDocument::parse (file);
        const bool isBare = ! written->getChildByName ("STATE")->getChildByAttribute ("id", "time")->hasAttribute ("value");
        fresh.set ("time", 700.0f);
        fresh.presets.loadPreset (index);
        check (isBare && near (fresh.plain ("time"), 100.0f) && near (fresh.plain ("mix"), 80.0f) && ! fresh.presets.isModified(), "nor is it the lowest one in a preset that is saved then (" + juce::String (fresh.plain ("time")) + ")");
        removePreset (file);
    }

    // the same without anybody waiting, as often as there is time for: what is saved at any moment is one state, all of it
    for (const bool restoring : { false, true })
    {
        Rich p;
        set (p, 1);
        st::pumpMessages (0.02);
        std::atomic<bool> stop { false };
        std::atomic<int> saves { 0 }, halves { 0 }, changes { 0 };
        const auto save = [&] { while (! stop) { if (whichIsIt (p.saved().get()) < 0) ++halves; ++saves; } };
        std::thread one (save), two (save), host ([&]
        {
            for (int i = 0; restoring && ! stop; ++i)
            {
                set (p, 1 + i % 2);
                if (whichIsIt (p.saved().get()) < 0) ++halves;
                ++changes;
                std::this_thread::sleep_for (std::chrono::microseconds (300));
            }
        });
        const auto end = juce::Time::getMillisecondCounterHiRes() + 1000.0 * gSeconds;
        const auto goesOn = [&] { const auto now = juce::Time::getMillisecondCounterHiRes(); return now < end || ((changes <= 20 || saves <= 20) && now < end + 60000.0); };       // (however slow the machine)
        for (int i = 0; goesOn(); ++i, ++changes)
        {
            switch (i % 4)
            {
                case 0: p.presets.loadPreset (1 + i / 4 % 2); break;
                case 1: p.ab.toggle(); break;
                case 2: set (p, 1 + i / 8 % 2); break;
                case 3: if (whichIsIt (p.saved().get()) < 0) ++halves; break;
                default: break;
            }
            st::pumpMessages (0.0002);
        }
        stop = true;
        for (auto* t : { &one, &two, &host }) t->join();
        check (saves > 20 && changes > 20 && halves == 0, juce::String (saves.load()) + " saves during " + juce::String (changes.load()) + " presets, A/B and sessions"
               + (restoring ? ", some restored on another thread: " : ": ") + juce::String (halves.load()) + " halves");
    }
}

/** What an older version saved is put right before anything hears of it. */
void testPreparing()
{
    std::printf ("States from an older version\n");
    struct Newer : Rich
    {
        /** The gain counted twice as much once: what has no mark is from then. */
        void prepareState (juce::ValueTree& state, const juce::ValueTree& saved, Origin from) const override
        {
            origins.add (from == Origin::session ? "session" : from == Origin::userPreset ? "user" : "factory");
            const bool old = from != Origin::factoryPreset && ! saved.getChildWithName ("HALF").isValid();
            auto gain = state.getChildWithProperty ("id", "gain");
            if (old && gain.isValid()) gain.setProperty ("value", 0.5f * (float) gain["value"], nullptr);
            if (! state.getChildWithName ("HALF").isValid()) state.appendChild (juce::ValueTree ("HALF"), nullptr);
        }
        mutable juce::StringArray origins;
    };
    const auto isRight = [] (const juce::XmlElement* xml, double gain)
    {
        const auto* state = xml != nullptr ? xml->getChildByName ("STATE") : nullptr;
        return state != nullptr && state->getChildByName ("HALF") != nullptr && std::abs (state->getChildByAttribute ("id", "gain")->getDoubleAttribute ("value") - gain) < 0.01;
    };
    Rich source;
    const auto old = source.session (1);
    for (const bool here : { true, false })
    {
        Newer p;
        juce::StringArray values;
        Inside host (p);
        const auto restore = [&] { p.setStateInformation (old.getData(), (int) old.getSize()); };
        std::unique_ptr<juce::XmlElement> saved;
        std::atomic<bool> done { false };
        std::thread other;
        host.then = [&]
        {
            values.add (juce::String (p.plain ("gain"), 2));
            other = std::thread ([&] { saved = p.saved(); done = true; });
            waitFor (done);
        };
        host.armed = true;
        if (here) restore(); else std::thread (restore).join();
        if (other.joinable()) other.join();
        const juce::String where = here ? "a session" : "a session on another thread";
        check (values.joinIntoString (" ") == "3.00" && isRight (saved.get(), 3.0), where + ": the sound and a host that saves just then get it put right (" + values.joinIntoString (" ") + ")");
        st::pumpMessages (0.02);
        check (near (p.plain ("gain"), 3.0f) && isRight (p.saved().get(), 3.0) && p.origins.joinIntoString (" ") == "session", where + ": so do the trees, and once (" + p.origins.joinIntoString (" ") + ")");
    }
    {
        source.presets.loadPreset (1);
        source.presets.saveUserPreset ("Older");
        const auto file = source.presets.getPresets()[(size_t) source.presets.getCurrentIndex()].file;
        Newer p;
        p.presets.loadPreset (1);
        check (near (p.plain ("gain"), 6.0f) && isRight (p.saved().get(), 6.0) && p.origins.joinIntoString (" ") == "factory", "a factory preset can be marked, and is known as one");
        p.origins.clear();
        int index = -1;
        for (int i = 0; i < (int) p.presets.getPresets().size(); ++i) if (p.presets.getPresets()[(size_t) i].name == "Older") index = i;
        p.presets.loadPreset (index);
        check (near (p.plain ("gain"), 3.0f) && isRight (p.saved().get(), 3.0) && p.origins.joinIntoString (" ") == "user" && ! p.presets.isModified(), "one of the user's is put right, and isn't a changed one");
        p.presets.loadPresetFile (file);
        check (near (p.plain ("gain"), 3.0f), "nor is one that is opened as a file");
        removePreset (file);
    }
}

/** Puts something right in the state after each restore, as some plug-ins do. */
struct Fixing : Rich
{
    void stateRestored() override { Rich::stateRestored(); apvts.state.setProperty ("restores", restored.load(), nullptr); }
};

/** A host asks to save the project only if it hears of a change: once of each that is in no parameter, never of its own restore. */
void testTold()
{
    std::printf ("What the host is told\n");
    Rich source;
    const juce::MemoryBlock sessions[] = { {}, source.session (1), source.session (2) };
    const auto set = [&sessions] (Rich& p, int which) { p.setStateInformation (sessions[which].getData(), (int) sessions[which].getSize()); };
    const auto elsewhere = [] (auto&& what) { std::thread (what).join(); };
    const auto times = [] (int n) { return " (" + juce::String (n) + " times)"; };
    const auto wires = [] (int n) { return [n] (juce::ValueTree& s) { s.appendChild (juce::ValueTree ("WIRES", { { "count", n } }), nullptr); }; };
    {
        Rich p;
        p.presets.addFactoryPreset ("Wired 4", "Test", { { "gain", -3.0f } }, wires (4));
        Told host (p);
        const auto once = [&] (const juce::String& what, int names = 0)
        {
            const int n = host.count(), named = std::exchange (host.names, 0);
            check (n == 1 && named == names && host.alone == 0, what + ": told once" + times (n) + (named != names ? ", of a name " + juce::String (named) : juce::String()));
        };
        const auto never = [&] (const juce::String& what) { const int n = host.count(); host.names = 0; check (n == 0, what + ": not told" + times (n)); };
        never ("a new instance");
        p.presets.loadPreset (3);
        host.count();
        host.names = 0;
        p.presets.loadPreset (4);
        once ("a preset with the same values and another chain", 1);
        p.presets.loadPreset (4);
        never ("the same one again");
        p.presets.saveUserPreset ("Mine");
        const auto file = p.presets.getPresets()[(size_t) p.presets.getCurrentIndex()].file;
        once ("saved under a new name", 1);
        p.undoManager.beginNewTransaction();
        p.apvts.state.getChildWithName ("WIRES").setProperty ("count", 9, &p.undoManager);
        once ("an edit in a tree of its own");
        p.undoLastStep();
        once ("undo of that");
        p.redoLastStep();
        once ("redo");
        p.jumpInHistory (-1);
        once ("a click into the list of steps");
        int pauses = 0;                          // (on a busy machine it comes to rest in between)
        double last = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 30; ++i)
        {
            p.matrix.addRouting (Rich::macro, "freq", 0.01f * (float) i);
            st::pumpMessages (0.01);
            const double now = juce::Time::getMillisecondCounterHiRes();
            pauses += std::exchange (last, now) < now - 60.0;
        }
        const int dragged = host.count();
        check (dragged >= 1 && dragged <= 1 + pauses, "a modulation route that is being dragged: told once" + times (dragged) + (pauses > 0 ? ", with " + juce::String (pauses) + " pauses" : juce::String()));
        p.undoManager.beginNewTransaction();
        p.set ("gain", 1.0f);
        p.apvts.copyState();
        p.undoLastStep();
        never ("values, which it hears of anyway");
        p.uiState.setProperty ("tab", "another", nullptr);
        never ("what only the window shows");
        p.ab.toggle();
        p.apvts.state.removeChild (p.apvts.state.getChildWithName ("WIRES"), nullptr);
        host.count();
        p.ab.toggle();
        once ("A/B");
        // what the plug-in writes by itself
        const auto write = [&p] (int n) { st::ProcessorBase::changeQuietly (p.apvts, [&] { p.apvts.state.setProperty ("inside", n, nullptr); }); };
        write (1);
        never ("what a plug-in writes by itself");
        p.apvts.state.setProperty ("own", 1, nullptr);
        write (2);
        once ("an edit just before that");
        // the host saves right there, and saves what is new
        juce::String saved;
        host.answer = [&] { saved = p.saved()->getChildByName ("STATE")->getStringAttribute ("own"); };
        p.apvts.state.setProperty ("own", 2, nullptr);
        once ("a host that saves when it is told");
        check (saved == "2", "it saves what it was told of (" + saved + ")");
        host.answer = {};
        removePreset (file);
    }
    // the host's own restores
    for (const bool here : { true, false })
    {
        const juce::String where = here ? " on the message thread" : " on a thread of its own";
        Fixing p;
        Told host (p);
        const auto restore = [&] (int which) { if (here) set (p, which); else elsewhere ([&] { set (p, which); }); };
        const auto never = [&] (const juce::String& what, int which) { const int n = host.count(); check (n == 0 && whichIsIt (p.saved().get()) == which, what + where + ": not told" + times (n)); };
        const auto once = [&] (const juce::String& what, int which) { const int n = host.count(); check (n == 1 && whichIsIt (p.saved().get()) == which, what + where + ": told once" + times (n)); };
        restore (1);
        never ("a session right after the start", 1);
        restore (2);
        never ("another one", 2);
        p.presets.loadPreset (1);
        restore (2);
        never ("one right after a preset", 2);
        host.then = [&] { restore (2); };
        p.presets.loadPreset (1);
        never ("one in the middle of a preset", 2);
        p.undoManager.beginNewTransaction();
        p.matrix.removeRouting (Rich::macro, "freq");
        p.set ("mix", 11.0f);
        p.apvts.copyState();
        host.count();
        host.then = [&] { juce::ignoreUnused (p.saved()); restore (2); };
        p.undoLastStep();
        never ("one in the middle of undo, where it saves as well", 2);
        restore (2);
        p.presets.loadPreset (1);
        once ("a preset right after a session", 1);
        host.then = [&] { p.presets.loadPreset (1); };
        restore (2);
        once ("a preset in the middle of a session", 1);
        restore (2);
        if (! here) p.takeSession();
        p.apvts.state.setProperty ("own", 1, nullptr);
        once ("an edit right after a session", 2);
        restore (1);
        p.presets.saveUserPreset ("Mine");
        const auto file = p.presets.getPresets()[(size_t) p.presets.getCurrentIndex()].file;
        const int n = host.count();
        check (n == 1 && p.presets.getCurrentName() == "Mine", "a session that is saved as a preset at once" + where + ": told once" + times (n));
        removePreset (file);
    }
    {
        auto p = std::make_unique<Rich>();
        st::pumpMessages (0.05);
        p->apvts.state.setProperty ("own", 1, nullptr);
        p.reset();
        st::pumpMessages (0.2);
        check (true, "an instance that is gone before it has told");
    }
}

/** What only the sound knows is saved with the session it came with, or was learned in. */
void testLearned()
{
    std::printf ("What only the sound knows\n");
    struct Learner : Rich
    {
        void learn (const juce::String& n) { const juce::ScopedLock sl (lock); noise = n; }
        juce::String get() const { const juce::ScopedLock sl (lock); return noise; }
        void addToSession (juce::ValueTree& window) const override { if (const auto n = get(); n.isEmpty()) window.removeProperty ("noise", nullptr); else window.setProperty ("noise", n, nullptr); }
        void takeFromSession (const juce::ValueTree& window) override { learn (window["noise"].toString()); }
        juce::MemoryBlock with (int which, const juce::String& n) { learn (n); return session (which); }
        juce::CriticalSection lock;
        juce::String noise;
    };
    const auto noiseIn = [] (const juce::XmlElement* xml) { return xml->getChildByName ("UI")->getStringAttribute ("noise"); };
    Learner source;
    const juce::MemoryBlock sessions[] = { source.with (1, {}), source.with (1, "one"), source.with (2, "two") };
    const auto set = [&sessions] (Rich& p, int which) { p.setStateInformation (sessions[which].getData(), (int) sessions[which].getSize()); };
    for (const bool here : { true, false })
        for (const int which : { 0, 2 })
        {
            const juce::String expected = which == 0 ? "" : "two", what = juce::String (which == 0 ? "a session without" : "a session") + (here ? " on the message thread" : " on a thread of the host");
            Learner p;
            set (p, 1);
            st::pumpMessages (0.02);
            p.learn ("newer");
            check (noiseIn (p.saved().get()) == "newer" && noiseIn (p.savedElsewhere().get()) == "newer", "what was learned since is saved");
            p.set ("mix", 10.0f);
            Inside host (p);
            std::unique_ptr<juce::XmlElement> inside;
            host.then = [&] { inside = p.savedElsewhere(); };
            host.armed = true;
            const auto restore = [&] { set (p, which); };
            if (here) restore(); else std::thread (restore).join();
            check (inside != nullptr && noiseIn (inside.get()) == expected, what + ": what a host saves in the middle of it has the session's");
            check (p.get() == expected && noiseIn (p.savedElsewhere().get()) == expected, "the sound has it at once");
            p.learn ("newest");
            check (noiseIn (p.savedElsewhere().get()) == "newest" && noiseIn (p.saved().get()) == "newest", "what is learned right after it counts");
            st::pumpMessages (0.02);
            check (p.get() == "newest" && noiseIn (p.saved().get()) == "newest", "a moment later, too (" + p.get() + ")");
        }
    for (const bool here : { true, false })
        for (const bool nested : { true, false })
        {
            Learner p;
            p.set ("mix", 10.0f);
            Inside host (p);
            host.then = [&] { if (nested) set (p, 2); else std::thread ([&] { set (p, 2); }).join(); };
            host.armed = true;
            const auto restore = [&] { set (p, 1); };
            if (here) restore(); else std::thread (restore).join();
            const auto at = p.get();
            st::pumpMessages (0.05);
            const auto saved = p.saved();
            check (at == "two" && p.get() == "two" && noiseIn (saved.get()) == "two" && whichIsIt (saved.get()) == 2, "a session in the middle of another one brings its own (" + at + ", " + p.get() + ")");
        }
    // a session without a window part says nothing of it
    const auto bare = changed (sessions[2], [] (juce::XmlElement& root) { root.deleteAllChildElementsWithTagName ("UI"); });
    const auto setBare = [&bare] (Rich& p) { p.setStateInformation (bare.getData(), (int) bare.getSize()); };
    for (const bool heard : { true, false })
    {
        Learner p;
        std::thread ([&] { set (p, 1); }).join();
        if (heard) st::pumpMessages (0.02);
        p.learn ("since");
        Inside host (p);
        std::unique_ptr<juce::XmlElement> inside;
        host.then = [&] { inside = p.savedElsewhere(); };
        host.armed = true;
        std::thread ([&] { setBare (p); }).join();
        const auto at = p.get();
        st::pumpMessages (0.02);
        check (inside != nullptr && noiseIn (inside.get()) == "since" && at == "since" && p.get() == "since" && noiseIn (p.saved().get()) == "since",
               juce::String ("one without a window part") + (heard ? "" : ", right after another session,") + " leaves what was learned (" + (inside != nullptr ? noiseIn (inside.get()) : juce::String()) + ", " + at + ", " + p.get() + ")");
    }
    {
        // nor does a preset that is opened while that one is held up bring back what the session before it knew
        Learner p;
        std::thread ([&] { set (p, 1); }).join();
        p.learn ("since");
        Inside host (p);
        std::atomic<bool> reached { false }, go { false };
        host.then = [&] { reached = true; waitFor (go, 20000); };
        host.armed = true;
        std::thread other ([&] { setBare (p); });
        const bool called = waitFor (reached);
        p.presets.loadPreset (1);
        go = true;
        other.join();
        for (int i = 0; i < 100 && p.isWaiting(); ++i) st::pumpMessages (0.02);
        check (called && p.get() == "since" && noiseIn (p.saved().get()) == "since" && p.presets.getCurrentName() == "Loud", "and a preset opened meanwhile leaves it, too (" + p.get() + ")");
    }
    {
        // as often as there is time for
        Learner p;
        set (p, 1);
        std::atomic<bool> stop { false };
        std::atomic<int> saves { 0 }, wrong { 0 };
        const auto save = [&]
        {
            const auto xml = p.saved();
            if (const int which = whichIsIt (xml.get()); which < 0 || noiseIn (xml.get()) != (which == 1 ? "one" : "two")) ++wrong;
            ++saves;
        };
        const auto host = [&] (int first) { for (int i = first; ! stop; ++i) { set (p, 1 + i % 2); std::this_thread::sleep_for (std::chrono::microseconds (200)); } };
        std::thread one (host, 0), two (host, 1), saver ([&] { while (! stop) save(); });
        const auto end = juce::Time::getMillisecondCounterHiRes() + 1000.0 * gSeconds;
        while (juce::Time::getMillisecondCounterHiRes() < end) { st::pumpMessages (0.001); save(); }
        stop = true;
        for (auto* t : { &one, &two, &saver }) t->join();
        st::pumpMessages (0.05);
        save();
        check (saves > 20 && wrong == 0, juce::String (saves.load()) + " saves while two threads restore: " + juce::String (wrong.load()) + " with another one's");
    }
}

//==============================================================================
/** Going forth in the history leaves the rest of it there, and takes back nothing that isn't in it. */
void testRedo()
{
    // a frequency that went to 0..1 and back often differs in its last digit: written a moment later, that must be no step of its own
    juce::Random rng (11);
    for (const bool list : { false, true })
    {
        Plugin p;
        p.apvts.state.getChildWithProperty ("id", "time").removeProperty ("value", nullptr);     // as after a session from before there was that parameter
        int lost = 0, wrong = 0;
        constexpr int rounds = 1500;
        for (int i = 0; i < rounds; ++i)
        {
            p.settle();
            float set[3] {};
            for (auto& f : set)
            {
                f = 20.0f * std::pow (1000.0f, rng.nextFloat());
                p.undoManager.beginNewTransaction();
                p.set ("freq", f);
                p.apvts.copyState();
            }
            // back to the start, then forth: the state's timer comes after every step
            const auto go = [&] (int steps) { if (list) p.jumpInHistory (steps); else if (steps > 0) p.redoLastStep(); else p.undoLastStep(); p.apvts.copyState(); };
            if (list) go (-3); else for (int k = 0; k < 3; ++k) go (-1);
            go (1);
            if (p.undoManager.getRedoDescriptions().size() != 2) { ++lost; continue; }
            go (1);
            if (p.undoManager.getRedoDescriptions().size() != 1) { ++lost; continue; }
            if (std::abs (p.plain ("freq") / set[1] - 1.0f) > 1.0e-5f) ++wrong;
            if (list) { go (-1); if (p.undoManager.getRedoDescriptions().size() != 2) ++lost; }
        }
        check (lost == 0 && wrong == 0, juce::String (list ? "clicks into the list of steps" : "redo") + ": the later steps stay (" + juce::String (lost) + " of " + juce::String (rounds) + " times lost, " + juce::String (wrong) + " wrong)");
    }
    // the last edit isn't one of the steps that are asked for
    for (const bool list : { false, true })
    {
        Plugin p;
        p.settle();
        p.undoManager.beginNewTransaction();
        p.set ("gain", -20.0f);
        p.apvts.copyState();
        if (list) p.jumpInHistory (0); else p.redoLastStep();
        check (near (p.plain ("gain"), -20.0f) && p.steps() == 1, juce::String (list ? "a click on where it is already" : "redo with nothing to redo") + " right after an edit leaves that alone (" + juce::String (p.plain ("gain")) + ")");
    }
    // what a new edit has replaced is gone: the last step, done again, doesn't bring it back
    for (const bool list : { false, true })
    {
        Plugin p;
        int back = 0;
        constexpr int rounds = 1500;
        for (int i = 0; i < rounds; ++i)
        {
            p.settle();
            const auto edit = [&] (const char* id, float v) { p.undoManager.beginNewTransaction(); p.set (id, v); p.apvts.copyState(); };
            edit ("gain", -10.0f);
            edit ("gain", -20.0f);
            p.undoLastStep();
            edit ("freq", 20.0f * std::pow (1000.0f, rng.nextFloat()));
            p.undoLastStep();
            if (list) p.jumpInHistory (1); else p.redoLastStep();
            p.apvts.copyState();
            back += p.undoManager.getRedoDescriptions().size();
        }
        check (back == 0, juce::String (list ? "a click on the last step" : "redo of the last step") + " brings back nothing that an edit had replaced (" + juce::String (back) + " of " + juce::String (rounds) + ")");
    }
    // a host may move something else while it is told of the step: that stays too
    for (const int steps : { -1, 1 })
    {
        struct Mover : juce::AudioProcessorListener
        {
            explicit Mover (Plugin& pl) : plugin (pl) { plugin.addListener (this); }
            ~Mover() override { plugin.removeListener (this); }
            void audioProcessorParameterChanged (juce::AudioProcessor*, int index, float) override { if (index == plugin.param ("time").getParameterIndex()) plugin.set ("mix", 33.0f); }
            void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
            Plugin& plugin;
        };
        Plugin p;
        p.settle();
        for (const float f : { 700.0f, 900.0f }) { p.undoManager.beginNewTransaction(); p.set ("time", f); p.apvts.copyState(); }
        p.undoLastStep();
        {
            const Mover mover (p);
            if (steps > 0) p.jumpInHistory (steps); else p.undoLastStep();
        }
        p.apvts.copyState();
        check (near (p.plain ("mix"), 33.0f) && near (p.plain ("time"), steps > 0 ? 900.0f : 100.0f), "automation during " + juce::String (steps > 0 ? "a step forth" : "a step back") + " stays (" + juce::String (p.plain ("mix")) + ", " + juce::String (p.plain ("time")) + ")");
    }
    // a state may hold a value between two steps of its parameter: the parameter is on one, and that is no edit
    {
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "coarse", 1 }, "Coarse", juce::NormalisableRange<float> (0.0f, 10.0f, 1.0f), 5.0f));
        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "on", 1 }, "On", false));
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "free", 1 }, "Free", juce::NormalisableRange<float> (0.0f, 10.0f), 5.0f));
        Plugin p (std::move (l));
        p.settle();
        p.param ("on").setValueNotifyingHost (0.7f);
        p.settle();
        for (const float v : { 2.4f, 7.3f })
        {
            p.undoManager.beginNewTransaction();
            p.apvts.state.getChildWithProperty ("id", "coarse").setProperty ("value", v, &p.undoManager);
        }
        p.undoManager.beginNewTransaction();
        p.set ("free", 1.0f);
        p.apvts.copyState();
        p.jumpInHistory (-3);
        p.apvts.copyState();
        const int all = p.undoManager.getRedoDescriptions().size();
        p.jumpInHistory (1);
        p.apvts.copyState();
        check (all == 3 && p.undoManager.getRedoDescriptions().size() == 2 && near (p.plain ("coarse"), 2.0f), "values between two steps of a parameter: the later steps stay (" + juce::String (all) + ", " + juce::String (p.undoManager.getRedoDescriptions().size()) + ", " + juce::String (p.plain ("coarse")) + ")");
    }
    // nor is what the host has moved just before
    for (const int steps : { -1, 1 })
    {
        Plugin p;
        p.settle();
        for (const float f : { 700.0f, 900.0f }) { p.undoManager.beginNewTransaction(); p.set ("time", f); p.apvts.copyState(); }
        p.undoLastStep();
        p.set ("mix", 33.0f);
        p.jumpInHistory (steps);
        const float now = p.plain ("mix");
        p.apvts.copyState();
        check (near (now, 33.0f) && near (p.plain ("mix"), 33.0f) && near (p.plain ("time"), steps > 0 ? 900.0f : 100.0f), "automation just before " + juce::String (steps > 0 ? "a step forth" : "a step back") + " stays (" + juce::String (p.plain ("mix")) + ", " + juce::String (p.plain ("time")) + ")");
    }
}

/** A host may let messages through while it is called: the list can be gone when the jump is done, and nobody touches it then. */
void testListClosed()
{
    using List = st::UndoHistoryList;
    Plugin p;
    p.settle();
    for (const float g : { -3.0f, -6.0f, -9.0f }) { p.undoManager.beginNewTransaction ("Gain"); p.set ("gain", g); p.apvts.copyState(); }
    alignas (List) static std::array<std::byte, sizeof (List)> place;
    auto* list = new (place.data()) List (p.undoManager, {});
    list->setKeepOpen (true);
    const auto size = list->getIdealSize();
    list->setBounds (0, 0, size.x, size.y);
    int jumped = 0;
    std::array<std::byte, sizeof (List)> gone;
    list->onJump = [&jumped, &gone, &p, list] (int steps)
    {
        p.jumpInHistory (steps);
        list->~List();
        place.fill (std::byte { 0 });
        gone = place;
        jumped = steps;
    };
    const auto at = juce::Point<int> (size.x / 2, List::margin + 6 + 2 * List::rowHeight + List::rowHeight / 2).toFloat();
    list->mouseDown (st::testing::mouseEvent (*list, at));
    check (jumped == -2 && near (p.plain ("gain"), -3.0f), "a click into the list goes there (" + juce::String (jumped) + ", " + juce::String (p.plain ("gain")) + ")");
    check (place == gone, "a list that was closed meanwhile isn't touched any more");

    // the wheel: a row per notch, and a trackpad goes along with the fingers
    Plugin many;
    many.settle();
    for (int i = 0; i < 30; ++i) { many.undoManager.beginNewTransaction ("Gain"); many.set ("gain", -0.1f * (float) (i + 1)); many.apvts.copyState(); }
    auto top = [&many, size] (const std::function<void (List&)>& scroll)
    {
        List l (many.undoManager, {});
        l.setKeepOpen (true);
        const auto all = l.getIdealSize();
        l.setBounds (0, 0, all.x, all.y);
        int steps = 0;
        l.onJump = [&steps] (int s) { steps = s; };
        scroll (l);
        l.mouseDown (st::testing::mouseEvent (l, { (float) size.x / 2.0f, (float) (List::margin + 6 + 2 * List::rowHeight + List::rowHeight / 2) }));
        return steps;
    };
    auto wheel = [] (List& l, float dy, bool smooth, int times) { while (times-- > 0) l.mouseWheelMove (st::testing::mouseEvent (l, { 60.0f, 60.0f }), { 0.0f, dy, false, smooth, false }); };
    check (top ([] (List&) {}) == -2 && top ([&] (List& l) { wheel (l, -0.25f, false, 3); }) == -5
               && top ([&] (List& l) { wheel (l, -1.0f / 512.0f, true, 73); }) == -5, "the history: a row per notch, and 24 points on a trackpad are one");
}

/** Undo and redo from the computer keyboard; on Linux by real keys, whatever the system makes of them. */
void testKeys()
{
    std::printf ("Keys\n");
    struct Editor : st::EditorBase
    {
        explicit Editor (Plugin& p) : EditorBase (p, 900, 500) { relayout(); }
        void layout (juce::Rectangle<int>) override {}
    };
    Plugin p;
    p.settle();
    p.undoManager.beginNewTransaction();
    p.set ("gain", -12.0f);
    p.apvts.copyState();
    Editor editor (p);
    const int command = juce::ModifierKeys::commandModifier;
    check (! editor.keyPressed ({ 'z', 0, 'z' }) && ! editor.keyPressed ({ 'x', command, 0 }) && near (p.plain ("gain"), -12.0f), "a letter alone, or another one, is not ours");
    // (F10 and F11 are 'y' and 'z' to Windows, with a bit of JUCE's on top)
    check (! editor.keyPressed ({ 0x10000 | 'z', command, 0 }) && ! editor.keyPressed ({ 0x10000 | 'y', command, 0 }), "nor a key with a similar code");
   #if JUCE_LINUX
    editor.setTopLeftPosition (100, 100);
    editor.addToDesktop (juce::ComponentPeer::windowHasTitleBar);
    editor.setVisible (true);
    editor.toFront (true);
    editor.grabKeyboardFocus();
    st::pumpMessages (0.5);
    check (editor.hasKeyboardFocus (true), "the window has the keyboard");
    auto press = [] (char letter, bool withShift)
    {
        x11::key (x11::controlKey, true);
        if (withShift) x11::key (x11::shiftKey, true);
        x11::key ((unsigned long) letter, true);
        x11::key ((unsigned long) letter, false);
        if (withShift) x11::key (x11::shiftKey, false);
        x11::key (x11::controlKey, false);
        st::pumpMessages (0.2);
    };
    const struct { const char* name; char letter; bool withShift; float expected; } presses[] = {
        { "Ctrl+Z", 'z', false, 0.0f }, { "Ctrl+Shift+Z", 'z', true, -12.0f }, { "Ctrl+Z again", 'z', false, 0.0f }, { "Ctrl+Y", 'y', false, -12.0f } };
    for (const auto& k : presses)
    {
        press (k.letter, k.withShift);
        check (near (p.plain ("gain"), k.expected), juce::String (k.name) + " as a real key (" + juce::String (p.plain ("gain")) + ")");
    }
   #endif
}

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
    {
        // the text stands in the middle of its field, whatever the height
        juce::Component owner;
        owner.setSize (200, 100);
        for (const int height : { 16, 20, 24 })
        {
            st::ValueEntry entry;
            auto& field = entry.open (owner, { 20, 20, 76, height }, "-24.0 dB", [] (const juce::String&) {});
            const auto text = field.getTextBounds ({ 0, field.getTotalNumChars() }).getBounds();
            check (std::abs (text.getCentreY() - height / 2) <= 1, "typed in the middle of a field " + juce::String (height) + " high (" + juce::String (text.getCentreY()) + ")");
        }
    }
    testRedo();
    testListClosed();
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
    {
        // a list longer than the parameter's goes past that one's end, by what its owner says, and ends at its own
        st::Dropdown kind (p.param ("kind"), &p.undoManager);
        kind.setSize (120, 24);
        juce::Array<int> chosen;
        int current = 2;
        kind.setList ({ 4, [&] { return current; }, [] (int i) { return juce::String (i); }, [&] (int i) { chosen.add (i); current = i; } });
        p.set ("kind", 1.0f);
        const auto source = juce::Desktop::getInstance().getMainMouseSource();
        const juce::MouseEvent e (source, { 10.0f, 10.0f }, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &kind, &kind, juce::Time(), { 10.0f, 10.0f }, juce::Time(), 1, false);
        juce::MouseWheelDetails down { 0.0f, -0.2f, false, false, false };
        for (int i = 0; i < 2; ++i) kind.mouseWheelMove (e, down);
        check (chosen == juce::Array<int> ({ 3 }) && near (p.plain ("kind"), 1.0f), "a dropdown's own list");
        kind.setList ({});
        kind.mouseWheelMove (e, down);
        check (near (p.plain ("kind"), 2.0f), "and without one the parameter's");
    }
    check (near (st::params::parseHz ("1,5k"), 1500.0f) && near (st::params::parseHz ("440"), 440.0f) && near (st::params::parseHz ("words"), 0.0f), "parseHz");
    check (near (st::params::parseDb ("-3,5 dB"), -3.5f) && near (st::params::parseDb ("words"), 0.0f), "parseDb");
}

//==============================================================================
/** A and B each have their preset, and their own "modified". */
void testSlots()
{
    Plugin p;
    auto& presets = p.presets;
    const auto is = [&presets] (int index, const char* name, bool modified) { return presets.getCurrentIndex() == index && presets.getCurrentName() == name && presets.isModified() == modified; };
    const auto now = [&presets] { return " (" + juce::String (presets.getCurrentIndex()) + " " + presets.getCurrentName() + (presets.isModified() ? ", modified)" : ")"); };
    presets.loadPreset (1);
    p.ab.toggle();
    check (is (1, "Loud", false), "B starts as A" + now());
    presets.loadPreset (2);
    p.ab.toggle();
    check (is (1, "Loud", false), "back in A it is A's preset" + now());
    presets.loadNext();
    check (is (2, "Dark", false), "and the next one is the one after that" + now());
    presets.loadPrevious();
    p.set ("gain", -20.0f);
    p.ab.toggle();
    check (is (2, "Dark", false), "B hasn't been changed" + now());
    p.ab.toggle();
    check (is (1, "Loud", true) && near (p.plain ("gain"), -20.0f), "A has" + now());
    p.set ("gain", 6.0f);
    check (is (1, "Loud", false), "until it is as it was" + now());
    p.set ("gain", -20.0f);
    p.ab.copyActiveToOther();
    p.ab.toggle();
    check (is (1, "Loud", true), "copied to B, B has, too" + now());

    // a preset of the user's moves in the list when another is saved
    presets.saveUserPreset ("Zed");
    const auto zed = presets.getPresets()[(size_t) presets.getCurrentIndex()].file;
    p.ab.toggle();
    presets.saveUserPreset ("Abc");
    const auto abc = presets.getPresets()[(size_t) presets.getCurrentIndex()].file;
    p.ab.toggle();
    const int index = presets.getCurrentIndex();
    check (juce::isPositiveAndBelow (index, (int) presets.getPresets().size()) && presets.getPresets()[(size_t) index].file == zed && ! presets.isModified(), "it is found again where it is then" + now());
    removePreset (abc);
    removePreset (zed);
}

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

    testSlots();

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
/** Counts the gestures a host has been told of. */
struct Gestures : juce::AudioProcessorParameter::Listener
{
    explicit Gestures (juce::AudioProcessorParameter& q) : p (q) { p.addListener (this); }
    ~Gestures() override { p.removeListener (this); }
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starts) override { open += starts ? 1 : -1; ++told; }
    juce::AudioProcessorParameter& p;
    int open = 0, told = 0;
};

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

void shoot (juce::Component& c, const char* name, const char* group = "multiview-")
{
    if (gShots.isEmpty()) return;
    const auto file = juce::File (gShots).getChildFile (juce::String (group) + name + ".png");
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f), out);
}

/** The window closes, or a control goes, while the mouse button is down. */
void testGone()
{
    std::printf ("Controls that go in the middle of a gesture, and a switch that is held\n");
    using namespace st::testing;
    OnTrack p ("Gone");
    auto* um = &p.undoManager;
    auto drop = [&p] (std::unique_ptr<juce::Component> c, const char* id, juce::Point<float> at, const juce::String& what)
    {
        p.settle();
        Gestures host (p.param (id));
        const float before = p.plain (id);
        c->mouseDown (mouseEvent (*c, at));
        for (float y : { 10.0f, 20.0f }) c->mouseDrag (mouseEvent (*c, at).withNewPosition (at.translated (0.0f, -y)));
        const bool open = host.open == 1;
        c.reset();
        check (open && host.open == 0 && ! near (p.plain (id), before) && p.steps() == 1, what + ": the host hears the end of the gesture, and it is one step (" + juce::String (host.open) + " open)");
    };
    auto sized = [] (std::unique_ptr<juce::Component> c, int w, int h) { c->setBounds (0, 0, w, h); return c; };
    drop (sized (std::make_unique<st::Knob> (p.param ("gain"), um), 80, 100), "gain", { 40.0f, 40.0f }, "a knob");
    drop (sized (std::make_unique<st::NumberBox> (p.param ("mix"), um), 80, 24), "mix", { 40.0f, 12.0f }, "a number");
    drop (sized (std::make_unique<st::Fader> (p.param ("mix"), um), 40, 160), "mix", { 20.0f, 80.0f }, "a fader");
    {
        auto dial = std::make_unique<st::Knob> (p.param ("mix"), um);
        dial->setLook (st::Knob::Look::dial);
        dial->setRimParameter (&p.param ("gain"), "Gain");
        dial->setBounds (0, 0, 170, 190);
        const auto ring = dial->getDialBounds().getCentre().translated (0.0f, -dial->getDialBounds().getHeight() * 0.5f + 20.0f);
        drop (std::move (dial), "gain", ring, "the ring of a dial");
    }
    {
        auto view = std::make_unique<OnTrack::View> (p);
        view->setSize (view->widthFor (150.0f, 1.0f, 5), 150);
        const auto at = view->getHandlesNow()[0].area.getCentre();
        drop (std::move (view), "gain", at, "a card's handle");
    }

    // a listening switch: on while it is held, whatever ends that; only a click is a step, and listening leaves the redo list alone
    auto& listen = p.param ("strict");
    auto isOn = [&listen] { return listen.getValue() > 0.5f; };
    const juce::Point<float> at { 20.0f, 10.0f };
    for (bool inverted : { false, true })
    {
        const float off = inverted ? 1.0f : 0.0f;
        const juce::String name = inverted ? "an inverted switch" : "a switch";
        listen.setValueNotifyingHost (off);
        auto make = [&]
        {
            auto c = std::make_unique<st::ToggleChip> (listen, um, "Delta");
            c->setPressAndHold (true);
            c->setInverted (inverted);
            c->setBounds (0, 0, 60, 20);
            return c;
        };
        p.settle();
        Gestures host (listen);
        auto chip = make();
        chip->mouseDown (mouseEvent (*chip, at));
        const bool heard = isOn() != inverted;
        chip.reset();
        check (heard && isOn() == inverted && host.open == 0, name + " that is held when the window closes is off again");

        chip = make();
        p.settle();
        p.param ("gain").setValueNotifyingHost (0.3f);
        p.apvts.copyState();
        p.undoLastStep();
        chip->mouseDown (mouseEvent (*chip, at));
        st::pumpMessages (0.5);
        chip->mouseUp (mouseEvent (*chip, at));
        st::pumpMessages (0.3);
        check (isOn() == inverted && p.steps() == 0 && p.undoManager.canRedo(), name + " that was held is no step, and redo still goes");

        click (*chip, at);
        check (isOn() != inverted && p.steps() == 1, "a click on " + name + " is one");
        st::pumpMessages (0.3);
        check (p.steps() == 1, "... and stays one");
        p.undoLastStep();
        check (isOn() == inverted, "undo switches it off");
        p.jumpInHistory (1);
        check (isOn() != inverted, "redo on");
        click (*chip, at);
        check (isOn() == inverted && p.steps() == 2, "the next click is another step");
        p.undoLastStep();
        check (isOn() != inverted, "which undo takes back");
    }

    // a menu's action arrives a message later: not without the control the menu was opened from
    {
        int ran = 0;
        auto owner = std::make_unique<juce::Component>();
        juce::PopupMenu menu, sub;
        sub.addItem ("Inside", [&ran] { ++ran; });
        menu.addItem ("Item", [&ran] { ++ran; });
        menu.addItem (7, "Only an ID");
        menu.addSubMenu ("More", sub);
        st::tieActionsTo (*owner, menu);
        auto runAll = [&menu] { int n = 0; for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();) if (const auto& a = it.getItem().action) { a(); ++n; } return n; };
        const int items = runAll(), before = ran;
        owner.reset();
        runAll();
        check (items == 2 && before == 2 && ran == 2, "the actions of a menu end with the control it belongs to");
    }

    // two edits right after another that begin their steps themselves, as a display does
    p.settle();
    p.undoManager.beginNewTransaction ("First");
    p.set ("gain", -6.0f);
    p.undoManager.beginNewTransaction ("Second");
    p.set ("mix", 70.0f);
    p.undoLastStep();
    check (p.steps() == 1 && near (p.plain ("gain"), -6.0f) && ! near (p.plain ("mix"), 70.0f), "the second of two edits is a step of its own");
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
        view->mouseDown (down);
        view->mouseDrag (down.withNewPosition (h.translated (0.0f, 10.0f)));
        const auto fine = st::testing::mouseEvent (*view, h, 1, juce::ModifierKeys::shiftModifier);
        view->mouseDrag (fine.withNewPosition (h.translated (0.0f, 30.0f)));
        view->mouseUp (fine.withNewPosition (h.translated (0.0f, 30.0f)));
        check (near (all[third]->plain ("gain"), g0 - 14.0f, 0.05f), "with Shift a fifth of the way, from where it is pressed");
        all[third]->undoLastStep();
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
/** Parameters whose steps and travel differ: what the wheel and a drag have to get right. */
struct Steps : Plugin
{
    static juce::AudioProcessorValueTreeState::ParameterLayout kinds()
    {
        using namespace st::params;
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        l.add (makeFloat ("gain", "Gain", linear (-30.0f, 30.0f, 0.01f), 0.0f, dbAttributes()));
        l.add (makeFloat ("out", "Output", linear (-24.0f, 24.0f), 0.0f, dbAttributes()));
        l.add (makeFloat ("drive", "Drive", skewed (0.0f, 36.0f, 9.0f, 0.1f), 0.0f, dbAttributes()));
        l.add (makeFloat ("mix", "Mix", linear (0.0f, 100.0f), 50.0f, percentAttributes()));
        l.add (makeFloat ("depth", "Depth", linear (0.0f, 100.0f, 5.0f), 50.0f, percentAttributes()));
        l.add (makeFloat ("attack", "Attack", skewed (0.01f, 250.0f, 5.0f, 0.001f), 10.0f, msAttributes()));
        l.add (makeFloat ("release", "Release", skewed (5.0f, 2500.0f, 150.0f, 0.01f), 100.0f, msAttributes()));
        l.add (makeFloat ("hold", "Hold", skewed (0.0f, 500.0f, 40.0f, 0.01f), 0.0f, msAttributes()));
        l.add (makeFloat ("fast", "Fast Release", logarithmic (0.1f, 5.0f), 5.0f, msAttributes()));
        l.add (makeFloat ("freq", "Frequency", logarithmic (20.0f, 20000.0f), 1000.0f, hzAttributes()));
        l.add (makeFloat ("q", "Q", logarithmic (0.1f, 40.0f), 1.0f));
        l.add (makeChoice ("kind", "Kind", { "One", "Two", "Three", "Four", "Five" }, 0));
        l.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { "note", 1 }, "Note", 0, 127, 60));
        l.add (makeFloat ("strict", "Strict", linear (0.0f, 10.0f), 5.0f));
        return l;
    }
    Steps() : Plugin (kinds()) {}
};

/** What a host hears of one parameter: gestures that open and close, and changes outside of one. */
struct Heard : juce::AudioProcessorParameter::Listener
{
    explicit Heard (juce::AudioProcessorParameter& p) : param (p) { p.addListener (this); }
    ~Heard() override { param.removeListener (this); }
    void parameterValueChanged (int, float) override { ++changes; if (open != 1) wrong = true; }
    void parameterGestureChanged (int, bool starts) override
    {
        open += starts ? 1 : -1;
        gestures += starts ? 1 : 0;
        if (open < 0 || open > 1) wrong = true;
    }
    bool fine() const { return ! wrong && open == 0; }
    juce::AudioProcessorParameter& param;
    int open = 0, gestures = 0, changes = 0;
    bool wrong = false;
};

struct Wheel { float x = 0.0f, y = 0.0f; bool smooth = false, reversed = false, inertial = false; };

void turn (juce::Component& c, juce::Point<float> at, Wheel w, int mods = 0, int times = 1)
{
    for (int i = 0; i < times; ++i)
        c.mouseWheelMove (st::testing::mouseEvent (c, at, 1, mods), { w.x, w.y, w.reversed, w.smooth, w.inertial });
}

/** Drags pixel by pixel; `fine (i)` says whether Shift is held at that pixel. */
void dragBy (juce::Component& c, juce::Point<float> at, juce::Point<float> by, const std::function<bool (int)>& fine = {}, bool release = true)
{
    using namespace st::testing;
    const int n = juce::jmax (1, juce::roundToInt (juce::jmax (std::abs (by.x), std::abs (by.y))));
    c.mouseDown (mouseEvent (c, at));
    for (int i = 1; i <= n; ++i)
        c.mouseDrag (mouseEvent (c, at, 1, fine && fine (i) ? juce::ModifierKeys::shiftModifier : 0).withNewPosition (at + by * ((float) i / (float) n)));
    if (release) c.mouseUp (mouseEvent (c, at).withNewPosition (at + by));
}

constexpr int shiftKey = juce::ModifierKeys::shiftModifier;
const Wheel up { 0.0f, 0.25f }, down { 0.0f, -0.25f };

void testFeel()
{
    std::printf ("How controls feel\n");
    using namespace st::testing;
    Steps p;
    juce::Component root;
    root.setSize (1400, 300);
    st::Knob knob (p.param ("gain"), &p.undoManager), time (p.param ("release"), &p.undoManager), coarse (p.param ("depth"), &p.undoManager),
             list (p.param ("kind"), &p.undoManager), dial (p.param ("mix"), &p.undoManager, "Mix"), ranged (p.param ("gain"), &p.undoManager);
    st::NumberBox box (p.param ("out"), &p.undoManager);
    st::Fader fader (p.param ("mix"), &p.undoManager);
    st::ToneCurve tone ({ { &p.param ("out"), "Out", {} }, { &p.param ("gain"), "Gain", {} } }, &p.undoManager);
    st::Dropdown choice (p.param ("kind"), &p.undoManager);
    dial.setLook (st::Knob::Look::dial);
    dial.setRimParameter (&p.param ("out"), "Output");
    ranged.setLook (st::Knob::Look::glass);
    ranged.setRecessed (true);
    ranged.setRimStyle (st::Knob::RimStyle::range);
    ranged.setRimParameter (&p.param ("out"), "Range");
    int x = 0;
    for (juce::Component* c : { (juce::Component*) &knob, (juce::Component*) &time, (juce::Component*) &coarse, (juce::Component*) &list, (juce::Component*) &dial, (juce::Component*) &ranged,
                                (juce::Component*) &box, (juce::Component*) &fader, (juce::Component*) &tone, (juce::Component*) &choice })
    {
        root.addAndMakeVisible (c);
        c->setBounds (x, 0, c == &dial ? 170 : 100, c == &box || c == &choice ? 24 : c == &dial ? 190 : 110);
        x += c->getWidth() + 10;
    }
    auto& point = tone.getPoint (0);
    const auto rim = dial.getDialBounds().getCentre().translated (0.0f, -dial.getDialBounds().getHeight() * 0.5f + 20.0f);
    const auto range = ranged.getDialBounds().getCentre().translated (0.0f, -ranged.getDialBounds().getHeight() * 0.5f * 0.8f);
    struct Control { const char *name, *id; juce::Component& c; juce::Point<float> at; float pixels; };
    const Control controls[] = { { "knob, 60 dB", "gain", knob, knob.getDialBounds().getCentre(), 600.0f }, { "knob, a time", "release", time, time.getDialBounds().getCentre(), 480.0f },
                                 { "knob, steps of 5 %", "depth", coarse, coarse.getDialBounds().getCentre(), 480.0f }, { "knob, a list of five", "kind", list, list.getDialBounds().getCentre(), 240.0f },
                                 { "middle of a dial", "mix", dial, dial.getDialBounds().getCentre(), 480.0f }, { "ring of a dial", "out", dial, rim, 480.0f },
                                 { "range ring", "out", ranged, range, 480.0f }, { "number", "out", box, { 50.0f, 12.0f }, 480.0f }, { "fader", "mix", fader, { 50.0f, 50.0f }, 480.0f },
                                 { "point of a curve", "out", point, point.getLocalBounds().toFloat().getCentre(), 480.0f } };
    for (const auto& k : controls)
    {
        auto& prm = p.param (k.id);
        auto travel = [&] (std::function<bool (int)> fine, float share)     // from a quarter of the way
        {
            prm.setValueNotifyingHost (0.25f);
            p.settle();
            dragBy (k.c, k.at, { 0.0f, -k.pixels * share }, fine);
            return prm.getValue() - prm.convertTo0to1 (prm.convertFrom0to1 (0.25f));
        };
        const float all = travel ({}, 0.5f), fine = travel ([] (int) { return true; }, 1.0f), half = travel ([&k] (int i) { return (float) i > k.pixels * 0.2f; }, 0.4f);
        const float step = juce::String (k.id) == "depth" ? 0.051f : juce::String (k.id) == "kind" ? 0.251f : 0.002f;
        check (near (all, 0.5f, step) && near (fine, 0.2f, step) && near (half, 0.24f, step) && p.steps() == 1,
               juce::String (k.name) + ": " + juce::String (k.pixels, 0) + " px are the whole range, Shift a fifth, also from the middle of a drag, one undo step ("
                   + juce::String (all, 3) + ", " + juce::String (fine, 3) + ", " + juce::String (half, 3) + ")");
    }
    {
        // turning back at the end answers at once; sideways counts a little
        p.set ("mix", 90.0f);
        dragBy (fader, { 50.0f, 50.0f }, { 0.0f, -400.0f }, {}, false);
        const bool full = near (p.plain ("mix"), 100.0f);
        auto e = mouseEvent (fader, { 50.0f, 50.0f });
        fader.mouseDrag (e.withNewPosition (juce::Point<float> (50.0f, -350.0f + 48.0f)));
        check (full && near (p.plain ("mix"), 90.0f, 0.01f), "past the end and back: it answers at once (" + juce::String (p.plain ("mix")) + ")");
        fader.mouseUp (e);
        p.set ("mix", 50.0f);
        dragBy (fader, { 50.0f, 50.0f }, { 48.0f, 0.0f });
        check (near (p.plain ("mix"), 53.5f, 0.01f), "sideways counts a third (" + juce::String (p.plain ("mix")) + ")");
    }
    {
        // decibels also without a label, when the text brings the unit along; a level of 0..100 that is only read in dB is none
        auto made = [] (juce::NormalisableRange<float> range, std::function<juce::String (float, int)> text)
        {
            return juce::AudioParameterFloat (juce::ParameterID { "x", 1 }, "X", range, 0.0f, juce::AudioParameterFloatAttributes().withStringFromValueFunction (std::move (text)));
        };
        const auto out = made ({ -48.0f, 12.0f }, [] (float v, int) { return (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB"; });
        const auto level = made ({ 0.0f, 100.0f }, [] (float v, int) { return juce::String (juce::Decibels::gainToDecibels (0.0001f * v * v), 1) + " dB"; });
        check (st::feel::isDecibels (out) && near (st::feel::pixelsFor (out), 600.0f) && near (out.convertFrom0to1 (st::feel::wheelTarget (out, 0.5f, 1.0f)), -17.8f, 0.001f)
                   && ! st::feel::isDecibels (level) && near (st::feel::pixelsFor (level), 480.0f), "decibels are known by their text, too");
    }
    {
        // many whole entries, such as notes, never go faster than 6 px each; a pan that is only rounded to whole numbers is no list
        const juce::ParameterID id { "x", 1 };
        const juce::NormalisableRange<float> wide (0.0f, 200.0f, 1.0f);
        struct Whole : juce::AudioParameterFloat { using AudioParameterFloat::AudioParameterFloat; bool isDiscrete() const override { return true; } int getNumSteps() const override { return 101; } };
        auto whole = [&] (int top) { return st::feel::pixelsFor (juce::AudioParameterInt (id, "X", 0, top, 0)); };
        check (near (whole (127), 762.0f) && near (whole (300), 768.0f) && near (whole (70), 480.0f) && near (whole (24), 480.0f) && near (whole (4), 240.0f)
                   && near (st::feel::pixelsFor (Whole (id, "X", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 0.0f)), 600.0f)
                   && near (st::feel::pixelsFor (juce::AudioParameterFloat (id, "X", wide, 0.0f)), 480.0f), "whole entries: 6 px each at least, up to 768 px");
    }
    {
        // a bar that lies on its side: to the right or up is more, both count the same
        auto goes = [&] (juce::Point<float> by)
        {
            st::ValueDrag drag;
            auto e = mouseEvent (fader, { 50.0f, 50.0f });
            drag.begin (fader, e, 0.5f, 480.0f, st::ValueDrag::Axis::both, false);
            return drag.move (e.withNewPosition (juce::Point<float> (50.0f, 50.0f) + by));
        };
        check (near (goes ({ 48.0f, 0.0f }), 0.6f, 1.0e-4f) && near (goes ({ 0.0f, -48.0f }), 0.6f, 1.0e-4f) && near (goes ({ -48.0f, -48.0f }), 0.5f, 1.0e-4f), "a bar goes both ways");
    }
    {
        // a control that is moved by its own value: what it feels is the pointer on the screen
        st::NumberBox moving (p.param ("mix"), &p.undoManager);
        root.addAndMakeVisible (moving);
        moving.setBounds (600, 150, 80, 24);
        p.set ("mix", 50.0f);
        const juce::Point<float> from (630.0f, 160.0f);
        moving.mouseDown (mouseEvent (moving, moving.getLocalPoint (&root, from)));
        for (int i = 1; i <= 96; ++i)
        {
            moving.mouseDrag (mouseEvent (moving, moving.getLocalPoint (&root, from.translated (0.0f, -(float) i))));
            moving.setTopLeftPosition (600 + 3 * i, 150 - i / 2);
        }
        moving.mouseUp (mouseEvent (moving, moving.getLocalPoint (&root, from.translated (0.0f, -96.0f))));
        check (near (p.plain ("mix"), 70.0f, 0.02f), "a control that moves with its value turns no faster (" + juce::String (p.plain ("mix")) + ")");
    }

    // --- the wheel
    struct Step { const char *id; float from, to, fine; };      // one notch up, and with Shift
    const Step steps[] = { { "gain", -18.0f, -17.8f, -17.95f }, { "out", 0.0f, 0.2f, 0.05f }, { "drive", 12.0f, 12.2f, 12.1f }, { "drive", 0.0f, 0.2f, 0.1f }, { "mix", 50.0f, 50.5f, 50.125f },
                           { "depth", 50.0f, 55.0f, 55.0f }, { "kind", 1.0f, 2.0f, 2.0f }, { "note", 60.0f, 61.0f, 61.0f }, { "hold", 0.0f, 0.01f, 0.01f }, { "release", 5.0f, 5.01f, 5.01f },
                           { "attack", 0.01f, 0.011f, 0.011f } };
    for (const auto& s : steps)
    {
        st::Knob k (p.param (s.id), &p.undoManager);
        root.addAndMakeVisible (k);
        k.setBounds (0, 150, 80, 100);
        auto one = [&] (Wheel w, int mods) { p.set (s.id, s.from); turn (k, { 40.0f, 40.0f }, w, mods); return p.plain (s.id); };
        const float to = one (up, 0), fine = one (up, shiftKey), mac = one ({ 0.25f, 0.0f }, shiftKey), natural = one ({ 0.0f, -0.25f, false, true }, 0),
                    both = one ({ -0.25f, 0.0f, false, true }, shiftKey), left = one ({ -0.25f, 0.0f }, 0);
        check (near (to, s.to) && near (fine, s.fine) && near (mac, s.fine) && near (natural, s.to) && near (both, s.fine) && near (left, s.to),
               juce::String (s.id) + " at " + juce::String (s.from) + ": one notch to " + juce::String (to) + ", with Shift to " + juce::String (fine) + ", also turned sideways or reversed");
        p.set (s.id, s.to);
        turn (k, { 40.0f, 40.0f }, down);
        const float back = p.plain (s.id);
        turn (k, { 40.0f, 40.0f }, { 0.0f, 0.3f, true, false, true }, 0, 20);
        check (near (back, s.from, juce::jmax (0.001f, 0.02f * s.from)) && near (p.plain (s.id), back), juce::String (s.id) + ": and back, nothing after the fingers have left");
    }
    {
        // to the other end and back with a wheel and with a trackpad's smallest moves, from the bottom of every range
        for (const char* id : { "hold", "release", "attack", "drive", "depth", "fast", "freq", "note", "kind" })
        {
            st::Knob k (p.param (id), &p.undoManager);
            root.addAndMakeVisible (k);
            k.setBounds (0, 150, 80, 100);
            auto& prm = p.param (id);
            prm.setValueNotifyingHost (0.0f);
            int notches = 0, stuck = 0;
            while (prm.getValue() < 1.0f && ++notches < 3000) { const float was = prm.getValue(); turn (k, { 40.0f, 40.0f }, up); stuck += juce::exactlyEqual (prm.getValue(), was) ? 1 : 0; }
            int backwards = 0;
            while (prm.getValue() > 0.0f && ++backwards < 3000) { const float was = prm.getValue(); turn (k, { 40.0f, 40.0f }, down); stuck += juce::exactlyEqual (prm.getValue(), was) ? 1 : 0; }
            int points = 0;
            while (prm.getValue() < 1.0f && ++points < 20000) turn (k, { 40.0f, 40.0f }, { 0.0f, 1.0f / 512.0f, true });
            check (stuck == 0 && notches < 300 && backwards < 300 && points < 20000,
                   juce::String (id) + ": " + juce::String (notches) + " notches up, " + juce::String (backwards) + " down, none without a change; " + juce::String (points) + " points on a trackpad");
        }
        // four and sixteen points at once are as large as a notch, and are none
        auto pad = [&] (float points, int times, int mods = 0) { p.set ("depth", 50.0f); turn (coarse, { 50.0f, 40.0f }, { 0.0f, points / 512.0f, true }, mods, times); return p.plain ("depth"); };
        check (near (pad (4.0f, 1), 50.0f) && near (pad (16.0f, 1), 50.0f) && near (pad (16.0f, 1, shiftKey), 50.0f) && near (pad (16.0f, 7), 55.0f) && near (pad (4.0f, 28), 55.0f),
               "small moves on a trackpad add up over coarse steps");
    }
    {
        // every control takes the wheel, and a turn is one undo step
        for (const auto& k : controls)
        {
            auto& prm = p.param (k.id);
            prm.setValueNotifyingHost (0.5f);
            p.settle();
            const float was = prm.getValue();
            Heard heard (prm);
            turn (k.c, k.at, up, 0, 2);
            const float moved = prm.getValue() - was;
            const bool told = heard.fine() && heard.gestures == 2;
            p.undoLastStep();
            check (moved > 0.0f && moved < (juce::String (k.id) == "kind" ? 0.51f : 0.11f) && near (prm.getValue(), was, 1.0e-5f) && p.steps() == 0 && told,
                   juce::String (k.name) + ": two notches turn it by " + juce::String (moved, 4) + ", one undo takes both back");
        }
        p.set ("gain", 0.0f);
        p.set ("mix", 50.0f);
        p.settle();
        turn (knob, controls[0].at, up, 0, 3);
        turn (fader, { 50.0f, 50.0f }, up, 0, 3);
        turn (knob, controls[0].at, up, 0, 3);
        check (p.steps() == 3 && near (p.plain ("gain"), 1.2f), "another control in between: " + juce::String (p.steps()) + " steps");
        juce::Thread::sleep (650);
        turn (knob, controls[0].at, up);
        check (p.steps() == 4, "after a rest a new one");
        turn (knob, controls[0].at, { 0.0f, 0.0f });
        knob.mouseDown (mouseEvent (knob, controls[0].at));
        turn (knob, controls[0].at, up, 0, 5);
        knob.mouseUp (mouseEvent (knob, controls[0].at));
        check (near (p.plain ("gain"), 1.4f), "nothing while the mouse button is down");
    }
    {
        // limits of its own, and a handle that moves away from under the pointer
        st::WheelTurn wheel;
        auto notch = [&] (juce::Point<float> at) { const auto e = mouseEvent (root, at); const bool same = wheel.goesOn (e); wheel.turnBy (p.param ("gain"), &p.undoManager, 1.0f, juce::Range<float> (-3.0f, 0.5f)); return same; };
        p.set ("gain", 0.0f);
        p.settle();
        const bool first = notch ({ 10.0f, 10.0f }), second = notch ({ 11.0f, 10.0f }), moved = notch ({ 30.0f, 10.0f }), after = notch ({ 30.0f, 10.0f });
        check (! first && second && ! moved && after, "a turn goes on while the pointer stays");
        const bool rests = wheel.goesOn (mouseEvent (root, { 31.0f, 10.0f })), leaves = wheel.goesOn (mouseEvent (root, { 40.0f, 10.0f })), near2 = wheel.goesOn (mouseEvent (root, { 41.0f, 10.0f }));
        check (rests && ! leaves && ! near2, "and is over once it has left, also for the mouse moves that follow");
        check (near (p.plain ("gain"), 0.5f) && p.steps() == 1, "it ends at the limits it is given (" + juce::String (p.plain ("gain")) + ")");
        {
            // a panel that slides under the resting pointer leaves the wheel to the handle; a little further away it has it back, and a click is its own
            auto rests = [&] (juce::Component& c, juce::Point<int> inRoot) { return st::WheelTurn::restsAt (c, c.getLocalPoint (&root, inRoot)); };
            const juce::ScopedValueSetter<juce::ModifierKeys> keys (juce::ModifierKeys::currentModifiers, juce::ModifierKeys());
            notch ({ 30.0f, 10.0f });
            check (rests (root, { 31, 10 }) && rests (knob, { 31, 10 }) && ! rests (root, { 37, 10 }), "where the pointer rests during a turn");
            juce::ModifierKeys::currentModifiers = juce::ModifierKeys::leftButtonModifier;
            check (! rests (root, { 31, 10 }), "not for a click");
            juce::ModifierKeys::currentModifiers = {};
            {
                st::WheelTurn gone;
                gone.goesOn (mouseEvent (root, { 60.0f, 10.0f }));
                gone.turnBy (p.param ("gain"), &p.undoManager, -1.0f);
                check (rests (root, { 60, 10 }) && ! rests (root, { 31, 10 }), "another handle has a place of its own");
            }
            check (! rests (root, { 60, 10 }), "which goes with its window");
        }
        turn (knob, controls[0].at, up);
        check (! wheel.goesOn (mouseEvent (root, { 30.0f, 10.0f })), "another control in between ends it");
        check (! st::WheelTurn::restsAt (root, { 30, 10 }), "a knob's turn keeps no place");
    }
    {
        // a list: one entry per notch, it stops at its ends, and the small moves of a trackpad add up
        auto at = [&] { return juce::roundToInt (p.plain ("kind")); };
        p.set ("kind", 2.0f);
        p.settle();
        turn (choice, { 50.0f, 12.0f }, up);
        const int above = at();
        turn (choice, { 50.0f, 12.0f }, down, 0, 2);
        const int below = at();
        turn (choice, { 50.0f, 12.0f }, down, 0, 9);
        const int last = at(), n = p.steps();
        turn (choice, { 50.0f, 12.0f }, up, 0, 9);
        check (above == 1 && below == 3 && last == 4 && at() == 0 && n == 1, "a menu: one entry per notch, up to the one above, and it ends at its ends");
        int changes = 0;
        for (int i = 0, was = 0; i < 64; ++i) { turn (choice, { 50.0f, 12.0f }, { 0.0f, -1.0f / 512.0f, true }); changes += std::exchange (was, at()) != at() ? 1 : 0; }
        check (at() == 4 && changes == 4, "64 points on a trackpad are four entries");
        choice.setTakesWheel (false);
        turn (choice, { 50.0f, 12.0f }, up, 0, 2);
        check (at() == 4, "a menu that changes the latency leaves the wheel alone");
        choice.setTakesWheel (true);

        // two quick Cmd-clicks reset, and leave no text field open behind them
        const auto middle = knob.getDialBounds().getCentre();
        click (knob, middle, juce::ModifierKeys::commandModifier);
        click (knob, middle, juce::ModifierKeys::commandModifier);
        knob.mouseDoubleClick (mouseEvent (knob, middle, 2, juce::ModifierKeys::commandModifier));
        check (openField (knob) == nullptr, "two quick resets open no text field");
    }
    {
        // the ruler: Shift is a fifth of its own speed too, and it stands still when the fingers have gone
        st::FrequencyScale scale (p.param ("freq"), p.param ("q"), &p.undoManager);
        root.addAndMakeVisible (scale);
        scale.setBounds (0, 130, 400, 160);
        juce::Point<float> at { 200.0f, 0.0f };
        while (at.y < 160.0f && ! scale.hitTest (200, (int) at.y)) at.y += 1.0f;
        at.y += 20.0f;
        auto octaves = [&] (const std::function<void()>& f) { p.set ("freq", 1000.0f); f(); return std::log2 (p.plain ("freq") / 1000.0f); };
        const float one = octaves ([&] { dragBy (scale, at, { -10.0f, 0.0f }); }), fine = octaves ([&] { dragBy (scale, at, { -10.0f, 0.0f }, [] (int) { return true; }); });
        check (one > 0.005f && near (fine / one, st::feel::fine, 0.01f), "the ruler: " + juce::String (one, 4) + " octaves, with Shift " + juce::String (fine, 4));
        const float notch = octaves ([&] { turn (scale, at, up); }), after = octaves ([&] { turn (scale, at, { 0.0f, 0.3f, true, false, true }, 0, 5); });
        check (notch > 0.005f && notch < 0.2f && near (after, 0.0f, 1.0e-4f), "a notch turns it by " + juce::String (notch, 4) + " octaves, nothing after the fingers have left");
    }
    {
        // the wheel as it comes from the system, which reports the resting mouse after every event: a grip moves away from under it
        Window window;
        auto* scale = new st::FrequencyScale (p.param ("freq"), p.param ("q"), &p.undoManager);
        window.addAndMakeVisible (scale);
        scale->setBounds (0, 100, 700, 160);
        scale->setArch (318.0f, 2119.0f, 350.0f, 20.0f, 1.0f);
        auto turnAt = [&] (juce::Point<float> at, int notches) { turnWheel (*scale, at, notches, [&] { st::pumpMessages (0.003); scale->advance (1.0 / 60.0); }); };
        for (int side : { -1, 1 })
        {
            p.set ("freq", 1000.0f);
            p.set ("q", 1.0f);
            p.settle();
            scale->snapToTargets();
            const auto grip = scale->getGripPosition (side);
            turnAt (grip, 30);
            const float q = p.plain ("q");
            check (near (q, std::exp (30.0f * 6.0f * 0.012f), 0.05f) && near (p.plain ("freq"), 1000.0f) && scale->getGripPosition (side).getDistanceFrom (grip) > 30.0f, "30 notches over a grip are all its own: Q " + juce::String (q) + ", " + juce::String (p.plain ("freq")) + " Hz");
            turnAt (grip, 30);
            check (near (p.plain ("freq"), 1000.0f) && p.plain ("q") > 2.0f * q, "... and 30 more");
            turnAt (scale->getMarkerPosition().translated (80.0f, 12.0f), 3);
            check (p.plain ("freq") > 1020.0f, "the ruler takes it at once: " + juce::String (p.plain ("freq")) + " Hz");
            for (int i = 0; i < 60; ++i) scale->advance (1.0 / 60.0);      // (the gesture ends)
            check (p.steps() == 2, "a step for the grip and one for the ruler: " + juce::String (p.steps()));
        }
    }
}

/** The pointer: hidden while a control turns, and back where the drag began. */
void testPointer()
{
    std::printf ("The pointer in a drag\n");
    using namespace st::testing;
    using M = juce::ModifierKeys;
    std::vector<juce::Point<float>> puts;
    const auto real = std::exchange (st::HeldPointer::put, [&puts] (juce::MouseInputSource, juce::Point<float> at) { puts.push_back (at); });
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    Steps p;
    {
        Window window;
        window.getPeer()->setBounds ({ 40, 60, 600, 300 }, false);
        auto* knob = new st::Knob (p.param ("gain"), &p.undoManager);
        auto* box = new st::NumberBox (p.param ("mix"), &p.undoManager);
        window.addAndMakeVisible (knob);
        window.addAndMakeVisible (box);
        knob->setBounds (100, 100, 80, 100);
        box->setBounds (300, 150, 80, 24);

        // made-up events, as tests and the multiview send them: the real pointer is left alone
        dragBy (*knob, { 40.0f, 40.0f }, { 0.0f, -30.0f });
        check (puts.empty() && ! source.isUnboundedMouseMovementEnabled() && p.plain ("gain") > 2.0f, "made-up events turn the knob and leave the real pointer alone");

        // JUCE's own way in, as with a mouse
        auto time = juce::Time::currentTimeMillis() + 100000;
        auto send = [&] (juce::Point<float> at, int buttons) { window.getPeer()->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, at, M (buttons), 0.0f, 0.0f, time += 400); };
        bool hidden = false;
        auto drag = [&] (juce::Point<float> from, float by)
        {
            puts.clear();
            send (from, 0);
            send (from, M::leftButtonModifier);
            for (float y = 1.0f; y <= by; y += 1.0f) send (from.translated (0.0f, -y), M::leftButtonModifier);
            hidden = source.isUnboundedMouseMovementEnabled();
            send (from.translated (0.0f, -by), 0);
        };
        p.set ("gain", 0.0f);
        drag ({ 140.0f, 140.0f }, 30.0f);
        check (hidden && puts.size() == 1 && puts[0].getDistanceFrom ({ 180.0f, 200.0f }) < 0.5f && near (p.plain ("gain"), 3.0f, 0.02f) && ! source.isUnboundedMouseMovementEnabled(),
               "a real drag hides it, turns by 3 dB in 30 px and puts it back where it was pressed");
        drag ({ 340.0f, 160.0f }, 48.0f);
        check (puts.size() == 1 && puts[0].getDistanceFrom ({ 380.0f, 220.0f }) < 0.5f && near (p.plain ("mix"), 60.0f, 0.02f), "so does a number");
        puts.clear();
        window.click (*knob, { 40.0f, 40.0f });
        check (puts.empty(), "a click moves nothing");

        // the control goes while it holds the pointer
        puts.clear();
        send ({ 340.0f, 160.0f }, 0);
        for (float y = 0.0f; y < 30.0f; y += 1.0f) send ({ 340.0f, 160.0f - y }, M::leftButtonModifier);
        hidden = source.isUnboundedMouseMovementEnabled();
        delete box;
        check (hidden && ! source.isUnboundedMouseMovementEnabled() && puts.size() == 1 && puts[0].getDistanceFrom ({ 380.0f, 220.0f }) < 0.5f, "a control that goes in the middle of a drag gives it back first");
        send ({ 340.0f, 130.0f }, 0);
    }
    {
        // a card of another plug-in: it says that it wants the pointer, and the one that shows the card holds it
        static std::vector<juce::String> sent;
        static int answer = 1;
        static st::shared::InstanceApi api { (juce::uint32) sizeof (st::shared::InstanceApi),
            [] (void*, char* kind, int n, char* track, int m, uint32_t* argb, int* number) { juce::String ("ST Other").copyToUTF8 (kind, (size_t) n); juce::String ("Other").copyToUTF8 (track, (size_t) m); *argb = 0; *number = 1; },
            [] (void*) -> uint64_t { return 7; }, [] (uint64_t) {}, [] (uint64_t, int) { return 250; }, [] (uint64_t, int, int) {},
            [] (uint64_t, uint32_t*, int, int, int, float) { return 0; },
            [] (uint64_t, int type, float, float, uint32_t mods, float wx, float wy, int)
            {
                if (type != st::shared::mouseMove && type != st::shared::mouseExit) sent.push_back (juce::String (type) + ":" + juce::String (mods) + ":" + juce::String (wx) + ":" + juce::String (wy));
                return type == st::shared::mouseDown ? answer : 1;
            },
            [] (void*, char* name, int n, char* glyph, int g, char* words, int w) { juce::String ("Other").copyToUTF8 (name, (size_t) n); juce::String ("M1 1L9 9").copyToUTF8 (glyph, (size_t) g); juce::String().copyToUTF8 (words, (size_t) w); },
            [] (void*, int) { return 0; } };
        constexpr uint64_t uid = 987654321;
        auto& shared = st::shared::getSharedRegistry();
        st::shared::lockSharedMutex (shared.lock);
        shared.instances[shared.count++] = { uid, &api, &api };
        st::shared::unlockSharedMutex (shared.lock);
        {
            Window window;
            window.getPeer()->setBounds ({ 0, 0, 1000, 600 }, false);
            window.setBounds (0, 0, 1000, 600);
            auto* mv = new st::MultiView (p);
            window.addAndMakeVisible (mv);
            mv->setBounds (window.getLocalBounds());
            auto settle = [&] { for (int i = 0; i < 40; ++i) mv->tick (0.02); };
            settle();
            mv->openCard (uid);
            settle();
            auto* view = mv->getModuleComponent (uid);
            check (view != nullptr, "a card of another plug-in");
            if (view != nullptr)
            {
                auto time = juce::Time::currentTimeMillis() + 300000;
                const auto at = window.getLocalPoint (view, view->getLocalBounds().toFloat().getCentre());
                auto drag = [&]
                {
                    puts.clear();
                    for (auto [dy, buttons] : { std::pair { 0.0f, 0 }, { 0.0f, (int) M::leftButtonModifier }, { -20.0f, (int) M::leftButtonModifier }, { -40.0f, (int) M::leftButtonModifier }, { -40.0f, 0 } })
                        window.getPeer()->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, at.translated (0.0f, dy), M (buttons), 0.0f, 0.0f, time += 400);
                    return (int) puts.size();
                };
                answer = st::shared::kHoldPointer;
                const int held = drag();
                const bool back = held == 1 && puts[0].getDistanceFrom (at) < 0.5f;
                answer = 1;
                check (back && drag() == 0, "its knob wants the pointer: held here and put back; a picture, or an older plug-in, does not");
                sent.clear();
                turn (*view, { 20.0f, 20.0f }, { 0.01f, 0.25f, true, true, true });
                turn (*view, { 20.0f, 20.0f }, { 0.25f, 0.0f });
                check (sent.size() == 2 && sent[0] == juce::String (st::shared::mouseWheel) + ":" + juce::String (16 + 64 + 128) + ":-0.01:-0.25" && sent[1] == juce::String (st::shared::mouseWheel) + ":16:0.25:0",
                       "what kind of wheel it is goes along (" + juce::StringArray (sent.data(), (int) sent.size()).joinIntoString (", ") + ")");
            }
        }
        st::shared::lockSharedMutex (shared.lock);
        for (int i = 0; i < shared.count; ++i)
            if (shared.instances[i].uid == uid) { shared.instances[i] = shared.instances[shared.count - 1]; --shared.count; break; }
        st::shared::unlockSharedMutex (shared.lock);
    }
    {
        // the other side of it, as an older and a new plug-in send it
        OnTrack owner ("Track");
        for (const auto& info : st::InstanceRegistry::get().getAllInstances())
        {
            if (info.uid != owner.getInstanceUid()) continue;
            const auto view = info.api->createView (info.ctx);
            info.api->setViewSize (view, 680, 148);
            OnTrack::View card (owner);
            card.setSize (680, 148);
            const auto knob = card.getKnob (1)->getBounds().toFloat().getCentre();     // Gain, -60..12 dB
            auto send = [&] (int type, float y, unsigned bits, float wheel = 0.0f) { return info.api->mouse (view, type, knob.x, knob.y + y, bits, 0.0f, wheel, 1); };
            owner.set ("gain", 0.0f);
            const int onKnob = send (st::shared::mouseDown, 0.0f, st::shared::modLeft);
            send (st::shared::mouseDrag, -32.0f, st::shared::modLeft);
            send (st::shared::mouseDrag, -64.0f, st::shared::modLeft | st::shared::modShift);
            send (st::shared::mouseUp, -64.0f, 0);
            const float dragged = owner.plain ("gain");
            const int onPicture = info.api->mouse (view, st::shared::mouseDown, 10.0f, 130.0f, st::shared::modLeft, 0.0f, 0.0f, 1);
            info.api->mouse (view, st::shared::mouseUp, 10.0f, 130.0f, 0, 0.0f, 0.0f, 1);
            check (onKnob == st::shared::kHoldPointer && onPicture == 1 && near (dragged, (32.0f + 6.4f) * 72.0f / 640.0f, 0.01f),
                   "a knob on a card asks for the pointer, its picture doesn't (" + juce::String (dragged) + " dB)");
            owner.set ("gain", 0.0f);
            send (st::shared::mouseWheel, 0.0f, 0, 0.25f);
            const float notch = owner.plain ("gain");
            for (int i = 0; i < 16; ++i) send (st::shared::mouseWheel, 0.0f, st::shared::modSmooth, 1.0f / 512.0f);
            const float smooth = owner.plain ("gain");
            send (st::shared::mouseWheel, 0.0f, st::shared::modSmooth | st::shared::modInertial, 0.25f);
            check (near (notch, 0.2f) && near (smooth, 0.4f) && near (owner.plain ("gain"), smooth), "a notch is 0.2 dB, 16 points on a trackpad too, nothing after the fingers have left");
            info.api->destroyView (view);
        }
    }
    st::HeldPointer::put = real;
}

/** Two parameters on one knob (Knob::setLowerRange). */
void testLowerRange()
{
    std::printf ("A lower range\n");
    using namespace st::testing;
    Steps p;
    auto &main = p.param ("release"), &low = p.param ("fast");
    juce::Component root;
    root.setSize (300, 200);
    st::Knob knob (main, &p.undoManager, "Release"), plain (main, &p.undoManager, "Release");
    for (auto* k : { &knob, &plain }) { root.addAndMakeVisible (k); k->setBounds (k == &knob ? 0 : 150, 0, 120, 140); }
    const auto untouched = plain.createComponentSnapshot (plain.getLocalBounds(), true, 2.0f);
    knob.setLowerRange (&low, 0.12f);
    const auto at = knob.getDialBounds().getCentre();
    auto both = [&] (float ms, float fast) { p.set ("release", ms); p.set ("fast", fast); p.settle(); };
    auto value = [&] { return knob.getPlainValue(); };

    both (5.0f, 5.0f);
    check (near (value(), 5.0f) && near (knob.getDialPosition(), 0.12f) && knob.getValueText() == "5.00 ms", "at the joint: " + knob.getValueText());
    both (5.0f, 0.1f);
    check (near (value(), 0.1f) && near (knob.getDialPosition(), 0.0f) && near (st::params::joinedValue (main, low), 0.1f), "at the bottom: " + knob.getValueText());
    both (100.0f, 0.5f);
    check (near (value(), 100.0f) && knob.getDialPosition() > 0.4f, "above the joint the lower one says nothing: " + knob.getValueText());

    if (gShots.isNotEmpty())
    {
        // below, at and above the joint, in the looks a knob has, every other one with modulation
        juce::Image sheet (juce::Image::ARGB, 2 * 6 * 110, 2 * 3 * 120, true);
        {
            juce::Graphics g (sheet);
            g.fillAll (st::Theme::get().bg1);
            int i = 0;
            for (const auto look : { st::Knob::Look::glass, st::Knob::Look::dial, st::Knob::Look::classic })
                for (const float ms : { 0.1f, 1.0f, 5.0f, 5.2f, 100.0f, 2500.0f })
                {
                    st::Knob k (main, nullptr, "Release");
                    k.setLook (look);
                    if (look == st::Knob::Look::dial) k.setRimParameter (&p.param ("out"), "Out");
                    k.setLowerRange (&low);
                    k.setShowValueAlways (true);
                    k.setModulationSource ([n = i] { return st::ModulationDisplay { n % 2 == 0, 0.0f, 0.3f, 0.1f, {} }; });
                    k.setBounds (0, 0, 110, 110);
                    both (ms, juce::jmin (ms, 5.0f));
                    st::pumpMessages (0.05);
                    g.drawImageAt (k.createComponentSnapshot (k.getLocalBounds(), false, 2.0f), 220 * (i % 6), 240 * (i / 6) + 10);
                    ++i;
                }
        }
        juce::ImageComponent all;
        all.setImage (sheet);
        all.setSize (sheet.getWidth() / 2, sheet.getHeight() / 2);
        shoot (all, "lower-range", "knob-");
    }

    // a drag from the top to the bottom and back: the value goes in one direction, without a stop or a jump
    for (const bool upwards : { false, true })
    {
        both (upwards ? 5.0f : 50.0f, upwards ? 0.1f : 5.0f);
        Heard hearsMain (main), hearsLow (low);
        const float from = value();
        float was = from, most = 1.0f;
        int still = 0, longest = 0, wrong = 0;
        knob.mouseDown (mouseEvent (knob, at));
        int i = 0;
        for (; i < 480 && (upwards ? value() < 50.0f : value() > 0.1f); ++i)
        {
            knob.mouseDrag (mouseEvent (knob, at.translated (0.0f, (upwards ? -1.0f : 1.0f) * (float) (i + 1))));
            const float now = value(), by = upwards ? now / was : was / now;
            still = juce::approximatelyEqual (now, was) ? still + 1 : 0;  // (right above the joint a pixel is less than the 0.01 ms it is rounded to)
            longest = juce::jmax (longest, still);
            if (by < 1.0f) ++wrong;
            most = juce::jmax (most, by);
            was = now;
        }
        knob.mouseUp (mouseEvent (knob, at.translated (0.0f, (upwards ? -1.0f : 1.0f) * (float) i)));
        const auto name = p.undoManager.getUndoDescription();
        const bool clean = ! upwards || near (p.plain ("fast"), 5.0f);
        check (i < 480 && longest < 6 && wrong == 0 && most < 1.2f && clean && hearsMain.fine() && hearsLow.fine() && hearsMain.gestures == 1 && hearsLow.gestures == 1,
               juce::String (upwards ? "up" : "down") + " through the joint in " + juce::String (i) + " px, at most x" + juce::String (most, 2) + " per pixel, never still for more than " + juce::String (longest) + ", one gesture each, \"" + name + "\"");
        p.undoLastStep();
        check (near (value(), from) && p.steps() == 0, "one undo step for both");
    }
    {
        both (100.0f, 5.0f);
        Heard hearsLow (low);
        dragBy (knob, at, { 0.0f, 20.0f });
        check (hearsLow.gestures == 0 && hearsLow.changes == 0, "above the joint the host hears nothing of the lower one");
    }
    {
        // the wheel, down to the bottom and up again
        both (20.0f, 5.0f);
        Heard hearsMain (main), hearsLow (low);
        int notches = 0, stuck = 0;
        for (; value() > 0.1f && notches < 500; ++notches) { const float was = value(); turn (knob, at, down); stuck += value() < was ? 0 : 1; }
        const int downwards = notches;
        for (; value() < 20.0f && notches < 1000; ++notches) { const float was = value(); turn (knob, at, up); stuck += value() > was ? 0 : 1; }
        check (stuck == 0 && notches < 200 && hearsMain.fine() && hearsLow.fine() && near (p.plain ("fast"), 5.0f), "the wheel: " + juce::String (downwards) + " notches down, " + juce::String (notches - downwards) + " up, none without a change");
        p.undoLastStep();
        check (near (value(), 20.0f) && p.steps() == 0, "one undo step for the turn");
        both (5.0f, 5.0f);
        turn (knob, at, down, shiftKey);
        const float fine = value();
        both (5.0f, 5.0f);
        turn (knob, at, up, shiftKey);
        check (fine < 5.0f && fine > 4.7f && value() > 5.0f && value() < 5.1f, "from the joint with Shift: " + juce::String (fine) + " and " + juce::String (value()));
        both (5.2f, 5.0f);
        int points = 0;
        for (; value() > 4.0f && points < 2000; ++points) turn (knob, at, { 0.0f, -1.0f / 512.0f, true });
        check (points < 400, "a trackpad's smallest moves get through too (" + juce::String (points) + ")");
    }
    for (const auto& [text, ms, fast] : { std::tuple { "0.5", 0.5f, 0.5f }, { "0,25 ms", 0.25f, 0.25f }, { "40", 40.0f, 5.0f }, { "3", 3.0f, 3.0f }, { "1 s", 1000.0f, 5.0f }, { "0.5", 0.5f, 0.5f }, { "5", 5.0f, 5.0f }, { "0.01", 0.1f, 0.1f }, { "words", 0.1f, 0.1f } })
    {
        p.settle();
        type (knob, at, text);
        check (near (value(), ms, 0.002f) && near (p.plain ("fast"), fast, 0.002f) && p.steps() == (juce::String (text) == "words" ? 0 : 1), "typed \"" + juce::String (text) + "\": " + knob.getValueText());
    }
    both (5.0f, 0.5f);
    click (knob, at, juce::ModifierKeys::commandModifier);
    check (near (p.plain ("release"), 100.0f, 0.01f) && near (p.plain ("fast"), 5.0f) && p.steps() == 1, "a reset takes both back, in one step");
    knob.getResetValue = [] { return 2.0f; };
    click (knob, at, juce::ModifierKeys::altModifier);
    check (near (value(), 2.0f), "also to a value of its own below the joint");
    knob.getResetValue = nullptr;
    both (100.0f, 5.0f);
    knob.valueToText = [] (float v) { return juce::String (v, 1) + "!"; };
    both (5.0f, 0.5f);
    check (knob.getValueText() == "0.5!", "a text of one's own gets the value of both");
    knob.setLowerRange (nullptr);
    knob.valueToText = nullptr;
    both (100.0f, 5.0f);
    const auto again = knob.createComponentSnapshot (knob.getLocalBounds(), true, 2.0f);
    bool same = true;
    for (int y = 0; y < again.getHeight(); ++y) for (int x = 0; x < again.getWidth(); ++x) same = same && again.getPixelAt (x, y) == untouched.getPixelAt (x, y);
    check (same, "without it the knob is the one it was");
    check (checkGestures (root, [] (bool ok, const juce::String& what) { if (! ok) check (ok, what); }) == 2, "the family's gestures");
}

//==============================================================================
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

//==============================================================================
/** EditorBase with a FreeSize: a drag gives room, the interface size scales, and older sessions open as they were. */
static void testFreeSize()
{
    std::printf ("Free window size\n");
    struct Editor : st::EditorBase
    {
        explicit Editor (Plugin& p) : EditorBase (p, 1000, 600, FreeSize { 1200, 700, 800, 500, 2000, 1400 }) { relayout(); }
        using EditorBase::getContent;
        void layout (juce::Rectangle<int> r) override { body = r; }
        juce::Rectangle<int> body;
    };
    struct Fixed : st::EditorBase
    {
        explicit Fixed (Plugin& p) : EditorBase (p, 1000, 600) { relayout(); }
        using EditorBase::getContent;
        void layout (juce::Rectangle<int>) override {}
    };
    auto is = [] (const juce::Component& c, int w, int h) { return std::abs (c.getWidth() - w) <= 1 && std::abs (c.getHeight() - h) <= 1; };
    Plugin p;
    {
        Editor e (p);
        check (is (e, 1200, 700) && is (e.getContent(), 1200, 700), "a new window opens at the new size");
        e.setScale (1.15f);
        check (is (e, 1380, 805) && is (e.getContent(), 1200, 700), "the interface size scales the window, not what is in it");
        e.setSize (1610, 1150);
        check (is (e.getContent(), 1400, 1000) && std::abs (e.getScale() - 1.15f) < 1.0e-6f && e.body.getWidth() == e.getContent().getWidth(), "dragging adds room at the same scale, and lays it out");
        check (std::abs (e.getContent().getTransform().getScaleFactor() - 1.15f) < 1.0e-6f, "... which is the content's");
        auto* c = e.getConstrainer();
        check (c != nullptr && c->getMinimumWidth() == 920 && c->getMaximumHeight() == 1610 && c->getFixedAspectRatio() <= 0.0, "the limits follow the scale");
    }
    {
        Editor e (p);
        check (is (e, 1610, 1150) && is (e.getContent(), 1400, 1000), "the session keeps size and scale");
    }
    auto open = [&] (std::initializer_list<std::pair<const char*, juce::var>> with)
    {
        for (auto* key : { "scale", "winW", "winH" }) p.uiState.removeProperty (key, nullptr);
        for (const auto& [key, value] : with) p.uiState.setProperty (key, value, nullptr);
        return std::make_unique<Editor> (p);
    };
    check (is (*open ({ { "scale", 1.3 } }), 1300, 780), "a session from before, with a scale alone, opens as it was");
    check (is (open ({ { "scale", 1.3 } })->getContent(), 1000, 600), "... at the design size");
    check (is (open ({ { "scale", 1.0 }, { "winW", 100 }, { "winH", 99999 } })->getContent(), 800, 1400), "sizes past the limits are limited");
    for (const juce::var& nonsense : { juce::var (-5), juce::var ("x"), juce::var (std::numeric_limits<double>::quiet_NaN()), juce::var (1.0e300) })
        check (is (open ({ { "winW", nonsense }, { "winH", nonsense } })->getContent(), 1200, 700), "nonsense opens at the new size");
    {
        open ({});
        for (auto* key : { "scale", "winW", "winH" }) p.uiState.removeProperty (key, nullptr);
        Fixed e (p);
        e.setSize (1500, 900);
        check (is (e.getContent(), 1000, 600) && std::abs (e.getScale() - 1.5f) < 1.0e-6f && ! p.uiState.hasProperty ("winW"), "without one, dragging scales as ever");
    }
}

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
        const std::pair<const char*, void (*)()> parts[] = { { "header", testHeader }, { "save", testSaving }, { "arrival", testArrival }, { "restore", testRestoring }, { "wait", testWaiting }, { "older", testPreparing }, { "learned", testLearned }, { "told", testTold }, { "undo", testUndo }, { "keys", testKeys }, { "prompt", testPrompt },
                                                            { "typed", testTyped }, { "presets", testPresets }, { "eased", testEased }, { "gone", testGone }, { "multiview", testMultiView }, { "feel", testFeel }, { "pointer", testPointer }, { "lower", testLowerRange }, { "blur", testBlur }, { "clock", testClock },
                                                            { "glass", testGlass }, { "imageinpath", testImageInPath }, { "still", testStillPicture }, { "limit", testPictureLimit }, { "freesize", testFreeSize } };
        juce::StringArray there;
        for (const auto& part : parts) there.add (part.first);
        if (! st::partsExist (only, there)) std::_Exit (2);
        for (const auto& [name, test] : parts)
            if (only.isEmpty() || only.contains (name)) test();
    }
    std::printf ("\n%d checks, %d failures\n", gChecks, gFailures);
    std::_Exit (gFailures);     // (as in ModTests.cpp)
}
