#pragma once

namespace st
{

/** Preferences shared by every ST plug-in for this user (not per instance or preset), stored in
    ~/Library/Application Support/Stokarski Studios/settings.settings (or the platform equivalent).
    Message thread. Example: tooltips on / off. */
namespace userSettings
{
    bool getBool (const juce::String& key, bool defaultValue);
    void setBool (const juce::String& key, bool value);
    int getInt (const juce::String& key, int defaultValue);
    void setInt (const juce::String& key, int value);
    juce::String getString (const juce::String& key, const juce::String& defaultValue);
    void setString (const juce::String& key, const juce::String& value);

    inline const juce::String showTooltips = "showTooltips";
    inline const juce::String capFrameRate = "capFrameRate";
    // UpdateCheck: on / off, the website's last answer, and when it was asked / the popup shown (minutes since 1970)
    inline const juce::String checkForUpdates = "checkForUpdates";
    inline const juce::String latestVersions = "latestVersions";
    inline const juce::String updatesCheckedAt = "updatesCheckedAt";
    inline const juce::String updateOfferedAt = "updateOfferedAt";

    /** "Cap frame rate" (settings menu, shared by every ST plug-in): false (default) = animations and displays
        redraw at the display's own refresh rate (60 / 120 / 144 Hz ...); true = at most ~60 fps, to save power on
        high-refresh monitors. Cheap to call every frame (cached; re-read when an editor opens). */
    bool isFrameRateCapped() noexcept;
    void setFrameRateCapped (bool);
    /** Re-reads the cached settings from disk (another ST plug-in may have changed them). */
    void refreshCache();

    /** Hears when settings change, so open editors can follow at once (message thread). Told straight away when this
        plug-in changes one (any instance of it), and within about half a second when another ST plug-in or another
        process (a host that runs plug-ins apart) changes the file: it is watched while anyone listens. */
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void userSettingsChanged() = 0;
    };
    void addListener (Listener*);
    void removeListener (Listener*);
    /** Looks at the file now instead of at the next half-second check (tests). */
    void checkForChanges();
}

} // namespace st
