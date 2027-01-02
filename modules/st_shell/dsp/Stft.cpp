namespace st::dsp
{

StftProcessor::StftProcessor() = default;
StftProcessor::~StftProcessor() = default;

void StftProcessor::prepare (int fftOrder, int numMainChannels, int numSideChannels, int numExtraOutputs)
{
    fftOrder = std::clamp (fftOrder, 6, 15);
    N = 1 << fftOrder;
    mask = N - 1;
    numMain = std::clamp (numMainChannels, 1, 2);
    numSideCh = std::clamp (numSideChannels, 0, 4);
    fft = std::make_unique<RealFft> (fftOrder);

    // Fold unscaled-FFT forward/inverse factors and the WOLA 0.5 overlap factor into the windows once.
    const float fwdScale = fft->forwardScale();
    const float invScale = 0.5f * fft->inverseScale();
    analysisWindow.assign ((size_t) N, 0.0f);
    synthWindow.assign ((size_t) N, 0.0f);
    analysisWinEven.assign ((size_t) (N / 2), 0.0f);
    analysisWinOdd.assign ((size_t) (N / 2), 0.0f);
    synthWinEven.assign ((size_t) (N / 2), 0.0f);
    synthWinOdd.assign ((size_t) (N / 2), 0.0f);
    double sum = 0.0;
    for (int i = 0; i < N; ++i)
    {
        const double h = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / N);   // periodic Hann
        const float w = (float) std::sqrt (h);
        const float aw = w * fwdScale, sw = w * invScale;
        analysisWindow[(size_t) i] = aw;
        synthWindow[(size_t) i] = sw;
        if ((i & 1) == 0) { analysisWinEven[(size_t) (i >> 1)] = aw; synthWinEven[(size_t) (i >> 1)] = sw; }
        else              { analysisWinOdd[(size_t) (i >> 1)]  = aw; synthWinOdd[(size_t) (i >> 1)]  = sw; }
        sum += w;
    }
    sineNorm = (float) (2.0 / sum);

    auto alloc = [] (std::vector<std::vector<float>>& v, int count, size_t size) { v.assign ((size_t) count, std::vector<float> (size, 0.0f)); };
    alloc (mainIn, numMain, (size_t) N);
    alloc (mainOut, numMain, (size_t) N);
    alloc (sideIn, numSideCh, (size_t) N);
    alloc (mainWork, numMain, (size_t) N + 2);
    alloc (sideWork, numSideCh, (size_t) N + 2);
    extras.assign ((size_t) std::max (0, numExtraOutputs), { std::vector<float> ((size_t) N + 2, 0.0f), std::vector<float> ((size_t) N, 0.0f) });
    frame.assign ((size_t) N, 0.0f);
    reset();
}

void StftProcessor::release()
{
    fft.reset();
    N = mask = numMain = numSideCh = writePos = hopCount = 0;
    analysisWindow = {};
    synthWindow = {};
    analysisWinEven = analysisWinOdd = synthWinEven = synthWinOdd = {};
    frame = {};
    mainIn = mainOut = sideIn = mainWork = sideWork = {};
    extras = {};
}

void StftProcessor::reset (int framePhase) noexcept
{
    for (auto* v : { &mainIn, &mainOut, &sideIn, &mainWork, &sideWork })
        for (auto& b : *v) std::fill (b.begin(), b.end(), 0.0f);
    for (auto& e : extras)
    {
        std::fill (e.ring.begin(), e.ring.end(), 0.0f);
        e.hopsLeft = 0;
        e.filled = false;
    }
    // the ring position runs with the hop count, so at each frame it is still a multiple of the hop
    const int hop = N / 4;
    writePos = hopCount = hop > 0 ? ((framePhase % hop) + hop) % hop : 0;
    sideReady.fill (false);
    sideZero.fill (true);
    wasSharedMain = false;
    sideSharedMain = false;
}

void StftProcessor::windowIn (const std::vector<float>& ring) noexcept
{
    // the oldest sample sits at writePos (always a multiple of N/4 >= 16)
    const int n1 = N - writePos;
    const float* r = ring.data() + writePos;
    const float* w = analysisWindow.data();
    float* dst = frame.data();
    int j = 0;
    for (; j + 8 <= n1; j += 8)
    {
        store4 (dst + j,     load4 (r + j)     * load4 (w + j));
        store4 (dst + j + 4, load4 (r + j + 4) * load4 (w + j + 4));
    }
    for (; j < n1; ++j) dst[j] = r[j] * w[j];
    const float* r2 = ring.data();
    const float* w2 = w + n1;
    float* dst2 = dst + n1;
    const int n2 = writePos;
    j = 0;
    for (; j + 8 <= n2; j += 8)
    {
        store4 (dst2 + j,     load4 (r2 + j)     * load4 (w2 + j));
        store4 (dst2 + j + 4, load4 (r2 + j + 4) * load4 (w2 + j + 4));
    }
    for (; j < n2; ++j) dst2[j] = r2[j] * w2[j];
}

