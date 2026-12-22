#if JUCE_MAC || JUCE_IOS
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

struct RealFft::Impl
{
    explicit Impl (int log2) : fft (log2), work ((size_t) 2 << log2) {}
    juce::dsp::FFT fft;
    std::vector<float> work;
};

RealFft::RealFft (int o) : impl (std::make_unique<Impl> (o)), N (1 << o), order (o), re2 ((size_t) N / 2), im2 ((size_t) N / 2) {}

float RealFft::forwardScale() const noexcept { return 1.0f; }
float RealFft::inverseScale() const noexcept { return 1.0f; }

void RealFft::forward (const float* time, float* re, float* im) noexcept
{
    auto& w = impl->work;
    std::copy (time, time + N, w.begin());
    std::fill (w.begin() + N, w.end(), 0.0f);
    impl->fft.performRealOnlyForwardTransform (w.data(), true);
    for (int k = 0; k < N / 2; ++k) { re[k] = w[(size_t) (2 * k)]; im[k] = w[(size_t) (2 * k + 1)]; }
    im[0] = w[(size_t) N];
}

void RealFft::inverse (float* re, float* im, float* time) noexcept
{
    auto& w = impl->work;
    w[0] = re[0];             w[1] = 0.0f;
    w[(size_t) N] = im[0];    w[(size_t) N + 1] = 0.0f;
    for (int k = 1; k < N / 2; ++k)   // the mirrored half is read by some of JUCE's engines
    {
        w[(size_t) (2 * k)] = re[k];          w[(size_t) (2 * k + 1)] = im[k];
        w[(size_t) (2 * (N - k))] = re[k];    w[(size_t) (2 * (N - k) + 1)] = -im[k];
    }
    impl->fft.performRealOnlyInverseTransform (w.data());
    std::copy (w.begin(), w.begin() + N, time);
}

void RealFft::forwardUnscaled (const float* time, float* re, float* im) noexcept { forward (time, re, im); }
void RealFft::inverseUnscaled (float* re, float* im, float* time) noexcept { inverse (re, im, time); }
void RealFft::inverseSecondHalfUnscaled (float* re, float* im, float* secondHalf) noexcept
{
    auto& w = impl->work;
    w[0] = re[0];             w[1] = 0.0f;
    w[(size_t) N] = im[0];    w[(size_t) N + 1] = 0.0f;
    for (int k = 1; k < N / 2; ++k)
    {
        w[(size_t) (2 * k)] = re[k];          w[(size_t) (2 * k + 1)] = im[k];
        w[(size_t) (2 * (N - k))] = re[k];    w[(size_t) (2 * (N - k) + 1)] = -im[k];
    }
    impl->fft.performRealOnlyInverseTransform (w.data());
    std::copy (w.begin() + N / 2, w.begin() + N, secondHalf);
}
void RealFft::forwardSplitUnscaled (float* re, float* im) noexcept
{
    auto& w = impl->work;
    for (int k = 0; k < N / 2; ++k) { w[(size_t) (2 * k)] = re[k]; w[(size_t) (2 * k + 1)] = im[k]; }
    forward (w.data(), re, im);
}
void RealFft::inverseSplitUnscaled (float* re, float* im) noexcept
{
    auto& w = impl->work;
    inverse (re, im, w.data());
    for (int k = 0; k < N / 2; ++k) { re[k] = w[(size_t) (2 * k)]; im[k] = w[(size_t) (2 * k + 1)]; }
}

void RealFft::forwardPairs (const float* time, float* bins) noexcept
{
    float* re = re2.data();
    float* im = im2.data();
    forward (time, re, im);
    for (int k = 1; k < N / 2; ++k) { bins[2 * k] = re[k]; bins[2 * k + 1] = im[k]; }
    bins[0] = re[0]; bins[1] = 0.0f;
    bins[N] = im[0]; bins[N + 1] = 0.0f;
}

void RealFft::inversePairs (const float* bins, float* time) noexcept
{
    float* re = re2.data();
    float* im = im2.data();
    for (int k = 1; k < N / 2; ++k) { re[k] = bins[2 * k]; im[k] = bins[2 * k + 1]; }
    re[0] = bins[0];
    im[0] = bins[N];
    inverse (re, im, time);
}

void RealFft::forwardPairsUnscaled (const float* time, float* bins) noexcept { forwardPairs (time, bins); }
void RealFft::inversePairsUnscaled (const float* bins, float* time) noexcept { inversePairs (bins, time); }

#endif

RealFft::~RealFft() = default;

} // namespace st::dsp
