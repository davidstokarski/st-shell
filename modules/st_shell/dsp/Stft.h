#pragma once

#include "RealFft.h"

#include <array>
#include <complex>
#include <memory>
#include <vector>

/*  StftProcessor — streaming short-time Fourier transform with weighted overlap-add, for spectral
    processing (spectral dynamics, de-noising, spectral gates...).

      - Frame size N = 2^order, hop N/4, square-root periodic Hann analysis and synthesis windows.
        With no change to the spectra the output is the input delayed by exactly N samples.
      - Main channels (1–2) are analysed, handed to the frame callback (modifiable) and resynthesised.
      - Side channels (0–4) are analysed only (detectors: dry input, side chain...), and only those
        a callback asks for.
      - Spectra hold N/2 + 1 bins (DC..Nyquist). A sine of amplitude A centred on a bin reads
        |X| = A * getSineNormalisation()^-1, i.e. multiply |X| by getSineNormalisation() for amplitude.

    Threading: prepare() on the message thread (allocates). process() on the audio thread,
    allocation- and lock-free; the callback runs on the audio thread once per hop. */

namespace st::dsp
{

class StftProcessor
{
public:
    using Cpx = std::complex<float>;

    StftProcessor();
    ~StftProcessor();

    void prepare (int fftOrder, int numMainChannels, int numSideChannels = 0);
    void reset() noexcept;
    /** Frees everything (isPrepared() becomes false). Message thread. */
    void release();

    bool isPrepared() const noexcept { return N > 0; }
    int getFftSize() const noexcept { return N; }
    int getHopSize() const noexcept { return N / 4; }
    int getNumBins() const noexcept { return N / 2 + 1; }
    int getLatencySamples() const noexcept { return N; }
    /** |X_k| * this = amplitude of a sine centred on bin k. */
    float getSineNormalisation() const noexcept { return sineNorm; }

    /** Frame callback access (valid inside the callback). */
    Cpx* getSpectrum (int mainChannel) noexcept { return reinterpret_cast<Cpx*> (mainWork[(size_t) mainChannel].data()); }
    const Cpx* getSideSpectrum (int sideChannel) noexcept
    {
        const auto s = (size_t) sideChannel;
        if (! sideReady[s]) { analyse (sideIn[s], sideWork[s]); sideReady[s] = true; }
        return reinterpret_cast<const Cpx*> (sideWork[s].data());
    }

    /** Processes numSamples in place. `side` may be null when there are no side channels (silence is used
        for missing ones). onFrame (StftProcessor&) is called once per hop with fresh spectra. */
    template <typename FrameFn>
    void process (float* const* io, int numChannels, const float* const* side, int numSide, int numSamples, FrameFn&& onFrame) noexcept
    {
        const int nc = std::min (numChannels, numMain);
        for (int done = 0; done < numSamples;)
        {
            // hops are a quarter of the ring, so a piece never wraps around its end
            const int n = std::min (numSamples - done, N / 4 - hopCount), at = writePos;
            for (int c = 0; c < nc; ++c)
            {
                float* x = io[c] + done;
                float* out = mainOut[(size_t) c].data() + at;
                std::copy (x, x + n, mainIn[(size_t) c].data() + at);
                std::copy (out, out + n, x);
                std::fill (out, out + n, 0.0f);
            }
            for (int s = 0; s < numSideCh; ++s)
            {
                float* in = sideIn[(size_t) s].data() + at;
                if (side != nullptr && s < numSide && side[s] != nullptr) std::copy (side[s] + done, side[s] + done + n, in);
                else                                                     std::fill (in, in + n, 0.0f);
            }

            done += n;
            hopCount += n;
            writePos = (writePos + n) & mask;
            if (hopCount == N / 4)
            {
                hopCount = 0;
                for (int c = 0; c < nc; ++c) analyse (mainIn[(size_t) c], mainWork[(size_t) c]);
                sideReady.fill (false);
                onFrame (*this);
                for (int c = 0; c < nc; ++c) synthesise (mainWork[(size_t) c], mainOut[(size_t) c]);
            }
        }
    }

private:
    std::unique_ptr<RealFft> fft;
    int N = 0, mask = 0, numMain = 0, numSideCh = 0, writePos = 0, hopCount = 0;
    float sineNorm = 1.0f;
    std::vector<float> window, frame;
    std::vector<std::vector<float>> mainIn, mainOut, sideIn, mainWork, sideWork;
    std::array<bool, 4> sideReady {};

    void analyse (const std::vector<float>& ring, std::vector<float>& spectrum) noexcept;
    void synthesise (const std::vector<float>& spectrum, std::vector<float>& ring) noexcept;
};

} // namespace st::dsp
