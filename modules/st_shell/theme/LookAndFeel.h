#pragma once

namespace st
{

/** Vector icon set (24x24 design box, stroke-style paths). Draw with icons::draw(). */
namespace icons
{
    enum class Icon
    {
        chevronLeft, chevronRight, chevronDown, chevronUp,
        undo, redo, gear, power, copy, plus, close, save, folder,
        menu, dice, link, solo, mute, info, resize, swap, star, trash,
        pencil, headphones, scissors, stereoLink, bars, chevronsRight, chevronsLeft, sidechain, gears, tilt, multiview, lock, unlock,
        piano, dynamics, split, sliders, rows, drive
    };

    juce::Path path (Icon);   // stroke path in a 24x24 box
    void draw (juce::Graphics&, Icon, juce::Rectangle<float> area, juce::Colour, float strokeWidth = 1.6f);
}

/** Shared drawing helpers so every plugin renders surfaces the same way. */
namespace paint
{
    /** Rounded panel with subtle vertical gradient, top sheen and hairline border. */
    void panel (juce::Graphics&, juce::Rectangle<float>, float radius, juce::Colour base, bool raised = true);
    /** Floating translucent "glass" surface for controls that hover over displays. */
    void glass (juce::Graphics&, juce::Rectangle<float>, float radius, juce::Colour tint = {}, float opacity = 0.84f);
    /** Recessed well (display areas, meters). */
    void well (juce::Graphics&, juce::Rectangle<float>, float radius);
    /** Soft blurred drop shadow approximated by stacked translucent rounded rects (cheap, no image). */
    void softShadow (juce::Graphics&, juce::Rectangle<float>, float radius, float spread = 10.0f, float alpha = 0.45f);
    /** Glow stroke: draws a path several times with decreasing width/alpha. */
    void glowStroke (juce::Graphics&, const juce::Path&, juce::Colour, float width, float glow = 6.0f);
    /** Grey gradient button face (header buttons, style selector). */
    void greyButton (juce::Graphics&, juce::Rectangle<float>, float radius, bool hover, bool down, bool on = false);
    /** Pill-shaped grip with a centre dash (band handles, fader caps). */
    void pillHandle (juce::Graphics&, juce::Rectangle<float>, bool hover, bool active = false);
    /** Matte grey knob disc with a white crescent pointer at `angle` (radians, 0 = 12 o'clock). */
    void knobDisc (juce::Graphics&, juce::Point<float> centre, float radius, float angle, bool hover);
    /** Modulation connector dot (ring + core). */
    void connectorDot (juce::Graphics&, juce::Point<float> centre, float radius, juce::Colour, bool hover = false);
    /** Soft blurred "light trail" along a path (for modulation connections). */
    void lightTrail (juce::Graphics&, const juce::Path&, juce::Colour, float width);

    /** A 1px line that fades in and out at its ends (the signature "lines never stop abruptly" look).
        `fade` = fraction of the length used for each fade (0..0.5). Works for any direction. */
    void fadedLine (juce::Graphics&, juce::Point<float> from, juce::Point<float> to, juce::Colour, float thickness = 1.0f, float fade = 0.2f);
    /** Footer tray: dark bar with rounded upper corners and a faded edge light. */
    void tray (juce::Graphics&, juce::Rectangle<float> bounds, float cornerRadius = 18.0f);

    // ---- silk style (Theme::Style::silk)
    /** A softly lifted tab: menus and small buttons on smoked glass. With a tint it is lit in that colour (on). */
    void liftedTab (juce::Graphics&, juce::Rectangle<float>, float radius, bool hover, juce::Colour tint = {});
    /** Small filled triangle pointing down (opens a menu). */
    void menuArrow (juce::Graphics&, juce::Point<float> centre, juce::Colour, float width = 6.4f);
    /** Floating panel of the silk style (popovers): soft shadow, almost opaque smoked fill, an edge lit from above. */
    void smokedPanel (juce::Graphics&, juce::Rectangle<float>, float radius);
    /** Slim dark fader cap with a light dash. */
    void silkCap (juce::Graphics&, juce::Rectangle<float>, bool hover);

    /** True if every edge of `area` (coordinates of `c`, which is being painted with `g`) falls on a whole pixel of the window:
        a picture of just that many pixels can then be put together from pieces without a seam between them. */
    bool onPixelGrid (juce::Graphics& g, const juce::Component& c, juce::Rectangle<float> area);
    /** Add this to the place (in the window's pixels) of an image that is to be copied pixel by pixel. JUCE's own renderer (Linux)
        copies one that starts on a pixel or a hair after it, but blends all of it with its neighbours if a rounding error puts it
        a hair before. Nothing on the Mac. */
   #if JUCE_MAC
    inline constexpr float pastThePixel = 0.0f;
   #else
    inline constexpr float pastThePixel = 0.5f / 256.0f;
   #endif

    /** Draws an image inside a path, e.g. a blurred background inside a pane's outline. The image has to cover the path: it is
        not repeated. (Graphics::fillPath with an image fill looks the same but costs several times as much on macOS.) */
    void fillPathWithImage (juce::Graphics&, const juce::Path&, const juce::Image&, const juce::AffineTransform& placed, float opacity = 1.0f);

    /** Draw text with ST caption style (uppercase, tracked; as written in the silk style). */
    void caption (juce::Graphics&, const juce::String&, juce::Rectangle<float>, juce::Colour, juce::Justification = juce::Justification::centred, float height = 10.5f);
}

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();

    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;

    // Popup menus
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                            bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                            const juce::String& shortcutKeyText, const juce::Drawable* icon,
                            const juce::Colour* textColour) override;
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>&, const juce::String&) override;
    juce::Font getPopupMenuFont() override;
    int getPopupMenuBorderSize() override { return 6; }
    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardMenuItemHeight,
                                    int& idealWidth, int& idealHeight) override;

    // Combo boxes
    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown, int buttonX, int buttonY,
                       int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    // Buttons
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;

    // Text editors / labels
    void fillTextEditorBackground (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    juce::Font getLabelFont (juce::Label&) override;

    // Tooltips
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;

    // Misc
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height, bool isScrollbarVertical,
                        int thumbStartPosition, int thumbSize, bool isMouseOver, bool isMouseDown) override;
    void drawCornerResizer (juce::Graphics&, int w, int h, bool isMouseOver, bool isMouseDragging) override;
    void drawAlertBox (juce::Graphics&, juce::AlertWindow&, const juce::Rectangle<int>& textArea, juce::TextLayout&) override;
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowFont() override;
};

} // namespace st
