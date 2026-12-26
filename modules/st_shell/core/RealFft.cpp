#if (JUCE_MAC || JUCE_IOS) && ! ST_FFT_PORTABLE   // ST_FFT_PORTABLE=1: the other systems' path, to test it on a Mac
 #define VIMAGE_H   // vImage isn't needed, and its names clash with JUCE's
 #include <Accelerate/Accelerate.h>
 #undef VIMAGE_H
 #define ST_FFT_VDSP 1
#endif

namespace st::dsp
{

#if ST_FFT_VDSP

struct RealFft::Impl
{
    explicit Impl (int log2) : setup (vDSP_create_fftsetup ((vDSP_Length) log2, kFFTRadix2)) {}
    ~Impl() { vDSP_destroy_fftsetup (setup); }
    FFTSetup setup;
};

RealFft::RealFft (int o) : impl (std::make_unique<Impl> (o)), N (1 << o), order (o), re2 ((size_t) N / 2), im2 ((size_t) N / 2) {}

float RealFft::forwardScale() const noexcept { return 0.5f; }
float RealFft::inverseScale() const noexcept { return 1.0f / (float) N; }

void RealFft::forwardUnscaled (const float* time, float* re, float* im) noexcept
{
    DSPSplitComplex z { re, im };
    vDSP_ctoz (reinterpret_cast<const DSPComplex*> (time), 2, &z, 1, (vDSP_Length) N / 2);
    vDSP_fft_zrip (impl->setup, &z, 1, (vDSP_Length) order, kFFTDirection_Forward);
}

void RealFft::inverseUnscaled (float* re, float* im, float* time) noexcept
{
    DSPSplitComplex z { re, im };
    vDSP_fft_zrip (impl->setup, &z, 1, (vDSP_Length) order, kFFTDirection_Inverse);
    vDSP_ztoc (&z, 1, reinterpret_cast<DSPComplex*> (time), 2, (vDSP_Length) N / 2);
}

void RealFft::inverseSecondHalfUnscaled (float* re, float* im, float* secondHalf) noexcept
{
    DSPSplitComplex z { re, im };
    vDSP_fft_zrip (impl->setup, &z, 1, (vDSP_Length) order, kFFTDirection_Inverse);
   #if defined (__aarch64__)
    const float* ev = re + N / 4;
    const float* od = im + N / 4;
    const int q = N / 4;
    for (int i = 0; i < q; i += 4)
    {
        float32x4x2_t d;
        d.val[0] = vld1q_f32 (ev + i);
        d.val[1] = vld1q_f32 (od + i);
        vst2q_f32 (secondHalf + 2 * i, d);
    }
   #else
    DSPSplitComplex hi { re + N / 4, im + N / 4 };
    vDSP_ztoc (&hi, 1, reinterpret_cast<DSPComplex*> (secondHalf), 2, (vDSP_Length) N / 4);
   #endif
}

void RealFft::forwardSplitUnscaled (float* re, float* im) noexcept
{
    DSPSplitComplex z { re, im };
    vDSP_fft_zrip (impl->setup, &z, 1, (vDSP_Length) order, kFFTDirection_Forward);
}

void RealFft::inverseSplitUnscaled (float* re, float* im) noexcept
{
    DSPSplitComplex z { re, im };
    vDSP_fft_zrip (impl->setup, &z, 1, (vDSP_Length) order, kFFTDirection_Inverse);
}

void RealFft::forward (const float* time, float* re, float* im) noexcept
{
    forwardUnscaled (time, re, im);
    const float half = 0.5f;
    vDSP_vsmul (re, 1, &half, re, 1, (vDSP_Length) N / 2);
    vDSP_vsmul (im, 1, &half, im, 1, (vDSP_Length) N / 2);
}

void RealFft::inverse (float* re, float* im, float* time) noexcept
{
    DSPSplitComplex z { re, im };
    vDSP_fft_zrip (impl->setup, &z, 1, (vDSP_Length) order, kFFTDirection_Inverse);
    const float scale = 1.0f / (float) N;
    vDSP_vsmul (re, 1, &scale, re, 1, (vDSP_Length) N / 2);
    vDSP_vsmul (im, 1, &scale, im, 1, (vDSP_Length) N / 2);
    vDSP_ztoc (&z, 1, reinterpret_cast<DSPComplex*> (time), 2, (vDSP_Length) N / 2);
}

void RealFft::forwardPairsUnscaled (const float* time, float* bins) noexcept
{
    float* re = re2.data();
    float* im = im2.data();
    forwardUnscaled (time, re, im);
    DSPSplitComplex z { re, im };
    vDSP_ztoc (&z, 1, reinterpret_cast<DSPComplex*> (bins), 2, (vDSP_Length) N / 2);
    bins[N] = bins[1];
    bins[1] = 0.0f;
    bins[N + 1] = 0.0f;
}

void RealFft::inversePairsUnscaled (const float* bins, float* time) noexcept
{
    float* re = re2.data();
    float* im = im2.data();
    DSPSplitComplex z { re, im };
    vDSP_ctoz (reinterpret_cast<const DSPComplex*> (bins), 2, &z, 1, (vDSP_Length) N / 2);
    im[0] = bins[N];
    inverseUnscaled (re, im, time);
}

void RealFft::forwardPairs (const float* time, float* bins) noexcept
{
    float* re = re2.data();
    float* im = im2.data();
    forward (time, re, im);
    DSPSplitComplex z { re, im };
    vDSP_ztoc (&z, 1, reinterpret_cast<DSPComplex*> (bins), 2, (vDSP_Length) N / 2);
    bins[N] = bins[1];
    bins[1] = 0.0f;
    bins[N + 1] = 0.0f;
}

void RealFft::inversePairs (const float* bins, float* time) noexcept
{
    float* re = re2.data();
    float* im = im2.data();
    DSPSplitComplex z { re, im };
    vDSP_ctoz (reinterpret_cast<const DSPComplex*> (bins), 2, &z, 1, (vDSP_Length) N / 2);
    im[0] = bins[N];
    inverse (re, im, time);
}

#else

/*  N real samples go in as N / 2 complex ones (even samples real, odd ones imaginary), which halves the work; the spectrum
    is untangled afterwards. The complex transform is a self-sorting radix-4 one on separate real and imaginary parts,
    four butterflies at a time. */
struct RealFft::Impl
{
    explicit Impl (int log2) : M (1 << (log2 - 1)), tempRe ((size_t) M), tempIm ((size_t) M), cosine ((size_t) M / 2 + 4), sine ((size_t) M / 2 + 4)
    {
        jassert (log2 >= 5);
        const double w = juce::MathConstants<double>::twoPi;
        for (int k = 0; k < M / 2 + 4; ++k)
        {
            cosine[(size_t) k] = (float) std::cos (w * k / (2 * M));
            sine[(size_t) k] = (float) std::sin (w * k / (2 * M));
        }
        for (int n = M; n >= 4; n /= 4)
        {
            starts.push_back ((int) twiddles.size());
            const int m = n / 4;
            for (int j = 1; j <= 3; ++j)
                for (bool im : { false, true })
                    for (int p = 0; p < m; ++p) twiddles.push_back ((float) (im ? -std::sin (w * j * p / n) : std::cos (w * j * p / n)));
        }
        passes = (int) starts.size();
        for (int n = M; n > 1; n /= 4) if (n == 2) ++passes;
    }

