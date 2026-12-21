#pragma once

#include <array>
#include <atomic>
#include <vector>

#include "BlockFilter.h"

namespace st::dsp
{

/** Runtime-switchable oversampler (1x/2x/4x/8x/16x, optionally 32x/64x): a chain of 2x stages, each a linear-phase
    half-band FIR (equiripple, designed by juce::dsp), and a small all-pass that rounds the latency up to a whole sample.

    The result is the same, bit for bit, as juce::dsp::Oversampling with filterHalfBandFIREquiripple, maximum quality and
    integer latency, at a fraction of the CPU: the filters compute sixteen samples side by side. The stages are shared by
    all factors, so a high maximum costs buffers for that factor only once.

    All stages up to the prepared maximum (16x unless prepare() asks for more) are built in prepare(), so switching factor
    on the audio thread never allocates: the history is cleared and the new factor used from the next processUp().

    Threading:
      - prepare(): message thread.
      - setFactorIndex(): any thread (atomic); applied at the next processUp().
      - processUp() / processDown() / reset(): audio thread, always in pairs.
      - getLatencySamples(): any thread (values are fixed after prepare()).
    When the factor changes the caller must report the new latency to the host
    (and re-time dry-path compensation). */
class Oversampler
{
public:
    static constexpr int kNumFactors = 5;      // index i -> 2^i times: the default range, 1x..16x
    static constexpr int kMaxNumFactors = 7;   // with prepare (..., maxFactorIndex = 6): up to 64x

    /** maxFactorIndex: the highest factor to build (4 = 16x, the default; 6 = 64x). Higher factors cost memory
        (buffers of maxBlockSize * factor) and CPU in whatever runs at the oversampled rate. */
    void prepare (double sampleRate, int maxBlockSize, int numChannels, int maxFactorIndex = kNumFactors - 1);
    void reset() noexcept;

    void setFactorIndex (int index) noexcept;                        // 0..max (1x..16x, or ..64x)
    int getMaxFactorIndex() const noexcept { return numFactors - 1; }
    int getFactorIndex() const noexcept { return requestedIndex.load (std::memory_order_relaxed); }
    int getFactor() const noexcept      { return 1 << getFactorIndex(); }
    static int factorForIndex (int index) noexcept { return 1 << index; }

    /** Integer latency (base-rate samples) of the currently requested factor / any factor. */
    int getLatencySamples() const noexcept { return getLatencySamples (getFactorIndex()); }
    int getLatencySamples (int factorIndex) const noexcept;

    double getOversampledRate() const noexcept { return baseRate * getFactor(); }
    int getMaxOversampledBlockSize() const noexcept { return maxBlock * (1 << (numFactors - 1)); }

    /** Upsamples (numSamples = input.getNumSamples()). The returned block (numSamples *
        factor long) is owned by the oversampler and valid until processDown(). At 1x it
        is an internal copy, so the input is never modified. */
    juce::dsp::AudioBlock<float> processUp (const juce::dsp::AudioBlock<const float>& input) noexcept;

    /** Downsamples the block returned by processUp() into output (same length as the
        processUp() input). */
    void processDown (juce::dsp::AudioBlock<float>& output) noexcept;

private:
    /** One direction of one 2x stage. Every second tap of a half-band filter is zero, so it runs on the low rate: the
        symmetric taps on one phase, the centre tap alone (a plain delay) on the other. */
    struct HalfBand
    {
        std::vector<float> pairTaps;                 // the symmetric taps, outermost first (one for both sides)
        float centreTap = 0.5f;
        int order = 0;                               // of the full filter
        int pairHistory = 0, centreDelay = 0;        // samples (low rate) kept for each phase
        int pairCap = 0, centreCap = 0;
        std::vector<std::vector<float>> pairs, centre;   // per channel: [history][rolling block]
        std::vector<int> pairWrite, centreWrite;

        void prepare (float transitionWidth, float stopbandDb, int numChannels, int maxLowBlock, bool isUp);
        void reset() noexcept;
    };
    struct Stage { HalfBand up, down; };

    /** First-order all-pass fractional delay (Thiran): y[n] = x[n-1] + a (x[n] - y[n-1]). */
    struct Rounding
    {
        bool active = false;
        float coefficient = 0.0f;
        BlockPolePlan plan;
    };

    static void up (HalfBand&, int channel, const float* in, float* out, int numLow) noexcept;
    static void down (HalfBand&, int channel, const float* in, float* out, int numLow) noexcept;

    std::array<Stage, kMaxNumFactors - 1> stages;
    std::array<std::vector<std::vector<float>>, kMaxNumFactors> buffers;   // [stage output: 2^i x][channel]; 0 = the 1x copy
    std::array<std::vector<float*>, kMaxNumFactors> pointers;
    std::array<int, kMaxNumFactors> latencies {};
    std::array<Rounding, kMaxNumFactors> rounding {};
    std::vector<double> roundingState;                   // per channel: allpass state s = x[n-1] - a * y[n-1]
    int numFactors = kNumFactors, numCh = 0;
    std::atomic<int> requestedIndex { 0 };
    int activeIndex = 0;
    double baseRate = 48000.0;
    int maxBlock = 0;
};

} // namespace st::dsp
