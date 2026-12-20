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

void RealFft::forward (const float* time, float* re, float* im) noexcept
{
    DSPSplitComplex z { re, im };
    vDSP_ctoz (reinterpret_cast<const DSPComplex*> (time), 2, &z, 1, (vDSP_Length) N / 2);
    vDSP_fft_zrip (impl->setup, &z, 1, (vDSP_Length) order, kFFTDirection_Forward);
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

#else

struct RealFft::Impl
{
    explicit Impl (int log2) : fft (log2), work ((size_t) 2 << log2) {}
    juce::dsp::FFT fft;
    std::vector<float> work;
};

RealFft::RealFft (int o) : impl (std::make_unique<Impl> (o)), N (1 << o), order (o), re2 ((size_t) N / 2), im2 ((size_t) N / 2) {}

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

#endif

RealFft::~RealFft() = default;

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

} // namespace st::dsp
