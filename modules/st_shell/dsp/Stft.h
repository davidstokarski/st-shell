#pragma once

#include "../core/RealFft.h"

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
      - Extra outputs (any number, processSplit() only): spectra a callback fills itself, e.g. the loud bins of one band, and
        gets back as sound beside the main channels, at the same moment. One that no callback fills costs next to nothing.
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

    void prepare (int fftOrder, int numMainChannels, int numSideChannels = 0, int numExtraOutputs = 0);
    /** Clears the history. framePhase (samples, any value; taken modulo the hop) brings the first frame that much
        sooner, so frames fall where they did for a signal that used to arrive that much later. */
    void reset (int framePhase = 0) noexcept;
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

    /** Split-complex access (for processSplit()): packed RealFft layout — re[0] = DC, im[0] = Nyquist,
        re[k]/im[k] for k = 1 .. N/2 - 1 (no interleave / deinterleave roundtrip). */
    float* getSplitRe (int mainChannel) noexcept { return mainWork[(size_t) mainChannel].data(); }
    float* getSplitIm (int mainChannel) noexcept { return mainWork[(size_t) mainChannel].data() + N / 2; }
    void getSideSplit (int sideChannel, const float*& re, const float*& im) noexcept
    {
        const auto s = (size_t) sideChannel;
        if (sideSharedMain && sideChannel < numMain)
        {
            re = mainWork[s].data();
            im = mainWork[s].data() + N / 2;
            return;
        }
        if (! sideReady[s]) { analyseSplit (sideIn[s], sideWork[s]); sideReady[s] = true; }
        re = sideWork[s].data();
        im = sideWork[s].data() + N / 2;
    }
    /** Callback: the spectrum of an extra output for this frame, empty at first (packed as above). Asking for it makes it sound. */
    void getExtraSplit (int extra, float*& re, float*& im) noexcept
    {
        auto& e = extras[(size_t) extra];
        if (! e.filled) { std::fill (e.work.begin(), e.work.end(), 0.0f); e.filled = true; }
        re = e.work.data();
        im = e.work.data() + N / 2;
    }

    /** Processes numSamples in place. `side` may be null when there are no side channels (silence is used
        for missing ones). onFrame (StftProcessor&) is called once per hop with fresh spectra. */
    template <typename FrameFn>
    void process (float* const* io, int numChannels, const float* const* side, int numSide, int numSamples, FrameFn&& onFrame) noexcept
    {
        const int nc = std::min (numChannels, numMain);
        if (wasSharedMain)
        {
            for (int c = 0; c < nc; ++c) sideIn[(size_t) c] = mainIn[(size_t) c];
            wasSharedMain = false;
        }
        sideSharedMain = false;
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
                if (side != nullptr && s < numSide && side[s] != nullptr)
                {
                    std::copy (side[s] + done, side[s] + done + n, sideIn[(size_t) s].data() + at);
                    sideZero[(size_t) s] = false;
                }
                else if (! sideZero[(size_t) s])
                {
                    std::fill (sideIn[(size_t) s].data() + at, sideIn[(size_t) s].data() + at + n, 0.0f);
                }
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

    /** Split-complex variant of process(): eliminates pair interleave/deinterleave on both FFT directions, and when
        `mainEqualsSide01` is true (side[0..nc-1] are bit-identical to io[0..nc-1]) reuses the main forward spectra as
        side[0..nc-1] so two full FFTs per hop are skipped. The callback must read any side spectra before mutating main.
        `extraOut`: one buffer per extra output, or null. */
    template <typename FrameFn>
    void processSplit (float* const* io, int numChannels, const float* const* side, int numSide, int numSamples,
                       bool mainEqualsSide01, FrameFn&& onFrame, float* const* extraOut = nullptr) noexcept
    {
        const int nc = std::min (numChannels, numMain);
        if (wasSharedMain && ! mainEqualsSide01)
        {
            for (int c = 0; c < nc; ++c)
            {
                std::copy (mainIn[(size_t) c].begin(), mainIn[(size_t) c].end(), sideIn[(size_t) c].begin());
                sideZero[(size_t) c] = false;
            }
        }
        wasSharedMain = mainEqualsSide01;
        sideSharedMain = mainEqualsSide01;

        for (int done = 0; done < numSamples;)
        {
            const int n = std::min (numSamples - done, N / 4 - hopCount), at = writePos;
            for (int c = 0; c < nc; ++c)
            {
                float* x = io[c] + done;
                float* out = mainOut[(size_t) c].data() + at;
                std::copy (x, x + n, mainIn[(size_t) c].data() + at);
                std::copy (out, out + n, x);
                std::fill (out, out + n, 0.0f);
            }
            for (size_t x = 0; x < extras.size(); ++x)
            {
                auto& e = extras[x];
                float* to = extraOut != nullptr ? extraOut[x] : nullptr;
                if (e.hopsLeft > 0)
                {
                    float* out = e.ring.data() + at;
                    if (to != nullptr) std::copy (out, out + n, to + done);
                    std::fill (out, out + n, 0.0f);
                }
                else if (to != nullptr) std::fill (to + done, to + done + n, 0.0f);
            }
            const int sStart = mainEqualsSide01 ? nc : 0;
            for (int s = sStart; s < numSideCh; ++s)
            {
                if (side != nullptr && s < numSide && side[s] != nullptr)
                {
                    std::copy (side[s] + done, side[s] + done + n, sideIn[(size_t) s].data() + at);
                    sideZero[(size_t) s] = false;
                }
                else if (! sideZero[(size_t) s])
                {
                    std::fill (sideIn[(size_t) s].data() + at, sideIn[(size_t) s].data() + at + n, 0.0f);
                }
            }

            done += n;
            hopCount += n;
            writePos = (writePos + n) & mask;
            if (hopCount == N / 4)
            {
                hopCount = 0;
                for (int c = 0; c < nc; ++c) analyseSplit (mainIn[(size_t) c], mainWork[(size_t) c]);
                sideReady.fill (false);
                onFrame (*this);
                for (int c = 0; c < nc; ++c) synthesiseSplit (mainWork[(size_t) c], mainOut[(size_t) c]);
                for (auto& e : extras)
                {
                    if (e.filled) { synthesiseSplit (e.work, e.ring); e.hopsLeft = 4; e.filled = false; }   // a frame sounds for four hops
                    else if (e.hopsLeft > 0) --e.hopsLeft;
                }
            }
        }
    }

private:
    std::unique_ptr<RealFft> fft;
    int N = 0, mask = 0, numMain = 0, numSideCh = 0, writePos = 0, hopCount = 0;
    float sineNorm = 1.0f;
    std::vector<float> analysisWindow, synthWindow, frame;
    std::vector<float> analysisWinEven, analysisWinOdd, synthWinEven, synthWinOdd;
    std::vector<std::vector<float>> mainIn, mainOut, sideIn, mainWork, sideWork;
    std::array<bool, 4> sideReady {}, sideZero {};
    struct Extra { std::vector<float> work, ring; int hopsLeft = 0; bool filled = false; };
    std::vector<Extra> extras;
    bool wasSharedMain = false, sideSharedMain = false;

    void windowIn (const std::vector<float>& ring) noexcept;
    void overlapOut (std::vector<float>& ring) noexcept;
    void analyse (const std::vector<float>& ring, std::vector<float>& spectrum) noexcept;
    void synthesise (const std::vector<float>& spectrum, std::vector<float>& ring) noexcept;
    void analyseSplit (const std::vector<float>& ring, std::vector<float>& spectrum) noexcept;
    void synthesiseSplit (const std::vector<float>& spectrum, std::vector<float>& ring) noexcept;
};

} // namespace st::dsp
