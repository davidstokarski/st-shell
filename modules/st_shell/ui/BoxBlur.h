#pragma once

namespace st
{
namespace trails_detail
{
    /** Box blur of an ARGB image in place, `passes` times in both directions (outside the image counts as transparent;
        2 * radius + 1 < 256). A whole row at a time in both directions, so the compiler can work on many pixels at once. */
    inline void boxBlur (juce::Image& img, int radius, int passes)
    {
        juce::Image::BitmapData d (img, juce::Image::BitmapData::readWrite);
        if (d.pixelFormat != juce::Image::ARGB || radius < 1 || d.pixelStride != 4)
            return;

        using juce::uint8;
        using juce::uint32;
        const int w = d.width, h = d.height, r = radius, bytes = w * 4;
        // sum / (2 r + 1), rounded down: exact for every sum of that many bytes
        const uint32 share = (1u << 24) / (uint32) (2 * r + 1) + 1u;

        std::vector<uint8> row ((size_t) (w + 2 * r + 1) * 4);            // one row with r empty pixels before and r + 1 behind
        std::vector<uint8> kept ((size_t) (r + 1) * (size_t) bytes);      // the last r + 1 rows as they were
        std::vector<uint32> sums ((size_t) bytes);

        for (int pass = 0; pass < passes; ++pass)
        {
            for (int y = 0; y < h; ++y)
            {
                uint8* const out = d.getLinePointer (y);
                std::memcpy (row.data() + r * 4, out, (size_t) bytes);
                const uint8* const in = row.data();
                uint32 s0 = 0, s1 = 0, s2 = 0, s3 = 0;
                for (int k = 0; k <= 2 * r; ++k) { s0 += in[4 * k]; s1 += in[4 * k + 1]; s2 += in[4 * k + 2]; s3 += in[4 * k + 3]; }
                for (int x = 0; x < w; ++x)
                {
                    uint8* const o = out + 4 * x;
                    o[0] = (uint8) ((s0 * share) >> 24); o[1] = (uint8) ((s1 * share) >> 24);
                    o[2] = (uint8) ((s2 * share) >> 24); o[3] = (uint8) ((s3 * share) >> 24);
                    const uint8* const gone = in + 4 * x;
                    const uint8* const next = gone + 4 * (2 * r + 1);
                    s0 += next[0]; s1 += next[1]; s2 += next[2]; s3 += next[3];
                    s0 -= gone[0]; s1 -= gone[1]; s2 -= gone[2]; s3 -= gone[3];
                }
            }

            std::fill (sums.begin(), sums.end(), 0u);
            for (int y = 0; y <= r && y < h; ++y)
            {
                const uint8* const in = d.getLinePointer (y);
                for (int i = 0; i < bytes; ++i) sums[(size_t) i] += in[i];
            }
            for (int y = 0; y < h; ++y)
            {
                uint8* const out = d.getLinePointer (y);
                uint32* const s = sums.data();
                std::memcpy (kept.data() + (size_t) (y % (r + 1)) * (size_t) bytes, out, (size_t) bytes);
                for (int i = 0; i < bytes; ++i) out[i] = (uint8) ((s[i] * share) >> 24);
                if (y + r + 1 < h)
                {
                    const uint8* const next = d.getLinePointer (y + r + 1);
                    for (int i = 0; i < bytes; ++i) s[i] += next[i];
                }
                if (y - r >= 0)
                {
                    const uint8* const gone = kept.data() + (size_t) ((y - r) % (r + 1)) * (size_t) bytes;
                    for (int i = 0; i < bytes; ++i) s[i] -= gone[i];
                }
            }
        }
    }
}
} // namespace st
