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

    /** The same with N / 2 + 1 bins as (re, im) pairs: DC .. Nyquist. */
    void forwardPairs (const float* time, float* bins) noexcept;
    void inversePairs (const float* bins, float* time) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    int N = 0, order = 0;
    std::vector<float> re2, im2;   // for the forms with pairs
};

} // namespace st::dsp
