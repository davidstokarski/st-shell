#pragma once

namespace st
{
namespace trails_detail
{
    /** In-place box blur of one line of premultiplied ARGB pixels (outside the line counts as transparent). */
    inline void blurLine (juce::uint8* p, int n, int step, int r, std::vector<juce::uint8>& src)
    {
        src.resize ((size_t) n * 4);
        for (int i = 0; i < n; ++i)
            std::memcpy (&src[(size_t) i * 4], p + (size_t) i * (size_t) step, 4);

        int sum[4] = { 0, 0, 0, 0 };
        const int win = 2 * r + 1;
        for (int k = 0; k <= r && k < n; ++k)
            for (int c = 0; c < 4; ++c)
                sum[c] += src[(size_t) k * 4 + (size_t) c];

        for (int i = 0; i < n; ++i)
        {
            auto* out = p + (size_t) i * (size_t) step;
            for (int c = 0; c < 4; ++c)
                out[c] = (juce::uint8) (sum[c] / win);

            const int add = i + r + 1, rem = i - r;
            if (add < n) for (int c = 0; c < 4; ++c) sum[c] += src[(size_t) add * 4 + (size_t) c];
            if (rem >= 0) for (int c = 0; c < 4; ++c) sum[c] -= src[(size_t) rem * 4 + (size_t) c];
        }
    }

    inline void boxBlur (juce::Image& img, int radius, int passes)
    {
        juce::Image::BitmapData d (img, juce::Image::BitmapData::readWrite);
        if (d.pixelFormat != juce::Image::ARGB)
            return;

        std::vector<juce::uint8> scratch;
        for (int pass = 0; pass < passes; ++pass)
        {
            for (int y = 0; y < d.height; ++y)
                blurLine (d.getLinePointer (y), d.width, d.pixelStride, radius, scratch);
            for (int x = 0; x < d.width; ++x)
                blurLine (d.getPixelPointer (x, 0), d.height, d.lineStride, radius, scratch);
        }
    }
}
} // namespace st
