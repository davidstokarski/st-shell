#pragma once

// A window for tests of the mouse and the keyboard: what is sent to its peer takes JUCE's own way to the component under it, and
// neither the screen nor the real pointer is touched. It owns what is added to it.
//   st::testing::Window window (1200, 730);   window.addAndMakeVisible (editor);   st::testing::turnWheel (*editor, at, 60, frame);
#include <st_shell/st_shell.h>

namespace st::testing
{
/** A window that is on no screen but behaves like the one in front: clicks and the keyboard focus take JUCE's own way. */
struct Window : juce::Component
{
    struct Peer : juce::ComponentPeer
    {
        using ComponentPeer::ComponentPeer;
        using ComponentPeer::localToGlobal;
        using ComponentPeer::globalToLocal;
        bool focused = false;
        juce::Rectangle<int> area { getComponent().getBounds() };

       #if JUCE_LINUX
        // X11 sets the mouse cursor on the window itself and ends the program when there is none: a real one, never shown
        struct Hidden : juce::Component
        {
            Hidden() { setSize (1, 1); addToDesktop (juce::ComponentPeer::windowIsTemporary); }
        };
        Hidden hidden;
        void* getNativeHandle() const override { return hidden.getWindowHandle(); }
       #else
        void* getNativeHandle() const override { return nullptr; }
       #endif
        void setVisible (bool) override {}
        void setTitle (const juce::String&) override {}
        void setBounds (const juce::Rectangle<int>& b, bool) override { area = b; }
        juce::Rectangle<int> getBounds() const override { return area; }
        juce::Point<float> localToGlobal (juce::Point<float> p) override { return p + area.getPosition().toFloat(); }
        juce::Point<float> globalToLocal (juce::Point<float> p) override { return p - area.getPosition().toFloat(); }
        void setMinimised (bool) override {}
        bool isMinimised() const override { return false; }
        bool isShowing() const override { return true; }
        void setFullScreen (bool) override {}
        bool isFullScreen() const override { return false; }
        void setIcon (const juce::Image&) override {}
        bool contains (juce::Point<int> p, bool) const override { return area.withZeroOrigin().contains (p); }
        OptionalBorderSize getFrameSizeIfPresent() const override { return {}; }
        juce::BorderSize<int> getFrameSize() const override { return {}; }
        bool setAlwaysOnTop (bool) override { return true; }
        void toFront (bool) override {}
        void toBehind (juce::ComponentPeer*) override {}
        bool isFocused() const override { return focused; }
        void grabFocus() override { if (! focused) { focused = true; handleFocusGain(); } }
        void repaint (const juce::Rectangle<int>&) override {}
        void performAnyPendingRepaintsNow() override {}
        void setAlpha (float) override {}
        juce::StringArray getAvailableRenderingEngines() override { return { "None" }; }
        void textInputRequired (juce::Point<int>, juce::TextInputTarget&) override {}
    };

    explicit Window (int width = 1000, int height = 300)
    {
        setBounds (0, 0, width, height);
        setWantsKeyboardFocus (true);
        setVisible (true);
        addToDesktop (juce::ComponentPeer::windowIsTemporary);
        grabKeyboardFocus();
    }
    ~Window() override { deleteAllChildren(); }
    juce::ComponentPeer* createNewPeer (const juce::DesktopWindowOptions& o) override { return new Peer (*this, o.getStyleFlags()); }

    void click (juce::Component& c, juce::Point<float> p)
    {
        static juce::int64 time = juce::Time::currentTimeMillis();
        const auto at = getLocalPoint (&c, p);
        using M = juce::ModifierKeys;
        for (int buttons : { 0, (int) M::leftButtonModifier, 0 })
            getPeer()->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, at, M (buttons), 0.0f, 0.0f, time += 700);
    }
};
} // namespace st::testing
