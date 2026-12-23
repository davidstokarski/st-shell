namespace st
{

UpdateCheck::~UpdateCheck()
{
    signalThreadShouldExit();
    {
        const juce::ScopedLock sl (lock);
       #if JUCE_LINUX
        if (request != nullptr) request->kill();
       #else
        if (request != nullptr) request->cancel();
       #endif
    }
    stopThread (-1);   // the request has its own time limit, and is cancelled by now
}

void UpdateCheck::refreshIfOld()
{
    const int now = nowInMinutes();
    if (isBusy() || ! hasPassed (lastTry, now, retryAfter)
        || ! hasPassed (userSettings::getInt (userSettings::updatesCheckedAt, 0), now, checkEvery))
        return;
    lastTry = now;
    startThread (juce::Thread::Priority::low);
}

void UpdateCheck::run()
{
    auto text = fetch();
    const juce::ScopedLock sl (lock);
    answer = std::move (text);
}

void UpdateCheck::saveAnswer()
{
    juce::String text;
    {
        const juce::ScopedLock sl (lock);
        std::swap (text, answer);
    }
    // an error page or a hotel's login page is no answer: keep the last good one
    if (! juce::JSON::parse (text)["plugins"].isObject()) return;
    latest = text;
    userSettings::setString (userSettings::latestVersions, text);
    userSettings::setInt (userSettings::updatesCheckedAt, nowInMinutes());
}

juce::String UpdateCheck::getVersionToOffer (const juce::String& product, const juce::String& current)
{
    saveAnswer();
    const int now = nowInMinutes();
    if (! hasPassed (lastOffer, now, offerEvery) || ! hasPassed (userSettings::getInt (userSettings::updateOfferedAt, 0), now, offerEvery))
        return {};
    const auto version = findVersion (userSettings::getString (userSettings::latestVersions, latest), product);
    return isNewer (version, current) ? version : juce::String();
}

void UpdateCheck::markOffered()
{
    lastOffer = nowInMinutes();
    userSettings::setInt (userSettings::updateOfferedAt, lastOffer);
}

//==============================================================================
static bool isVersion (const juce::String& v)
{
    return v.isNotEmpty() && v.length() <= 16 && v.containsOnly ("0123456789.") && juce::CharacterFunctions::isDigit (v[0]);
}

bool UpdateCheck::isNewer (const juce::String& candidate, const juce::String& current)
{
    if (! isVersion (candidate) || ! isVersion (current)) return false;
    const auto a = juce::StringArray::fromTokens (candidate, ".", {}), b = juce::StringArray::fromTokens (current, ".", {});
    for (int i = 0; i < juce::jmax (a.size(), b.size()); ++i)
        if (const int x = a[i].getIntValue(), y = b[i].getIntValue(); x != y)
            return x > y;
    return false;
}

juce::String UpdateCheck::findVersion (const juce::String& json, const juce::String& product)
{
    const auto slug = product.toLowerCase().replaceCharacter (' ', '-');   // as on the website: "st-eq"
    const auto version = juce::JSON::parse (json)["plugins"][juce::Identifier (slug)]["version"].toString();
    return isVersion (version) ? version : juce::String();
}

//==============================================================================
#if JUCE_LINUX

/*  JUCE has no https on Linux without linking libcurl, which not every system has, and which would bring its own OpenSSL into
    the DAW. A download program is always there (one of these two), and runs in its own process. */
juce::String UpdateCheck::fetch()
{
    const juce::String seconds (timeoutMs / 1000);
    for (const auto& command : { juce::StringArray { "curl", "-fsL", "--max-time", seconds, kVersionsUrl },
                                 juce::StringArray { "wget", "-qO-", "--tries=1", "--timeout=" + seconds, kVersionsUrl } })
    {
        {
            const juce::ScopedLock sl (lock);
            if (threadShouldExit()) return {};
            request = std::make_unique<juce::ChildProcess>();
            if (! request->start (command, juce::ChildProcess::wantStdOut)) { request.reset(); continue; }
        }
        juce::MemoryOutputStream text;
        char part[4096];
        while (! threadShouldExit() && text.getDataSize() < (size_t) maxAnswerSize)
        {
            const int n = request->readProcessOutput (part, (int) sizeof (part));   // only this thread replaces `request`
            if (n <= 0) break;
            text.write (part, (size_t) n);
        }
        const juce::ScopedLock sl (lock);
        // it ends by itself after its last byte; waiting also clears it from the DAW's list of child processes
        if (! request->waitForProcessToFinish (500)) { request->kill(); request->waitForProcessToFinish (500); }
        request.reset();
        if (text.getDataSize() > 0) return text.toUTF8();
    }
    return {};
}

#else

juce::String UpdateCheck::fetch()
{
    {
        const juce::ScopedLock sl (lock);
        if (threadShouldExit()) return {};
        request = std::make_unique<juce::WebInputStream> (juce::URL (kVersionsUrl), false);
        request->withConnectionTimeout (timeoutMs);
    }
    juce::MemoryBlock data;
    if (request->connect (nullptr) && request->getStatusCode() == 200)   // only this thread replaces `request`
        request->readIntoMemoryBlock (data, maxAnswerSize);

    const juce::ScopedLock sl (lock);
    request.reset();
    return threadShouldExit() ? juce::String() : data.toString();
}

#endif

} // namespace st
