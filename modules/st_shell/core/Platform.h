#pragma once

/** a == b: every member is equal, numbers exactly (that is what "has anything changed?" asks; compilers warn about it).
    Inside the struct: ST_EQUAL_IF_ALL_MEMBERS_ARE (MySettings) */
#define ST_EQUAL_IF_ALL_MEMBERS_ARE(Type) \
    JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wfloat-equal") \
    bool operator== (const Type&) const = default; \
    JUCE_END_IGNORE_WARNINGS_GCC_LIKE


namespace st::platform
{

/** Names for tooltips and menus, as they're printed on this platform's keyboard ("Option-click to reset").
    The modifiers themselves need no care: juce::ModifierKeys::isCommandDown() is Ctrl on Windows. */
#if JUCE_MAC
inline constexpr const char* kCmdKey = "Cmd";
inline constexpr const char* kAltKey = "Option";
inline constexpr const char* kShowInFileBrowser = "Show in Finder";
#else
inline constexpr const char* kCmdKey = "Ctrl";
inline constexpr const char* kAltKey = "Alt";
 #if JUCE_WINDOWS
inline constexpr const char* kShowInFileBrowser = "Show in Explorer";
 #else
inline constexpr const char* kShowInFileBrowser = "Show in file browser";
 #endif
#endif

} // namespace st::platform
