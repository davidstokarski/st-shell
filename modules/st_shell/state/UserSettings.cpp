#if JUCE_LINUX
 #include <sys/stat.h>
#endif

namespace st::userSettings
{

static juce::PropertiesFile& file()
{
    static std::unique_ptr<juce::PropertiesFile> f = []
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "settings";
        o.folderName = kCompanyName;
        o.filenameSuffix = "settings";
        o.osxLibrarySubFolder = "Application Support";
        o.millisecondsBeforeSaving = 0;   // other ST plug-ins read it too
        // settings saved before the rename to Stokarski Studios
        const auto dir = o.getDefaultFile().getParentDirectory();
        const auto legacy = dir.getSiblingFile (kLegacyCompanyName);
        if (const auto old = legacy.getChildFile (o.getDefaultFile().getFileName()); old.existsAsFile() && ! o.getDefaultFile().exists())
        {
            dir.createDirectory();
            old.moveFileTo (o.getDefaultFile());
        }
        if (legacy.isDirectory() && legacy.getNumberOfChildFiles (juce::File::findFilesAndDirectories, "*") == 0) legacy.deleteFile();
        return std::make_unique<juce::PropertiesFile> (o);
    }();
    return *f;
}

//==============================================================================
namespace
{
    /** Exists while anyone listens: tells them about changes from here at once, and watches the file for changes from
        other ST plug-ins or processes. */
    struct Watcher : private juce::Timer
    {
        juce::ListenerList<Listener> listeners;
        int64_t seen = modified();
        bool notifying = false;

        Watcher() { startTimer (500); }
        ~Watcher() override { stopTimer(); }

        /** When the file was last written, as finely as the system knows it. (JUCE has whole seconds on Linux: a change in
            the second of our own last write would go unseen.) */
        static int64_t modified()
        {
            const auto f = file().getFile();
           #if JUCE_LINUX
            struct ::stat info;
            if (::stat (f.getFullPathName().toRawUTF8(), &info) != 0) return 0;
            return (int64_t) info.st_mtim.tv_sec * 1000000000 + (int64_t) info.st_mtim.tv_nsec;
           #else
            return f.getLastModificationTime().toMilliseconds();
           #endif
        }

        void notify()
        {
            const juce::ScopedValueSetter<bool> busy (notifying, true);
            listeners.call ([] (Listener& l) { l.userSettingsChanged(); });
        }

        void check()
        {
            const auto t = modified();
            if (t == seen) return;
            seen = t;
            refreshCache();
            notify();
        }

        void timerCallback() override { check(); }
    };

    std::unique_ptr<Watcher>& watcher()
    {
        static std::unique_ptr<Watcher> w;
        return w;
    }

    /** This plug-in changed a setting (already saved). */
    void changedHere()
    {
        if (auto& w = watcher())
        {
            w->seen = Watcher::modified();   // our own write: no second notice from the file check
            w->notify();
        }
    }
}

void addListener (Listener* l)
{
    jassert (juce::MessageManager::existsAndIsCurrentThread());
    auto& w = watcher();
    if (w == nullptr) w = std::make_unique<Watcher>();
    w->listeners.add (l);
}

void removeListener (Listener* l)
{
    auto& w = watcher();
    if (w == nullptr) return;
    w->listeners.remove (l);
    if (w->listeners.isEmpty() && ! w->notifying) w.reset();
}

void checkForChanges()
{
    if (auto& w = watcher()) w->check();
}

//==============================================================================
bool getBool (const juce::String& key, bool defaultValue)
{
    auto& f = file();
    f.reload();   // another ST plug-in may have changed it
    return f.getBoolValue (key, defaultValue);
}

void setBool (const juce::String& key, bool value)
{
    auto& f = file();
    f.reload();   // keep what other ST plug-ins saved in the meantime
    f.setValue (key, value);
    f.saveIfNeeded();
    changedHere();
}

int getInt (const juce::String& key, int defaultValue)
{
    auto& f = file();
    f.reload();
    return f.getIntValue (key, defaultValue);
}

void setInt (const juce::String& key, int value)
{
    auto& f = file();
    f.reload();
    f.setValue (key, value);
    f.saveIfNeeded();
    changedHere();
}

juce::String getString (const juce::String& key, const juce::String& defaultValue)
{
    auto& f = file();
    f.reload();
    return f.getValue (key, defaultValue);
}

void setString (const juce::String& key, const juce::String& value)
{
    auto& f = file();
    f.reload();
    f.setValue (key, value);
    f.saveIfNeeded();
    changedHere();
}

static std::atomic<int>& frameCapCache() { static std::atomic<int> v { -1 }; return v; }

bool isFrameRateCapped() noexcept
{
    auto& c = frameCapCache();
    int v = c.load (std::memory_order_relaxed);
    if (v < 0)
    {
        v = getBool (capFrameRate, false) ? 1 : 0;
        c.store (v, std::memory_order_relaxed);
    }
    return v == 1;
}

void setFrameRateCapped (bool b)
{
    frameCapCache().store (b ? 1 : 0, std::memory_order_relaxed);   // before listeners hear of it
    setBool (capFrameRate, b);
}

void refreshCache()
{
    frameCapCache().store (getBool (capFrameRate, false) ? 1 : 0, std::memory_order_relaxed);
}

} // namespace st::userSettings
