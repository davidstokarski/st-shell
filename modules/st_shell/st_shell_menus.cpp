// st::showMenu off macOS (there st_shell_menus.mm is compiled instead): JUCE's menu in the ST look.
#include "st_shell.h"

namespace st
{
void showMenu (juce::PopupMenu menu, juce::Component* target, std::function<void (int)> onResult, bool atMouse)
{
    // The menu is its own window, outside the editor, so it doesn't inherit the editor's look. Context menus may have
    // no target (and the editor can close while one is open): the menu keeps the shared look alive itself.
    juce::SharedResourcePointer<LookAndFeel> look;
    menu.setLookAndFeel (&look.get());

    auto opts = juce::PopupMenu::Options();
    if (target != nullptr)
    {
        tieActionsTo (*target, menu);
        opts = opts.withDeletionCheck (*target);
        if (! atMouse)
            opts = opts.withTargetComponent (target).withMinimumWidth (target->getWidth());
    }
    menu.showMenuAsync (opts, [look, cb = std::move (onResult)] (int r) { if (cb) cb (r); });
}
}
