// Loads the built ST VST3s the way a DAW does (the real bundles, all in one process) and checks what unit tests linked
// against the plug-in code can't: the VST3 wrapper, real plug-in binaries side by side, and the editor in a real window.
//
//   StVst3HostTests [--snapshots <dir>] [--allow-covered] <plug-in.vst3> [<plug-in.vst3> ...]
//
// Per plug-in: description, layouts, sample rates, odd block sizes, finite / bounded audio, latency, state round trip, editor
// open / resize / close / reopen (and a picture of its window), and that none of this has the host ask to save the project.
// Together: every instance is visible to the others through the shared registry (the multiview), pins are shared, and
// everything unloads cleanly.
#include <st_shell/st_shell.h>

#include <iostream>
#include <set>
#include <thread>

#if JUCE_WINDOWS
 #include <windows.h>
#elif JUCE_LINUX
 #include "X11Screen.h"
#endif

namespace
{
int failures = 0;
void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  ok   " : "  FAIL ") << what << std::endl;
    if (! ok) ++failures;
}

void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

/** Counts how often a plug-in says that there is something to save besides its values. */
struct Unsaved : juce::AudioProcessorListener
{
    explicit Unsaved (juce::AudioProcessor& p) : proc (p) { proc.addListener (this); }
    ~Unsaved() override { proc.removeListener (this); }
    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override { times += d.nonParameterStateChanged; }
    juce::AudioProcessor& proc;
    std::atomic<int> times { 0 };
};

struct Result { bool finite = true; float peak = 0.0f; };

/** Noise + tone in (and a few notes for instruments). */
Result run (juce::AudioPluginInstance& p, int blocks, int blockSize)
{
    const int channels = juce::jmax (1, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels());
    juce::AudioBuffer<float> buf (channels, blockSize);
    juce::Random rng (7);
    Result r;
    int pos = 0;
    for (int b = 0; b < blocks; ++b)
    {
        buf.clear();
        for (int c = 0; c < p.getTotalNumInputChannels(); ++c)
            for (int i = 0; i < blockSize; ++i)
                buf.setSample (c, i, (rng.nextFloat() - 0.5f) * 0.2f + 0.3f * std::sin ((float) (pos + i) * 0.03f));
        juce::MidiBuffer midi;
        if (p.acceptsMidi() && b % 16 == 0)  midi.addEvent (juce::MidiMessage::noteOn (1, 36 + (b / 16) % 12, 0.8f), 0);
        if (p.acceptsMidi() && b % 16 == 12) midi.addEvent (juce::MidiMessage::noteOff (1, 36 + (b / 16) % 12), 0);
        p.processBlock (buf, midi);
        pos += blockSize;
        for (int c = 0; c < p.getTotalNumOutputChannels(); ++c)
            for (int i = 0; i < blockSize; ++i)
            {
                const float v = buf.getSample (c, i);
                if (! std::isfinite (v)) r.finite = false;
                r.peak = juce::jmax (r.peak, std::abs (v));
            }
    }
    return r;
}

#if JUCE_LINUX
juce::Image grabArea (x11::Area area)
{
    const auto pixels = x11::grab (area);
    if (pixels.empty()) return {};
    juce::Image img (juce::Image::RGB, area.w, area.h, true, juce::SoftwareImageType());
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < area.h; ++y)
        for (int x = 0; x < area.w; ++x)
            bd.setPixelColour (x, y, juce::Colour (pixels[(size_t) y * (size_t) area.w + (size_t) x]));
    return img;
}
#endif

