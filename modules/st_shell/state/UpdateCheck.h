#pragma once

namespace st
{

/** Is there a newer release of this plug-in? Asks the website (kVersionsUrl), at most every few hours, and keeps the answer in
    the settings every ST plug-in shares: it covers all of them, so whichever opens first asks for the others too.

    Used by the update popup (st::UpdateOffer in every EditorBase); a plug-in has nothing to do. Nothing about the user or the
    plug-in is sent. Users switch it off with "Check for Updates" in the settings menu.

    One per plug-in binary (juce::SharedResourcePointer), kept by the processors, not the window: closing a window never waits
    for the network. Message thread, except the request itself. */
class UpdateCheck : private juce::Thread
{
public:
    UpdateCheck() : juce::Thread ("ST update check") {}
    ~UpdateCheck() override;

    /** The website's list of versions, and the page the popup opens. Installed copies keep these addresses: they must stay. */
    static constexpr const char* kVersionsUrl = "https://www.stokarskistudios.com/api/versions";
    static constexpr const char* kDownloadUrl = "https://www.stokarskistudios.com/download";

    static bool isEnabled()          { return userSettings::getBool (userSettings::checkForUpdates, true); }
    static void setEnabled (bool on) { userSettings::setBool (userSettings::checkForUpdates, on); }

    /** Asks the website in the background, unless that happened recently. */
    void refreshIfOld();
    /** Still waiting for the website. */
    bool isBusy() const { return isThreadRunning(); }

    /** The newest version of `product` ("ST EQ") if it is newer than `current` and it is time to ask the user again; else empty. */
    juce::String getVersionToOffer (const juce::String& product, const juce::String& current);
    /** The popup is on screen: no ST plug-in shows another one for a day, whatever the user answers. */
    void markOffered();

    //==============================================================================
    /** "0.10.0" is newer than "0.9.2". False if either isn't a version (digits and dots). */
    static bool isNewer (const juce::String& candidate, const juce::String& current);
    /** The version of `product` in the website's answer, or empty. */
    static juce::String findVersion (const juce::String& json, const juce::String& product);
    /** `minutes` or more have passed between two times (minutes); a time in the future counts as passed (the clock was set back). */
    static bool hasPassed (int since, int now, int minutes) { return since <= 0 || since > now || now - since >= minutes; }

private:
    static constexpr int checkEvery = 6 * 60, retryAfter = 15, offerEvery = 24 * 60;   // minutes
    static constexpr int timeoutMs = 8000, maxAnswerSize = 64 * 1024;

    juce::CriticalSection lock;                          // guards `answer` and `request`
    juce::String answer;                                 // from the thread, until the message thread has saved it
   #if JUCE_LINUX
    std::unique_ptr<juce::ChildProcess> request;
   #else
    std::unique_ptr<juce::WebInputStream> request;
   #endif
    int lastTry = 0, lastOffer = 0;                      // also kept here in case the settings can't be written (sandboxed hosts)
    juce::String latest;

    static int nowInMinutes() { return (int) (juce::Time::currentTimeMillis() / 60000); }
    void run() override;
    juce::String fetch();
    void saveAnswer();
};

} // namespace st
