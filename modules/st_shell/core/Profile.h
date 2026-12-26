#pragma once

// Where the message thread's time goes. ST_PROFILE_SCOPE ("name") times the rest of its block, but only in a build with
// ST_PROFILE=1 (cmake -DCMAKE_CXX_FLAGS=-DST_PROFILE=1); otherwise it is nothing at all. testing/st_load.h prints the
// table. Scopes inside others count in both. Message thread only.
#ifndef ST_PROFILE
 #define ST_PROFILE 0
#endif

#if ST_PROFILE
namespace st::profile
{
struct Entry { const char* name; double ms = 0.0; int calls = 0; };
inline std::vector<Entry*>& entries() { static std::vector<Entry*> all; return all; }
inline Entry& add (Entry& e) { entries().push_back (&e); return e; }
inline void reset() { for (auto* e : entries()) { e->ms = 0.0; e->calls = 0; } }

struct Scope
{
    explicit Scope (Entry& e) : entry (e), start (juce::Time::getMillisecondCounterHiRes()) {}
    ~Scope() { entry.ms += juce::Time::getMillisecondCounterHiRes() - start; ++entry.calls; }
    Entry& entry;
    const double start;
};
} // namespace st::profile

 #define ST_PROFILE_SCOPE(name) static st::profile::Entry JUCE_JOIN_MACRO (stProfileEntry, __LINE__) { name }; \
                                static auto& JUCE_JOIN_MACRO (stProfileAdded, __LINE__) = st::profile::add (JUCE_JOIN_MACRO (stProfileEntry, __LINE__)); \
                                const st::profile::Scope JUCE_JOIN_MACRO (stProfileScope, __LINE__) (JUCE_JOIN_MACRO (stProfileAdded, __LINE__))
#else
 #define ST_PROFILE_SCOPE(name) do {} while (false)
#endif