void StftProcessor::overlapOut (std::vector<float>& ring) noexcept
{
    const float* src = frame.data();
    const int n1 = N - writePos;
    float* r = ring.data() + writePos;
    const float* w = synthWindow.data();
    int j = 0;
    for (; j + 8 <= n1; j += 8)
    {
        store4 (r + j,     load4 (r + j)     + load4 (src + j)     * load4 (w + j));
        store4 (r + j + 4, load4 (r + j + 4) + load4 (src + j + 4) * load4 (w + j + 4));
    }
    for (; j < n1; ++j) r[j] += src[j] * w[j];
    float* r2 = ring.data();
    const float* w2 = w + n1;
    const float* src2 = src + n1;
    const int n2 = writePos;
    j = 0;
    for (; j + 8 <= n2; j += 8)
    {
        store4 (r2 + j,     load4 (r2 + j)     + load4 (src2 + j)     * load4 (w2 + j));
        store4 (r2 + j + 4, load4 (r2 + j + 4) + load4 (src2 + j + 4) * load4 (w2 + j + 4));
    }
    for (; j < n2; ++j) r2[j] += src2[j] * w2[j];
}

void StftProcessor::analyse (const std::vector<float>& ring, std::vector<float>& spectrum) noexcept
{
    windowIn (ring);
    fft->forwardPairsUnscaled (frame.data(), spectrum.data());
}

void StftProcessor::synthesise (const std::vector<float>& spectrum, std::vector<float>& ring) noexcept
{
    fft->inversePairsUnscaled (spectrum.data(), frame.data());
    overlapOut (ring);
}

void StftProcessor::analyseSplit (const std::vector<float>& ring, std::vector<float>& spectrum) noexcept
{
    if constexpr (RealFft::supportsSplitTime())
    {
        // Fuse window multiplication + even/odd deinterleave directly into spectrum's re/im halves (writePos is a multiple of N/4 >= 16).
        const int half = N >> 1;
        const int p1 = (N - writePos) >> 1;
        const int p2 = writePos >> 1;
        float* re = spectrum.data();
        float* im = re + half;
        const float* we = analysisWinEven.data();
        const float* wo = analysisWinOdd.data();

        auto pack = [] (const float* src, const float* wEven, const float* wOdd, float* dRe, float* dIm, int pairs) noexcept
        {
            int k = 0;
           #if defined (__aarch64__)
            for (; k + 4 <= pairs; k += 4)
            {
                const float32x4x2_t x = vld2q_f32 (src + 2 * k);
                vst1q_f32 (dRe + k, vmulq_f32 (x.val[0], vld1q_f32 (wEven + k)));
                vst1q_f32 (dIm + k, vmulq_f32 (x.val[1], vld1q_f32 (wOdd + k)));
            }
           #endif
            for (; k < pairs; ++k)
            {
                dRe[k] = src[2 * k]     * wEven[k];
                dIm[k] = src[2 * k + 1] * wOdd[k];
            }
        };
        pack (ring.data() + writePos, we,      wo,      re,      im,      p1);
        pack (ring.data(),            we + p1, wo + p1, re + p1, im + p1, p2);
        fft->forwardSplitUnscaled (re, im);
    }
    else
    {
        windowIn (ring);
        fft->forwardUnscaled (frame.data(), spectrum.data(), spectrum.data() + N / 2);
    }
}

void StftProcessor::synthesiseSplit (const std::vector<float>& spectrum, std::vector<float>& ring) noexcept
{
    auto& sp = const_cast<std::vector<float>&> (spectrum);
    if constexpr (RealFft::supportsSplitTime())
    {
        const int half = N >> 1;
        float* re = sp.data();
        float* im = re + half;
        fft->inverseSplitUnscaled (re, im);

        // Fuse even/odd interleave + synthesis window + overlap-add directly into mainOut ring.
        const int p1 = (N - writePos) >> 1;
        const int p2 = writePos >> 1;
        const float* we = synthWinEven.data();
        const float* wo = synthWinOdd.data();
        auto ola = [] (const float* sRe, const float* sIm, const float* wEven, const float* wOdd, float* dst, int pairs) noexcept
        {
            int k = 0;
           #if defined (__aarch64__)
            for (; k + 4 <= pairs; k += 4)
            {
                float32x4x2_t cur = vld2q_f32 (dst + 2 * k);
                cur.val[0] = vfmaq_f32 (cur.val[0], vld1q_f32 (sRe + k), vld1q_f32 (wEven + k));
                cur.val[1] = vfmaq_f32 (cur.val[1], vld1q_f32 (sIm + k), vld1q_f32 (wOdd + k));
                vst2q_f32 (dst + 2 * k, cur);
            }
           #endif
            for (; k < pairs; ++k)
            {
                dst[2 * k]     += sRe[k] * wEven[k];
                dst[2 * k + 1] += sIm[k] * wOdd[k];
            }
        };
        ola (re,      im,      we,      wo,      ring.data() + writePos, p1);
        ola (re + p1, im + p1, we + p1, wo + p1, ring.data(),            p2);
    }
    else
    {
        fft->inverseUnscaled (sp.data(), sp.data() + N / 2, frame.data());
        overlapOut (ring);
    }
}

} // namespace st::dsp
