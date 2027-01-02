#pragma once

// Runs a juce::JUCEApplicationBase inside a console test tool that links a plug-in's code (snapshots, videos).
//   juce::JUCEApplicationBase::createInstance = &createMyApp;
//   return st::runTestApp (argc, argv);
#include <juce_events/juce_events.h>
#include <cstdio>

#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#elif JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX 1
 #endif
 #include <windows.h>
 // words from 16-bit times that are good names in a test
 #undef near
 #undef far
 #undef small
#elif JUCE_LINUX
namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages); }   // juce_Messaging_linux.cpp
#endif

namespace st
{
inline int runTestApp (int argc, char** argv)
{
   #if JUCE_WINDOWS
    // JUCE inside a plug-in is built as for a GUI program on Windows: no main (argc, argv) there.
    juce::ignoreUnused (argc, argv);
    return juce::JUCEApplicationBase::main();
   #else
    return juce::JUCEApplicationBase::main (argc, (const char**) argv);
   #endif
}

/** For a list of parts on the command line: false if one of them isn't there, after printing what there is. The program then ends
    with an error, or a mistyped name would pass with nothing checked. */
inline bool partsExist (const juce::StringArray& wanted, const juce::StringArray& there)
{
    for (const auto& name : wanted)
        if (! there.contains (name))
        {
            std::printf ("no part \"%s\"; there are: %s\n", name.toRawUTF8(), there.joinIntoString (" ").toRawUTF8());
            return false;
        }
    return true;
}

/** How much longer than on a computer with a screen a frame may take: GitHub's machines have no graphics card. */
inline double paintTimeSlack() { return juce::SystemStats::getEnvironmentVariable ("CI", {}).isNotEmpty() ? 6.0 : 1.0; }

/** Lets timers and async updates run for a while in a test without a message loop of its own (works with
    JUCE_MODAL_LOOPS_PERMITTED=0, unlike MessageManager::runDispatchLoopUntil). Message thread only. */
inline void pumpMessages (double seconds)
{
   #if JUCE_MAC
    CFRunLoopRunInMode (kCFRunLoopDefaultMode, seconds, false);
   #elif JUCE_WINDOWS
    const auto end = juce::Time::getMillisecondCounterHiRes() + seconds * 1000.0;
    while (juce::Time::getMillisecondCounterHiRes() < end)
    {
        MSG msg;
        while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage (&msg); DispatchMessageW (&msg); }
        juce::Thread::sleep (1);
    }
   #elif JUCE_LINUX
    const auto end = juce::Time::getMillisecondCounterHiRes() + seconds * 1000.0;
    while (juce::Time::getMillisecondCounterHiRes() < end)
        if (! juce::detail::dispatchNextMessageOnSystemQueue (true)) juce::Thread::sleep (1);
   #else
    juce::Thread::sleep ((int) (seconds * 1000.0));
   #endif
}
} // namespace st
