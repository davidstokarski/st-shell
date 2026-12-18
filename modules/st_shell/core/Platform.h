#pragma once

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
