#pragma once

#include <algorithm>
#include <vector>

namespace st::dsp
{

/** Multichannel integer delay line, used for dry-path latency compensation.
    prepare() allocates; everything else is real-time safe.
    setDelay() may be called from the audio thread at any time; the change is
    instantaneous (no interpolation) — latency changes are expected to coincide with
    a host latency change, where a discontinuity is unavoidable anyway. */
class DelayLine
{
public:
    void prepare (int numChannels, int maxDelaySamples)
    {
        numCh = std::max (1, numChannels);
        maxDelay = std::max (0, maxDelaySamples);
        size = 1;
        while (size < maxDelay + 1)
            size <<= 1;
        mask = size - 1;
        data.assign ((size_t) (numCh * size), 0.0f);
        writePos = 0;
        delay = std::min (delay, maxDelay);
    }

    void reset() noexcept
    {
        std::fill (data.begin(), data.end(), 0.0f);
        writePos = 0;
    }

    /** Clamped to [0, maxDelaySamples]. */
    void setDelay (int samples) noexcept { delay = std::clamp (samples, 0, maxDelay); }
    int getDelay() const noexcept        { return delay; }
    int getMaxDelay() const noexcept     { return maxDelay; }

    /** Processes all channels in place (channels beyond prepare()'s count are untouched). */
    void process (juce::AudioBuffer<float>& buffer, int numSamples) noexcept
    {
        if (data.empty())
            return;
        const int chans = std::min (numCh, buffer.getNumChannels());
        for (int ch = 0; ch < chans; ++ch)
            processChannel (ch, buffer.getWritePointer (ch), numSamples);
        writePos = (writePos + numSamples) & mask;
    }

    /** Processes one channel; call for every channel, then advance(numSamples) once. */
    void processChannel (int channel, float* samples, int numSamples) noexcept
    {
        float* line = data.data() + (size_t) channel * (size_t) size;
        // In pieces no longer than the delay: what comes out of a piece was then written before it.
        const int most = delay > 0 ? std::min (delay, kPiece) : size;
        float fresh[kPiece];
        for (int done = 0, w = writePos; done < numSamples;)
        {
            const int n = std::min (most, numSamples - done);
            float* x = samples + done;
            if (delay == 0)
                write (line, w, x, n);
            else
            {
                std::copy (x, x + n, fresh);
                const int r = (w - delay) & mask, n1 = std::min (n, size - r);
                std::copy (line + r, line + r + n1, x);
                std::copy (line, line + (n - n1), x + n1);
                write (line, w, fresh, n);
            }
            w = (w + n) & mask;
            done += n;
        }
    }

    /** Like processChannel(), but only what goes in: keeps the line up to date while nobody needs what comes out. */
    void feedChannel (int channel, const float* samples, int numSamples) noexcept
    {
        float* line = data.data() + (size_t) channel * (size_t) size;
        const int skip = std::max (0, numSamples - size);
        write (line, (writePos + skip) & mask, samples + skip, numSamples - skip);
    }

    void advance (int numSamples) noexcept { writePos = (writePos + numSamples) & mask; }

private:
    static constexpr int kPiece = 256;

    void write (float* line, int at, const float* x, int n) const noexcept
    {
        const int n1 = std::min (n, size - at);
        std::copy (x, x + n1, line + at);
        std::copy (x + n1, x + n, line);
    }

    std::vector<float> data;
    int numCh = 1, maxDelay = 0, size = 1, mask = 0, writePos = 0, delay = 0;
};

} // namespace st::dsp