    /** True: the input belongs into re / im themselves, false: into tempRe / tempIm, for the result to end up in re / im. */
    bool startsInPlace() const noexcept { return passes % 2 == 0; }

    /** Forward transform of M complex numbers, unscaled. Swap re and im for the inverse. */
    void transform (float* re, float* im, float* otherRe, float* otherIm) noexcept
    {
        const float *xr = startsInPlace() ? re : otherRe, *xi = startsInPlace() ? im : otherIm;
        float *yr = startsInPlace() ? otherRe : re, *yi = startsInPlace() ? otherIm : im;
        int n = M, s = 1;
        for (size_t stage = 0; n >= 4; ++stage)
        {
            const float* w = twiddles.data() + starts[stage];
            if (s == 1) firstPass (xr, xi, yr, yi, w);
            else        laterPass (xr, xi, yr, yi, w, n / 4, s);
            n /= 4;
            s *= 4;
            const float *r = yr, *i = yi;
            yr = const_cast<float*> (xr); yi = const_cast<float*> (xi);
            xr = r; xi = i;
        }
        if (n == 2)
            for (int q = 0; q < s; q += 4)
            {
                const auto ar = load4 (xr + q), ai = load4 (xi + q), br = load4 (xr + q + s), bi = load4 (xi + q + s);
                store4 (yr + q, ar + br);       store4 (yi + q, ai + bi);
                store4 (yr + q + s, ar - br);   store4 (yi + q + s, ai - bi);
            }
    }

