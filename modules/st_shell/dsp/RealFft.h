#pragma once

#include <memory>
#include <vector>

namespace st::dsp
{

/** Transform of N real numbers (N a power of two, 32 and up) to N / 2 complex ones and back, for audio-thread work: no
    mirrored half, no interleaving unless asked for, and on a Mac the system's fast path.

    The packed form keeps real and imaginary parts apart: re[k], im[k] for k = 1 .. N/2 - 1, re[0] = DC and im[0] = the
    Nyquist bin (both are real). Scaling: forward() none, inverse() 1 / N.

    One object per thread; creating it allocates, using it doesn't. */
class RealFft
{
public:
    explicit RealFft (int order);
    ~RealFft();

    int getSize() const noexcept { return N; }

    void forward (const float* time, float* re, float* im) noexcept;
    /** re / im are overwritten. */
    void inverse (float* re, float* im, float* time) noexcept;

    /** Unscaled transforms (skip the post-FFT scaling passes where callers can fold the factor into a window or IR).
        Multiply forwardUnscaled output by forwardScale() and inverseUnscaled output by inverseScale() for exact parity. */
    void forwardUnscaled (const float* time, float* re, float* im) noexcept;
    void inverseUnscaled (float* re, float* im, float* time) noexcept;
    /** Inverse unscaled writing only the second half [N/2 .. N-1] (overlap-save convolver); skips half the unpack + copy. */
    void inverseSecondHalfUnscaled (float* re, float* im, float* secondHalf) noexcept;
    /** True when in-place split-complex time-domain layout (even samples in re, odd in im) is supported natively. */
    static constexpr bool supportsSplitTime() noexcept
    {
       #if JUCE_MAC || JUCE_IOS
        return true;
       #else
        return false;
       #endif
    }
    /** In-place split-complex FFT when caller already packed even/odd time samples into re/im (supported if supportsSplitTime()). */
    void forwardSplitUnscaled (float* re, float* im) noexcept;
    void inverseSplitUnscaled (float* re, float* im) noexcept;
    float forwardScale() const noexcept;
    float inverseScale() const noexcept;

    /** The same with N / 2 + 1 bins as (re, im) pairs: DC .. Nyquist. */
    void forwardPairs (const float* time, float* bins) noexcept;
    void inversePairs (const float* bins, float* time) noexcept;
    void forwardPairsUnscaled (const float* time, float* bins) noexcept;
    void inversePairsUnscaled (const float* bins, float* time) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    int N = 0, order = 0;
    std::vector<float> re2, im2;   // for the forms with pairs
};

} // namespace st::dsp
