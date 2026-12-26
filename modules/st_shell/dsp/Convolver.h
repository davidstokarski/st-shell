#pragma once

#include "../core/RealFft.h"

#include <array>
#include <atomic>
#include <memory>
#include <vector>

/*  PartitionedConvolver — partitioned FFT convolution (overlap-save) for 1–2 channels,
    with impulse responses that can be replaced while audio runs.

      - Routing: `mono` (one IR applied to every channel), `diagonal` (one IR per channel), `midSide` (one for the
        middle, one for the sides; stereo only) or `matrix` (true-stereo 2x2: out0 = in0*h00 + in1*h01,
        out1 = in0*h10 + in1*h11; for cross-feed filters, true-stereo IRs, mid/side and left/right at once).
      - Latency: `partitionSize` samples, or none (Timing::immediate): the first taps then run sample by
        sample, the ones up to partitionSize in small partitions, the rest as before. Same sound, sooner.
      - IRs are written from ONE non-audio thread (`writeImpulseResponses`): their spectra are built
        in a free slot and published lock-free; the audio thread picks them up at its next partition
        boundary and cross-fades old → new over one partition, so IR changes never click.
      - Before any IR is published the convolver passes audio through (delayed by the latency).

    Threading: prepare() on the message thread with audio and the writer stopped. process() on the
    audio thread (allocation- and lock-free). writeImpulseResponses() on one writer thread. */

namespace st::dsp
{

/** For convolutions of your own: sum += x[0] * h[0] + x[1] * h[1] + ... for `count` pairs of spectra. Each one is `size`
    real parts followed by `size` imaginary parts, as RealFft packs them (size = half its length, a multiple of 4). */
void addSpectra (float* sum, const float* const* x, const float* const* h, int count, int size) noexcept;

class PartitionedConvolver
{
public:
    enum class Routing { mono, diagonal, midSide, matrix };
    enum class Timing { onePartition, immediate };

    PartitionedConvolver();
    ~PartitionedConvolver();

    /** partitionSize must be a power of two (e.g. 64..4096). maxIrs = 1 (mono), 2 (diagonal) or 4 (matrix). */
    void prepare (int partitionSize, int maxIrLength, int numChannels, int maxIrs = 4, Timing = Timing::onePartition);
    void reset() noexcept;

    int getLatencySamples() const noexcept { return latency; }
    int getPartitionSize() const noexcept { return P; }
    int getMaxIrLength() const noexcept { return maxLength; }
    bool isPrepared() const noexcept { return P > 0; }
    int getNumChannels() const noexcept { return numCh; }

    /** Writer thread. `irs` holds 1 (mono), 2 (diagonal: ch0, ch1; midSide: mid, side) or 4 (matrix: h00, h01, h10, h11)
        pointers to `length` samples each (length is clipped to getMaxIrLength()). */
    void writeImpulseResponses (Routing, const float* const* irs, int length);

    /** Audio thread: processes in place. */
    void process (float* const* channels, int numChannels, int numSamples) noexcept;

private:
    static constexpr int kSmall = 128;        // smallest FFT stage partition
    static constexpr int kMostDirect = 128;   // an IR up to this long runs sample by sample as a whole
    static constexpr int kMaxStageSize = 4096;
    static constexpr int kMaxStages = 6;

    /** Taps [firstTap, firstTap + parts * size) as `parts` partitions; what it puts out is due one partition later,
        which is in time for firstTap = size, and late by one partition for firstTap = 0. */
    struct Stage
    {
        int size = 0, firstTap = 0, parts = 0, head = 0, fill = 0;
        std::unique_ptr<RealFft> fft, writerFft;
        std::array<std::vector<float>, 2> in, out, outOld;   // in: sliding window of 2 * size
        std::array<std::vector<float>, 2> fdl;               // [part][re, im] ring per input channel
        std::array<std::vector<float>, 2> hist;              // raw input history for waking skipped small stages
        std::array<std::vector<float>, 2> acc;
        std::vector<float> time;
        bool fdlWarm = true, outNonZero = false, outOldNonZero = false;
        int histPos = 0;

        void prepare (int partition, int first, int numParts, int channels);
        void reset() noexcept;
    };
    struct Slot
    {
        Routing routing = Routing::mono;
        int numIrs = 0;
        int firstStart = 0, firstLen = 0;                           // active non-zero tap span inside [0, direct)
        std::array<int, kMaxStages> used {};                        // partitions in use, per stage
        std::array<uint64_t, kMaxStages> activeMask {};             // bit p set if partition p has L1 >= 2e-8
        std::array<bool, kMaxStages> stageActive {};                // true if any partition in stage is non-zero
        std::array<std::vector<float>, kMaxStages> spectra;         // per stage: [ir][part][re, im]
        std::array<std::vector<float>, 4> first;                    // the taps that run sample by sample
        std::array<std::vector<float>, 4> firstRev;                 // reversed active first taps [firstStart..firstStart+firstLen)
    };

    int P = 0, latency = 0, maxLength = 0, numCh = 0, maxIrCount = 1, direct = 0, numStages = 0, step = 0;
    std::array<Stage, kMaxStages> stages;                           // [0] P, [1] 256 (optional), [2] 64 (optional)
    std::array<Slot, 4> slots;
    std::atomic<int> shared { 2 };
    int writerSlot = 3, activeSlot = 0, prevSlot = 1;
    static constexpr int kFresh = 4;

    // audio state
    int fill = 0;                                          // samples into the current partition of P
    bool fading = false;
    std::array<std::vector<float>, 2> past;                // input for the first taps, in a row
    int pastAt = 0;
    std::vector<float> fadeWork, directTmp;
    std::array<std::vector<float>, 2> middle;              // midSide: the input of the first taps as mid and side

    std::vector<float> writerWork;

    void boundary() noexcept;
    void run (int stage) noexcept;
    void warmStageFdl (int stage) noexcept;
    bool produce (int stage, const Slot&, std::array<std::vector<float>, 2>& dest) noexcept;
    void gather (float* const* dest, int numChannels, int numSamples, bool old) noexcept;
    void firstTaps (const Slot&, float* const* dest, int numChannels, int numSamples) noexcept;

    JUCE_DECLARE_NON_COPYABLE (PartitionedConvolver)
};

} // namespace st::dsp