    static void storeAcross (float* out, Float4 a, Float4 b, Float4 c, Float4 d) noexcept      // a0 b0 c0 d0 a1 b1 ...
    {
       #if defined (ST_SIMD_SSE2)
        _MM_TRANSPOSE4_PS (a.v, b.v, c.v, d.v);
        store4 (out, a); store4 (out + 4, b); store4 (out + 8, c); store4 (out + 12, d);
       #elif defined (__ARM_NEON) || defined (__aarch64__)
        float32x4x4_t v;
        v.val[0] = (float32x4_t) a; v.val[1] = (float32x4_t) b; v.val[2] = (float32x4_t) c; v.val[3] = (float32x4_t) d;
        vst4q_f32 (out, v);
       #else
        for (int i = 0; i < 4; ++i) { out[4 * i] = lane (a, i); out[4 * i + 1] = lane (b, i); out[4 * i + 2] = lane (c, i); out[4 * i + 3] = lane (d, i); }
       #endif
    }

    void firstPass (const float* xr, const float* xi, float* yr, float* yi, const float* w) const noexcept
    {
        const int m = M / 4;
        for (int p = 0; p < m; p += 4)
        {
            const auto ar = load4 (xr + p), ai = load4 (xi + p), br = load4 (xr + p + m), bi = load4 (xi + p + m);
            const auto cr = load4 (xr + p + 2 * m), ci = load4 (xi + p + 2 * m), dr = load4 (xr + p + 3 * m), di = load4 (xi + p + 3 * m);
            const auto sr = ar + cr, si = ai + ci, tr = ar - cr, ti = ai - ci, ur = br + dr, ui = bi + di, vr = br - dr, vi = bi - di;
            const auto w1r = load4 (w + p), w1i = load4 (w + p + m), w2r = load4 (w + p + 2 * m), w2i = load4 (w + p + 3 * m);
            const auto w3r = load4 (w + p + 4 * m), w3i = load4 (w + p + 5 * m);
            const auto r1 = tr + vi, i1 = ti - vr, r2 = sr - ur, i2 = si - ui, r3 = tr - vi, i3 = ti + vr;
            storeAcross (yr + 4 * p, sr + ur, r1 * w1r - i1 * w1i, r2 * w2r - i2 * w2i, r3 * w3r - i3 * w3i);
            storeAcross (yi + 4 * p, si + ui, r1 * w1i + i1 * w1r, r2 * w2i + i2 * w2r, r3 * w3i + i3 * w3r);
        }
    }

    static void laterPass (const float* xr, const float* xi, float* yr, float* yi, const float* w, int m, int s) noexcept
    {
        for (int p = 0; p < m; ++p)
        {
            const float *ar0 = xr + p * s, *ai0 = xi + p * s;
            float *r0 = yr + 4 * p * s, *i0 = yi + 4 * p * s;
            const int step = m * s;
            const auto w1r = four (w[p]), w1i = four (w[p + m]), w2r = four (w[p + 2 * m]), w2i = four (w[p + 3 * m]), w3r = four (w[p + 4 * m]), w3i = four (w[p + 5 * m]);
            for (int q = 0; q < s; q += 4)
            {
                const auto ar = load4 (ar0 + q), ai = load4 (ai0 + q), br = load4 (ar0 + q + step), bi = load4 (ai0 + q + step);
                const auto cr = load4 (ar0 + q + 2 * step), ci = load4 (ai0 + q + 2 * step), dr = load4 (ar0 + q + 3 * step), di = load4 (ai0 + q + 3 * step);
                const auto sr = ar + cr, si = ai + ci, tr = ar - cr, ti = ai - ci, ur = br + dr, ui = bi + di, vr = br - dr, vi = bi - di;
                const auto r1 = tr + vi, i1 = ti - vr, r2 = sr - ur, i2 = si - ui, r3 = tr - vi, i3 = ti + vr;
                store4 (r0 + q, sr + ur);                              store4 (i0 + q, si + ui);
                if (p == 0)     // no turning to do
                {
                    store4 (r0 + q + s, r1);                           store4 (i0 + q + s, i1);
                    store4 (r0 + q + 2 * s, r2);                       store4 (i0 + q + 2 * s, i2);
                    store4 (r0 + q + 3 * s, r3);                       store4 (i0 + q + 3 * s, i3);
                    continue;
                }
                store4 (r0 + q + s, r1 * w1r - i1 * w1i);              store4 (i0 + q + s, r1 * w1i + i1 * w1r);
                store4 (r0 + q + 2 * s, r2 * w2r - i2 * w2i);          store4 (i0 + q + 2 * s, r2 * w2i + i2 * w2r);
                store4 (r0 + q + 3 * s, r3 * w3r - i3 * w3i);          store4 (i0 + q + 3 * s, r3 * w3i + i3 * w3r);
            }
        }
    }

