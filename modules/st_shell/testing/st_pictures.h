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

/** True if two pictures of the same thing are the same but for rounding; `count` = how many values are further apart than the
    test allows anywhere, `most` = the largest difference. None at all on the Mac. The other renderers place edges and texts in
    steps of 1/256 of a pixel, counted from the picture's corner: some edges fall to the other side of a step in a kept picture,
    a few hundred pixels in a whole window. (What is out of date differs by more, and on the Mac as well.) */
inline bool onlyRounding (int count, int most)
{
   #if JUCE_MAC
    juce::ignoreUnused (most);
    return count == 0;
   #else
    return count == 0 || (count <= 2000 && most <= 32);
   #endif
}

} // namespace st::testing
