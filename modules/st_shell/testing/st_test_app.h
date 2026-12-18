#pragma once

// Runs a juce::JUCEApplicationBase inside a console test tool that links a plug-in's code (snapshots, videos).
//   juce::JUCEApplicationBase::createInstance = &createMyApp;
//   return st::runTestApp (argc, argv);
#include <juce_events/juce_events.h>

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
} // namespace st