    static Float4 backwards (Float4 x) noexcept { return swapHalves (swapPairs (x)); }

    /** Spectrum of the packed samples -> spectrum of the real ones (k and M - k at a time). */
    void untangle (float* re, float* im) const noexcept
    {
        const float dc = re[0] + im[0], nyquist = re[0] - im[0];
        const auto half = four (0.5f);
        int k = 1;
        for (; k + 3 < M / 2; k += 4)
        {
            const int j = M - k - 3;
            const auto kr = load4 (re + k), ki = load4 (im + k), jr = backwards (load4 (re + j)), ji = backwards (load4 (im + j));
            const auto c = load4 (cosine.data() + k), s = load4 (sine.data() + k);
            const auto er = half * (kr + jr), ei = half * (ki - ji), dr = half * (kr - jr), di = half * (ki + ji);
            const auto a = c * di - s * dr, b = c * dr + s * di;
            store4 (re + k, er + a);               store4 (im + k, ei - b);
            store4 (re + j, backwards (er - a));   store4 (im + j, backwards (-(ei + b)));
        }
        for (; k < M / 2; ++k)
        {
            const int j = M - k;
            const float c = cosine[(size_t) k], s = sine[(size_t) k];
            const float er = 0.5f * (re[k] + re[j]), ei = 0.5f * (im[k] - im[j]), dr = 0.5f * (re[k] - re[j]), di = 0.5f * (im[k] + im[j]);
            const float a = c * di - s * dr, b = c * dr + s * di;
            re[k] = er + a;   im[k] = ei - b;
            re[j] = er - a;   im[j] = -(ei + b);
        }
        im[M / 2] = -im[M / 2];
        re[0] = dc;
        im[0] = nyquist;
    }

    /** The way back, times 2. */
    void tangle (const float* fromRe, const float* fromIm, float* re, float* im) const noexcept
    {
        const float dc = fromRe[0], nyquist = fromIm[0], midRe = fromRe[M / 2], midIm = fromIm[M / 2];
        int k = 1;
        for (; k + 3 < M / 2; k += 4)
        {
            const int j = M - k - 3;
            const auto kr = load4 (fromRe + k), ki = load4 (fromIm + k), jr = backwards (load4 (fromRe + j)), ji = backwards (load4 (fromIm + j));
            const auto c = load4 (cosine.data() + k), s = load4 (sine.data() + k);
            const auto er = kr + jr, ei = ki - ji, dr = kr - jr, di = ki + ji;
            const auto a = c * di + s * dr, b = c * dr - s * di;
            store4 (re + k, er - a);               store4 (im + k, ei + b);
            store4 (re + j, backwards (er + a));   store4 (im + j, backwards (b - ei));
        }
        for (; k < M / 2; ++k)
        {
            const int j = M - k;
            const float c = cosine[(size_t) k], s = sine[(size_t) k];
            const float er = fromRe[k] + fromRe[j], ei = fromIm[k] - fromIm[j], dr = fromRe[k] - fromRe[j], di = fromIm[k] + fromIm[j];
            const float a = c * di + s * dr, b = c * dr - s * di;
            re[k] = er - a;   im[k] = ei + b;
            re[j] = er + a;   im[j] = b - ei;
        }
        re[M / 2] = 2.0f * midRe;
        im[M / 2] = -2.0f * midIm;
        re[0] = dc + nyquist;
        im[0] = dc - nyquist;
    }

