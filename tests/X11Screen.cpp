#include "X11Screen.h"

#include <algorithm>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>

namespace x11
{
/** A connection of our own, apart from JUCE's. */
static Display* display()
{
    static Display* d = XOpenDisplay (nullptr);
    return d;
}

Area areaOf (unsigned long window)
{
    Area a;
    XWindowAttributes attributes {};
    Window child = 0;
    if (display() == nullptr || XGetWindowAttributes (display(), window, &attributes) == 0) return a;
    XTranslateCoordinates (display(), window, DefaultRootWindow (display()), 0, 0, &a.x, &a.y, &child);
    a.w = attributes.width;
    a.h = attributes.height;
    return a;
}

Area screen()
{
    if (display() == nullptr) return {};
    const int s = DefaultScreen (display());
    return { 0, 0, DisplayWidth (display(), s), DisplayHeight (display(), s) };
}

std::vector<uint32_t> grab (Area& area)
{
    const auto all = screen();
    const int right = std::min (area.x + area.w, all.w), bottom = std::min (area.y + area.h, all.h);
    area.x = std::max (0, area.x);
    area.y = std::max (0, area.y);
    area.w = right - area.x;
    area.h = bottom - area.y;
    if (area.w <= 0 || area.h <= 0) return {};

    auto* image = XGetImage (display(), DefaultRootWindow (display()), area.x, area.y, (unsigned) area.w, (unsigned) area.h, AllPlanes, ZPixmap);
    if (image == nullptr) return {};
    std::vector<uint32_t> pixels ((size_t) area.w * (size_t) area.h);
    for (int y = 0; y < area.h; ++y)
        for (int x = 0; x < area.w; ++x)   // (a 24-bit screen: red, green, blue from the top)
            pixels[(size_t) y * (size_t) area.w + (size_t) x] = 0xff000000u | (uint32_t) (XGetPixel (image, x, y) & 0xffffff);
    XDestroyImage (image);
    return pixels;
}

int visibleWindows()
{
    if (display() == nullptr) return 0;
    Window root = 0, parent = 0, *children = nullptr;
    unsigned int count = 0;
    int visible = 0;
    if (XQueryTree (display(), DefaultRootWindow (display()), &root, &parent, &children, &count) == 0) return 0;
    for (unsigned int i = 0; i < count; ++i)
    {
        XWindowAttributes attributes {};
        // (a window manager keeps invisible and tiny windows of its own)
        if (XGetWindowAttributes (display(), children[i], &attributes) != 0 && attributes.map_state == IsViewable
            && attributes.c_class == InputOutput && attributes.width > 20 && attributes.height > 20) ++visible;
    }
    if (children != nullptr) XFree (children);
    return visible;
}

void moveMouse (int x, int y)
{
    if (display() == nullptr) return;
    XTestFakeMotionEvent (display(), -1, x, y, CurrentTime);
    XSync (display(), False);
}

void mouseButton (bool down)
{
    if (display() == nullptr) return;
    XTestFakeButtonEvent (display(), 1, down ? True : False, CurrentTime);
    XSync (display(), False);
}
} // namespace x11
