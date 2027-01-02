#pragma once

namespace st
{

/** Shows a menu using the platform's own menus (NSMenu on macOS, dark appearance) and falls back
    to JUCE's PopupMenu elsewhere.

    - `target`: the component the menu drops down from (nullptr = at the mouse, for context menus).
    - `onResult`: called with the chosen item ID (0 when dismissed). Item `action`s are invoked too, unless `target` has gone
      by then (they run a message later, and the window can close in between).
    - `atMouse`: open at the mouse position even when a target is given (right-click menus).
*/
void showMenu (juce::PopupMenu menu, juce::Component* target, std::function<void (int)> onResult = {}, bool atMouse = false);

/** What showMenu does to the menu first: no action of an item, or of one in a submenu, runs without `target`. */
inline void tieActionsTo (juce::Component& target, juce::PopupMenu& menu)
{
    for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
        if (auto& action = it.getItem().action)
            action = [safe = juce::Component::SafePointer<juce::Component> (&target), run = std::move (action)] { if (safe != nullptr) run(); };
}

} // namespace st