    /** Spectrum in re / im -> packed samples in re / im, times N. */
    void toSamples (float* re, float* im) noexcept
    {
        if (startsInPlace()) tangle (re, im, re, im);
        else                 tangle (re, im, tempRe.data(), tempIm.data());
        transform (im, re, tempIm.data(), tempRe.data());
    }

    /** num pairs of even and odd samples, one after the other. */
    static void interleave (const float* even, const float* odd, float* out, int num) noexcept
    {
        for (int i = 0; i < num; ++i) { out[2 * i] = even[i]; out[2 * i + 1] = odd[i]; }
    }

    const int M;
    int passes = 0;
    std::vector<float> tempRe, tempIm, cosine, sine, twiddles;    // twiddles, per pass: w1 re, w1 im, w2 re ... w3 im
    std::vector<int> starts;
};

RealFft::RealFft (int o) : impl (std::make_unique<Impl> (o)), N (1 << o), order (o), re2 ((size_t) N / 2), im2 ((size_t) N / 2) {}

float RealFft::forwardScale() const noexcept { return 1.0f; }
float RealFft::inverseScale() const noexcept { return 1.0f / (float) N; }

void RealFft::forward (const float* time, float* re, float* im) noexcept
{
    auto& f = *impl;
    float* r = f.startsInPlace() ? re : f.tempRe.data();
    float* i = f.startsInPlace() ? im : f.tempIm.data();
    for (int k = 0; k < N / 2; ++k) { r[k] = time[2 * k]; i[k] = time[2 * k + 1]; }
    f.transform (re, im, f.tempRe.data(), f.tempIm.data());
    f.untangle (re, im);
}

void RealFft::inverse (float* re, float* im, float* time) noexcept
{
    impl->toSamples (re, im);
    const float scale = 1.0f / (float) N;
    for (int k = 0; k < N / 2; ++k) { time[2 * k] = scale * re[k]; time[2 * k + 1] = scale * im[k]; }
}

void RealFft::forwardUnscaled (const float* time, float* re, float* im) noexcept { forward (time, re, im); }

void RealFft::inverseUnscaled (float* re, float* im, float* time) noexcept
{
    impl->toSamples (re, im);
    Impl::interleave (re, im, time, N / 2);
}

void RealFft::inverseSecondHalfUnscaled (float* re, float* im, float* secondHalf) noexcept
{
    impl->toSamples (re, im);
    Impl::interleave (re + N / 4, im + N / 4, secondHalf, N / 4);
}

void RealFft::forwardSplitUnscaled (float* re, float* im) noexcept
{
    auto& f = *impl;
    if (! f.startsInPlace()) { std::copy (re, re + N / 2, f.tempRe.begin()); std::copy (im, im + N / 2, f.tempIm.begin()); }
    f.transform (re, im, f.tempRe.data(), f.tempIm.data());
    f.untangle (re, im);
}

void RealFft::inverseSplitUnscaled (float* re, float* im) noexcept { impl->toSamples (re, im); }

void RealFft::forwardPairs (const float* time, float* bins) noexcept
{
    float* re = re2.data();
    float* im = im2.data();
    forward (time, re, im);
    for (int k = 1; k < N / 2; ++k) { bins[2 * k] = re[k]; bins[2 * k + 1] = im[k]; }
    bins[0] = re[0]; bins[1] = 0.0f;
    bins[N] = im[0]; bins[N + 1] = 0.0f;
}

void RealFft::inversePairsUnscaled (const float* bins, float* time) noexcept
{
    float* re = re2.data();
    float* im = im2.data();
    for (int k = 1; k < N / 2; ++k) { re[k] = bins[2 * k]; im[k] = bins[2 * k + 1]; }
    re[0] = bins[0];
    im[0] = bins[N];
    inverseUnscaled (re, im, time);
}

void RealFft::inversePairs (const float* bins, float* time) noexcept
{
    inversePairsUnscaled (bins, time);
    const float scale = 1.0f / (float) N;
    for (int i = 0; i < N; ++i) time[i] *= scale;
}

void RealFft::forwardPairsUnscaled (const float* time, float* bins) noexcept { forwardPairs (time, bins); }

#endif

RealFft::~RealFft() = default;

} // namespace st::dsp