juce::Image grabWindow (juce::Component& window)
{
   #if JUCE_WINDOWS
    // From the screen, not the window: the editor is composited by Direct2D, which a window DC doesn't see.
    auto hwnd = (HWND) window.getWindowHandle();
    RECT rc {};
    GetWindowRect (hwnd, &rc);
    const int w = (int) (rc.right - rc.left), h = (int) (rc.bottom - rc.top);
    if (w <= 0 || h <= 0) return {};
    HDC screen = GetDC (nullptr), mem = CreateCompatibleDC (screen);
    BITMAPINFO bi {};
    bi.bmiHeader = { sizeof (BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection (screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    auto old = SelectObject (mem, bmp);
    BitBlt (mem, 0, 0, w, h, screen, rc.left, rc.top, SRCCOPY);
    GdiFlush();
    juce::Image img (juce::Image::RGB, w, h, true, juce::SoftwareImageType());
    {
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const auto* px = static_cast<const juce::uint8*> (bits) + (size_t) (y * w + x) * 4;
                bd.setPixelColour (x, y, juce::Colour (px[2], px[1], px[0]));
            }
    }
    SelectObject (mem, old);
    DeleteObject (bmp);
    DeleteDC (mem);
    ReleaseDC (nullptr, screen);
    return img;
   #elif JUCE_LINUX
    return grabArea (x11::areaOf ((unsigned long) window.getWindowHandle()));
   #else
    juce::ignoreUnused (window);
    return {};   // needs the screen recording permission on macOS
   #endif
}

#if JUCE_WINDOWS
juce::Image grabScreen()
{
    juce::Component all;
    all.setBounds (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->totalArea);
    all.addToDesktop (juce::ComponentPeer::windowIsTemporary);   // never shown: only its rectangle is used
    return grabWindow (all);
}

int visibleWindows()
{
    int n = 0;
    EnumThreadWindows (GetCurrentThreadId(), [] (HWND h, LPARAM p) -> BOOL
    {
        if (IsWindowVisible (h)) ++*reinterpret_cast<int*> (p);
        return TRUE;
    }, reinterpret_cast<LPARAM> (&n));
    return n;
}

void clickAt (juce::Point<int> physical)
{
    SetCursorPos (physical.x, physical.y);
    pump (150);
    mouse_event (MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    pump (60);
    mouse_event (MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    pump (900);
}
#elif JUCE_LINUX
void clickAt (juce::Point<int> p)
{
    x11::moveMouse (p.x, p.y);
    pump (150);
    x11::mouseButton (true);
    pump (60);
    x11::mouseButton (false);
    pump (900);
}
#endif

void save (const juce::Image& img, const juce::File& dir, const juce::String& name)
{
    if (dir == juce::File()) return;
    dir.createDirectory();
    auto f = dir.getChildFile (name.replaceCharacter (' ', '-') + ".png");
    f.deleteFile();
    juce::FileOutputStream out (f);
    juce::PNGImageFormat().writeImageToStream (img, out);
}

/** Distinct colours in a picture (a blank or black window has one or two). */
int countColours (const juce::Image& img)
{
    std::set<juce::uint32> seen;
    for (int y = 0; y < img.getHeight(); y += 5)
        for (int x = 0; x < img.getWidth(); x += 5) seen.insert (img.getPixelAt (x, y).getARGB());
    return (int) seen.size();
}

struct Plugin
{
    juce::File file;
    juce::PluginDescription desc;
    std::unique_ptr<juce::AudioPluginInstance> instance;
};

std::unique_ptr<juce::AudioPluginInstance> load (juce::AudioPluginFormat& format, const juce::PluginDescription& d)
{
    juce::String error;
    auto p = format.createInstanceFromDescription (d, 48000.0, 512, error);
    if (p == nullptr) std::cout << "  (" << error << ")" << std::endl;
    return p;
}

void testOne (juce::AudioPluginFormat& format, Plugin& pl, const juce::File& snapshots, [[maybe_unused]] bool allowCovered)
{
    std::cout << pl.file.getFileName() << std::endl;
    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile (found, pl.file.getFullPathName());
    check (found.size() == 1, "one plug-in in the bundle");
    if (found.isEmpty()) return;
    pl.desc = *found[0];
    check (pl.desc.manufacturerName == st::kCompanyName && pl.desc.name == pl.file.getFileNameWithoutExtension(),
           "listed as " + pl.desc.manufacturerName + " / " + pl.desc.name + " " + pl.desc.version);

    pl.instance = load (format, pl.desc);
    check (pl.instance != nullptr, "loads");
    if (pl.instance == nullptr) return;
    auto& p = *pl.instance;
    check (p.getTotalNumOutputChannels() >= 2, "stereo out (" + juce::String (p.getTotalNumInputChannels()) + " in, "
                                               + juce::String (p.getTotalNumOutputChannels()) + " out)");

    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        p.setRateAndBufferSizeDetails (rate, 512);
        p.prepareToPlay (rate, 512);
        const auto r = run (p, 60, 512);
        check (r.finite && r.peak < 16.0f && (pl.desc.isInstrument || r.peak > 0.001f) && p.getLatencySamples() >= 0,
               juce::String (rate / 1000.0, 1) + " kHz (peak " + juce::String (r.peak, 3) + ", latency " + juce::String (p.getLatencySamples()) + ")");
        p.releaseResources();
    }
    {
        bool ok = true;
        for (int bs : { 1, 7, 63, 64, 65, 333, 2048 })
        {
            p.setRateAndBufferSizeDetails (48000.0, bs);
            p.prepareToPlay (48000.0, bs);
            const auto r = run (p, 12, bs);
            ok = ok && r.finite && r.peak < 16.0f;
            p.releaseResources();
        }
        check (ok, "odd block sizes");
    }

    // ---- State: what the host saves comes back in a new instance.
    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    {
        juce::Random rng (11);
        for (auto* prm : p.getParameters())
            if (prm->isAutomatable() && prm != p.getBypassParameter() && rng.nextInt (3) == 0) prm->setValueNotifyingHost (rng.nextFloat());
        run (p, 4, 512);
        pump (50);
        juce::MemoryBlock state;
        p.getStateInformation (state);
        auto copy = load (format, pl.desc);
        if (copy != nullptr)
        {
            const Unsaved unsaved (*copy);
            copy->setRateAndBufferSizeDetails (48000.0, 512);
            copy->prepareToPlay (48000.0, 512);
            copy->setStateInformation (state.getData(), (int) state.getSize());
            run (*copy, 4, 512);
            pump (50);
            int wrong = 0;
            const auto& a = p.getParameters();
            const auto& b = copy->getParameters();
            for (int i = 0; i < juce::jmin (a.size(), b.size()); ++i)
                // (a stepped parameter snaps what the host sent: the same setting, so the same text)
                if (std::abs (a[i]->getValue() - b[i]->getValue()) > 2.0e-3f
                    && a[i]->getText (a[i]->getValue(), 64) != b[i]->getText (b[i]->getValue(), 64))
                {
                    if (++wrong <= 5) std::cout << "    " << a[i]->getName (40) << ": " << a[i]->getValue() << " -> " << b[i]->getValue() << std::endl;
                }
            check (a.size() == b.size() && wrong == 0, "state round trip (" + juce::String (a.size()) + " parameters, "
                                                       + juce::String ((int) state.getSize()) + " bytes)");
            // (a plug-in may follow up a moment later: ST Split asks those inside it once a second)
            pump (1300);
            copy->getStateInformation (state);
            pump (300);
            check (unsaved.times == 0, "restored and saved, it has nothing new to save (" + juce::String (unsaved.times.load()) + ")");
            copy->releaseResources();
        }
        for (auto* prm : p.getParameters()) prm->setValueNotifyingHost (prm->getDefaultValue());
        pump (300);
    }

    // ---- Editor in a real window, while audio runs.
    const auto unsaved = std::make_unique<Unsaved> (p);
    for (int pass = 0; pass < 2; ++pass)
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditorAndMakeActive());
        check (ed != nullptr, pass == 0 ? "editor opens" : "editor reopens");
        if (ed == nullptr) break;
        juce::Component window;
        window.setOpaque (true);
        window.setName (pl.desc.name);
        window.setBounds (40, 40, ed->getWidth(), ed->getHeight());
        window.addAndMakeVisible (*ed);
        window.addToDesktop (juce::ComponentPeer::windowHasTitleBar);
        window.setAlwaysOnTop (true);
        window.setVisible (true);
        window.toFront (true);
        for (int i = 0; i < 40; ++i) { run (p, 2, 512); pump (25); }
        check (ed->getWidth() > 200 && ed->getHeight() > 100, "editor size " + juce::String (ed->getWidth()) + " x " + juce::String (ed->getHeight()));
        if (pass == 0)
        {
            if (const auto img = grabWindow (window); img.isValid())
            {
                const int colours = countColours (img);
                check (colours > 50, "the window shows the editor (" + juce::String (colours) + " colours)");
                save (img, snapshots, pl.desc.name + "-window");
            }
           #if JUCE_WINDOWS
            // The gear menu, with a real click: it's a window of its own, opened and closed by the system's mouse events.
            {
                auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
                window.setTopLeftPosition (display->userArea.getRight() - window.getWidth(), 40);
                pump (200);
                RECT rc {};
                GetWindowRect ((HWND) window.getWindowHandle(), &rc);
                POINT origin { 0, 0 };
                ClientToScreen ((HWND) window.getWindowHandle(), &origin);
                const POINT gear { rc.right - 34, origin.y + 22 };
                const bool covered = GetAncestor (WindowFromPoint (gear), GA_ROOT) != (HWND) window.getWindowHandle();
                const int before = visibleWindows();
                if (! (covered && allowCovered)) clickAt ({ (int) gear.x, (int) gear.y });
                const int during = visibleWindows();
                save (grabScreen(), snapshots, pl.desc.name + "-menu");
                if (covered && allowCovered)
                    std::cout << "  SKIPPED: the settings menu click (another program's window covers the plug-in)" << std::endl;
                else
                {
                    check (! covered, "nothing covers the plug-in's window");
                    check (during > before, "the settings menu opens");
                    clickAt ({ (int) rc.right - 130, (int) origin.y + 22 });   // an empty part of the header
                    check (visibleWindows() == before, "clicking away closes it");
                }
            }
           #elif JUCE_LINUX
            {
                const auto area = x11::areaOf ((unsigned long) window.getWindowHandle());
                const int before = x11::visibleWindows();
                clickAt ({ area.x + area.w - 34, area.y + 22 });
                const int during = x11::visibleWindows();
                save (grabArea (x11::screen()), snapshots, pl.desc.name + "-menu");
                check (during > before, "the settings menu opens");
                clickAt ({ area.x + area.w - 130, area.y + 22 });   // an empty part of the header
                check (x11::visibleWindows() == before, "clicking away closes it");
            }
           #endif
            if (ed->isResizable())
            {
                const int w = ed->getWidth();
                ed->setSize (juce::roundToInt (w * 0.8), juce::roundToInt (ed->getHeight() * 0.8));
                pump (300);
                check (ed->getWidth() < w, "editor resizes to " + juce::String (ed->getWidth()) + " x " + juce::String (ed->getHeight()));
            }
        }
        window.removeChildComponent (ed.get());
        ed.reset();
        pump (50);
    }
    pump (300);
    check (unsaved->times == 0, "looking at its window is nothing to save (" + juce::String (unsaved->times.load()) + ")");
}

void testTogether (juce::AudioPluginFormat& format, std::vector<Plugin>& plugins)
{
    std::cout << "Together in one process" << std::endl;
    auto& registry = st::InstanceRegistry::get();   // this program's own copy: sees the plug-ins only through the shared registry
    auto kinds = [&]
    {
        registry.flush();
        juce::StringArray k;
        for (auto& i : registry.getAllInstances()) k.add (i.kind);
        k.sort (true);
        return k;
    };
    juce::StringArray expected;
    for (auto& p : plugins) if (p.instance != nullptr) expected.add (p.desc.name);
    expected.sort (true);
    check (kinds() == expected, "every plug-in is in the shared registry: " + kinds().joinIntoString (", "));

    // Module views are drawn by the plug-in that owns them and cross the binary boundary as pixels.
    for (auto& info : registry.getAllInstances())
    {
        const auto view = info.api->createView (info.ctx);
        if (view == 0) continue;   // no multiview module in this one
        const int h = 160, w = juce::jmax (40, info.api->preferredWidth (view, h));
        info.api->setViewSize (view, w, h);
        pump (30);
        juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        int rendered = 0;
        {
            juce::Image::BitmapData bd (img, juce::Image::BitmapData::readWrite);
            rendered = info.api->render (view, reinterpret_cast<uint32_t*> (bd.data), w, h, bd.lineStride, 1.0f);
        }
        check (rendered == 1 && countColours (img) > 10, info.kind + ": module drawn for another plug-in");
        info.api->destroyView (view);

        // The same asked from another thread: on Linux two plug-ins can have different message threads.
        std::atomic<bool> done { false };
        int elsewhere = 0;
        std::thread other ([&]
        {
            if (const auto v = info.api->createView (info.ctx); v != 0)
            {
                info.api->setViewSize (v, w, h);
                std::vector<uint32_t> pixels ((size_t) (w * h));
                elsewhere = info.api->render (v, pixels.data(), w, h, w * 4, 1.0f);
                info.api->mouse (v, st::shared::mouseMove, 10.0f, 10.0f, 0, 0.0f, 0.0f, 0);
                info.api->destroyView (v);
            }
            done = true;
        });
        while (! done) pump (5);
        other.join();
        check (elsewhere == 1, info.kind + ": module drawn for a plug-in with a message thread of its own");
    }

    registry.setRowPinned ("t:Host test", true);
    check (registry.isRowPinned ("t:Host test"), "pins are stored process-wide");
    registry.setRowPinned ("t:Host test", false);

    // A second copy of each, all processing, then everything goes away.
    std::vector<std::unique_ptr<juce::AudioPluginInstance>> more;
    for (auto& p : plugins)
        if (p.instance != nullptr)
            if (auto extra = load (format, p.desc))
            {
                extra->setRateAndBufferSizeDetails (48000.0, 256);
                extra->prepareToPlay (48000.0, 256);
                more.push_back (std::move (extra));
            }
    check (kinds().size() == expected.size() + (int) more.size(), "second instances register too");
    bool ok = true;
    for (auto& m : more) { const auto r = run (*m, 20, 256); ok = ok && r.finite && r.peak < 16.0f; }
    check (ok, "all of them process");
    more.clear();
    pump (50);
    check (kinds() == expected, "removed instances leave the registry");
    for (auto& p : plugins) p.instance.reset();
    pump (100);
    check (registry.getNumInstances() == 0, "everything unloads (" + juce::String (registry.getNumInstances()) + " left)");
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    juce::StringArray args (argv + 1, argc - 1);
    juce::File snapshots;
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    if (const int i = args.indexOf ("--snapshots"); i >= 0)
    {
        snapshots = cwd.getChildFile (args[i + 1]);
        args.removeRange (i, 2);
    }
    // GitHub's Windows 11 on Arm desktop sits behind Windows' first-run screen: real clicks can't reach a window there.
    const bool allowCovered = args.contains ("--allow-covered");
    args.removeString ("--allow-covered");
    for (auto& a : args)
        if (a.startsWith ("--")) { std::cout << "no option " << a << "\n"; args.clear(); break; }
    if (args.isEmpty()) { std::cout << "usage: StVst3HostTests [--snapshots <dir>] [--allow-covered] <plug-in.vst3> ...\n"; return 1; }

    juce::VST3PluginFormat format;
    std::vector<Plugin> plugins;
    for (auto& a : args)
    {
        Plugin p;
        p.file = cwd.getChildFile (a);
        check (p.file.exists(), p.file.getFileName() + " exists");
        if (p.file.exists()) plugins.push_back (std::move (p));
    }
    for (auto& p : plugins) testOne (format, p, snapshots, allowCovered);
    testTogether (format, plugins);
    std::cout << (failures == 0 ? juce::String ("ALL PASSED") : juce::String (failures) + " FAILURES") << std::endl;
    return failures == 0 ? 0 : 1;
}
