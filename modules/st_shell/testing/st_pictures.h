// For tests that compare what a window keeps with the same drawn anew: shows where two pictures differ. Test tools only.
#pragma once

namespace st::testing
{

/** Writes the spot around `at` of both pictures and their difference (six times as strong, around grey) next to each other,
    enlarged, into the folder that the environment variable ST_TEST_PICTURES names; the Windows and Linux builds set it to
    test-results/differences. Does nothing without it; each spot once, 40 pictures at most. */
inline void saveDifference (const juce::Image& kept, const juce::Image& anew, juce::Point<int> at, const juce::String& what)
{
    static int count = 0;
    static juce::Array<juce::Point<int>> seen;
    const auto folder = juce::SystemStats::getEnvironmentVariable ("ST_TEST_PICTURES", {});
    if (folder.isEmpty() || count >= 40 || ! seen.addIfNotAlreadyThere (at)) return;
    constexpr int w = 60, h = 40, zoom = 8, gap = 10;
    const auto spot = juce::Rectangle<int> (w, h).withCentre (at).constrainedWithin (kept.getBounds());
    juce::Image out (juce::Image::ARGB, 3 * w * zoom + 2 * gap, h * zoom, true, juce::SoftwareImageType());
    for (int y = 0; y < h * zoom; ++y)
        for (int x = 0; x < w * zoom; ++x)
        {
            const auto p = spot.getPosition() + juce::Point<int> (x / zoom, y / zoom);
            const auto a = kept.getPixelAt (p.x, p.y), b = anew.getPixelAt (p.x, p.y);
            auto apart = [] (int u, int v) { return (juce::uint8) juce::jlimit (0, 255, 128 + 6 * (u - v)); };
            out.setPixelAt (x, y, a.withAlpha (1.0f));
            out.setPixelAt (x + w * zoom + gap, y, b.withAlpha (1.0f));
            out.setPixelAt (x + 2 * (w * zoom + gap), y, juce::Colour (apart (a.getRed(), b.getRed()), apart (a.getGreen(), b.getGreen()), apart (a.getBlue(), b.getBlue())));
        }
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (folder)
                          .getChildFile (juce::String (++count).paddedLeft ('0', 2) + " " + juce::File::createLegalFileName (what).substring (0, 90).trim() + " " + juce::String (at.x) + " " + juce::String (at.y) + ".png");
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    juce::FileOutputStream stream (file);
    if (stream.openedOk()) juce::PNGImageFormat().writeImageToStream (out, stream);
}

/** True if no pixel differs by more than a shift of a fraction of a pixel explains: about half of what the pixels around it
    span. (Rounding was seen to reach 0.4 of that; one whole pixel aside, or another text, gives 0.9 and more. What is as faint
    as 8 of 255 does not count, and thin letters or lines in a slightly different shade pass: the Mac finds those.)
    `except`: places that are not looked at. */
inline bool apartByAFraction (const juce::Image& kept, const juce::Image& anew, const juce::RectangleList<int>& except = {})
{
    constexpr int faint = 8;
    constexpr float part = 0.55f;
    if (kept.getBounds() != anew.getBounds()) return false;
    const juce::Image::BitmapData a (kept, juce::Image::BitmapData::readOnly), b (anew, juce::Image::BitmapData::readOnly);
    if (a.pixelStride != b.pixelStride) return false;
    for (int y = 0; y < a.height; ++y)
        for (int x = 0; x < a.width; ++x)
        {
            const auto *p = a.getPixelPointer (x, y), *q = b.getPixelPointer (x, y);
            for (int c = 0; c < a.pixelStride; ++c)
            {
                const int apart = std::abs ((int) p[c] - (int) q[c]);
                if (apart <= faint || except.containsPoint (x, y)) continue;
                int least = 255, most = 0;
                for (int v = juce::jmax (0, y - 1); v <= juce::jmin (a.height - 1, y + 1); ++v)
                    for (int u = juce::jmax (0, x - 1); u <= juce::jmin (a.width - 1, x + 1); ++u)
                    {
                        const int beside = b.getPixelPointer (u, v)[c];
                        least = juce::jmin (least, beside);
                        most = juce::jmax (most, beside);
                    }
                if ((float) (apart - faint) > part * (float) (most - least)) return false;
            }
        }
    return true;
}

/** True if two pictures of the same thing are the same but for rounding; `count` = how many values are further apart than the
    test allows anywhere. On the Mac there may be none. The other renderers place edges in steps of 1/256 of a pixel and single
    letters in steps of a quarter of one, counted from the picture's corner: in a kept picture some fall to the other side of a
    step. (What is out of date differs by more, and on the Mac as well.) */
inline bool onlyRounding (int count, const juce::Image& kept, const juce::Image& anew, const juce::RectangleList<int>& except = {})
{
   #if JUCE_MAC
    juce::ignoreUnused (kept, anew, except);
    return count == 0;
   #else
    return count == 0 || apartByAFraction (kept, anew, except);
   #endif
}

} // namespace st::testing
