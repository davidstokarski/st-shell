namespace st::dsp
{

namespace
{
    inline void storeInterleaved4 (float* out, Float4 even, Float4 odd) noexcept
    {
       #if defined (__aarch64__) || defined (__ARM_NEON)
        float32x4x2_t pair;
        pair.val[0] = (float32x4_t) even;
        pair.val[1] = (float32x4_t) odd;
        vst2q_f32 (out, pair);
       #elif defined (ST_SIMD_SSE2)
        _mm_storeu_ps (out,     _mm_unpacklo_ps (even.v, odd.v));
        _mm_storeu_ps (out + 4, _mm_unpackhi_ps (even.v, odd.v));
       #elif defined (__clang__)
        store4 (out,     __builtin_shufflevector (even, odd, 0, 4, 1, 5));
        store4 (out + 4, __builtin_shufflevector (even, odd, 2, 6, 3, 7));
       #else
        for (int i = 0; i < 4; ++i) { out[2 * i] = lane (even, i); out[2 * i + 1] = lane (odd, i); }
       #endif
    }

    inline void deinterleave (const float* in, float* even, float* odd, int n) noexcept
    {
        int i = 0;
       #if defined (__aarch64__) || defined (__ARM_NEON)
        for (; i + 8 <= n; i += 8)
        {
            const float32x4x2_t a = vld2q_f32 (in + 2 * i);
            const float32x4x2_t b = vld2q_f32 (in + 2 * i + 8);
            vst1q_f32 (even + i, a.val[0]);
            vst1q_f32 (odd + i, a.val[1]);
            vst1q_f32 (even + i + 4, b.val[0]);
            vst1q_f32 (odd + i + 4, b.val[1]);
        }
        for (; i + 4 <= n; i += 4)
        {
            const float32x4x2_t a = vld2q_f32 (in + 2 * i);
            vst1q_f32 (even + i, a.val[0]);
            vst1q_f32 (odd + i, a.val[1]);
        }
       #elif defined (ST_SIMD_SSE2)
        for (; i + 4 <= n; i += 4)
        {
            const __m128 a = _mm_loadu_ps (in + 2 * i);
            const __m128 b = _mm_loadu_ps (in + 2 * i + 4);
            _mm_storeu_ps (even + i, _mm_shuffle_ps (a, b, _MM_SHUFFLE (2, 0, 2, 0)));
            _mm_storeu_ps (odd + i,  _mm_shuffle_ps (a, b, _MM_SHUFFLE (3, 1, 3, 1)));
        }
       #elif defined (__clang__)
        for (; i + 4 <= n; i += 4)
        {
            const Float4 a = load4 (in + 2 * i), b = load4 (in + 2 * i + 4);
            store4 (even + i, __builtin_shufflevector (a, b, 0, 2, 4, 6));
            store4 (odd + i,  __builtin_shufflevector (a, b, 1, 3, 5, 7));
        }
       #endif
        for (; i < n; ++i)
        {
            even[i] = in[2 * i];
            odd[i] = in[2 * i + 1];
        }
    }

    inline void accumulatePairs16 (const float* a, const float* b, const float* taps, int numPairs,
                                   Float4& y0, Float4& y1, Float4& y2, Float4& y3) noexcept
    {
        int k = 0;
       #if defined (__aarch64__)
        float32x4_t acc0 = (float32x4_t) y0, acc1 = (float32x4_t) y1, acc2 = (float32x4_t) y2, acc3 = (float32x4_t) y3;
        for (; k + 4 <= numPairs; k += 4)
        {
            const float32x4_t tv = vld1q_f32 (taps + k);
            const float* ak = a + k;
            const float* bk = b - k;
            acc0 = vfmaq_laneq_f32 (acc0, vaddq_f32 (vld1q_f32 (ak),      vld1q_f32 (bk)),      tv, 0);
            acc1 = vfmaq_laneq_f32 (acc1, vaddq_f32 (vld1q_f32 (ak + 4),  vld1q_f32 (bk + 4)),  tv, 0);
            acc2 = vfmaq_laneq_f32 (acc2, vaddq_f32 (vld1q_f32 (ak + 8),  vld1q_f32 (bk + 8)),  tv, 0);
            acc3 = vfmaq_laneq_f32 (acc3, vaddq_f32 (vld1q_f32 (ak + 12), vld1q_f32 (bk + 12)), tv, 0);

            acc0 = vfmaq_laneq_f32 (acc0, vaddq_f32 (vld1q_f32 (ak + 1),  vld1q_f32 (bk - 1)),  tv, 1);
            acc1 = vfmaq_laneq_f32 (acc1, vaddq_f32 (vld1q_f32 (ak + 5),  vld1q_f32 (bk + 3)),  tv, 1);
            acc2 = vfmaq_laneq_f32 (acc2, vaddq_f32 (vld1q_f32 (ak + 9),  vld1q_f32 (bk + 7)),  tv, 1);
            acc3 = vfmaq_laneq_f32 (acc3, vaddq_f32 (vld1q_f32 (ak + 13), vld1q_f32 (bk + 11)), tv, 1);

            acc0 = vfmaq_laneq_f32 (acc0, vaddq_f32 (vld1q_f32 (ak + 2),  vld1q_f32 (bk - 2)),  tv, 2);
            acc1 = vfmaq_laneq_f32 (acc1, vaddq_f32 (vld1q_f32 (ak + 6),  vld1q_f32 (bk + 2)),  tv, 2);
            acc2 = vfmaq_laneq_f32 (acc2, vaddq_f32 (vld1q_f32 (ak + 10), vld1q_f32 (bk + 6)),  tv, 2);
            acc3 = vfmaq_laneq_f32 (acc3, vaddq_f32 (vld1q_f32 (ak + 14), vld1q_f32 (bk + 10)), tv, 2);

            acc0 = vfmaq_laneq_f32 (acc0, vaddq_f32 (vld1q_f32 (ak + 3),  vld1q_f32 (bk - 3)),  tv, 3);
            acc1 = vfmaq_laneq_f32 (acc1, vaddq_f32 (vld1q_f32 (ak + 7),  vld1q_f32 (bk + 1)),  tv, 3);
            acc2 = vfmaq_laneq_f32 (acc2, vaddq_f32 (vld1q_f32 (ak + 11), vld1q_f32 (bk + 5)),  tv, 3);
            acc3 = vfmaq_laneq_f32 (acc3, vaddq_f32 (vld1q_f32 (ak + 15), vld1q_f32 (bk + 9)),  tv, 3);
        }
        y0 = (Float4) acc0; y1 = (Float4) acc1; y2 = (Float4) acc2; y3 = (Float4) acc3;
       #endif
        for (; k < numPairs; ++k)
        {
            const Float4 t = four (taps[k]);
            y0 += (load4 (a + k)      + load4 (b - k)) * t;
            y1 += (load4 (a + k + 4)  + load4 (b - k + 4)) * t;
            y2 += (load4 (a + k + 8)  + load4 (b - k + 8)) * t;
            y3 += (load4 (a + k + 12) + load4 (b - k + 12)) * t;
        }
    }
    template <int P>
    inline void runUpFixed (const float* base, const float* late, float* out, int n, int last, const float* taps, float g) noexcept
    {
        Float4 t[P];
        for (int k = 0; k < P; ++k) t[k] = four (taps[k]);
        const Float4 vg = four (g);
        int i = 0;
        for (; i + 16 <= n; i += 16)
        {
            const float* a = base + i;
            const float* b = base + i + last;
            Float4 y0 = (load4 (a)      + load4 (b))      * t[0];
            Float4 y1 = (load4 (a + 4)  + load4 (b + 4))  * t[0];
            Float4 y2 = (load4 (a + 8)  + load4 (b + 8))  * t[0];
            Float4 y3 = (load4 (a + 12) + load4 (b + 12)) * t[0];
            for (int k = 1; k < P; ++k)
            {
                y0 += (load4 (a + k)      + load4 (b - k))      * t[k];
                y1 += (load4 (a + k + 4)  + load4 (b - k + 4))  * t[k];
                y2 += (load4 (a + k + 8)  + load4 (b - k + 8))  * t[k];
                y3 += (load4 (a + k + 12) + load4 (b - k + 12)) * t[k];
            }
            storeInterleaved4 (out + 2 * i,      y0, load4 (late + i)      * vg);
            storeInterleaved4 (out + 2 * i + 8,  y1, load4 (late + i + 4)  * vg);
            storeInterleaved4 (out + 2 * i + 16, y2, load4 (late + i + 8)  * vg);
            storeInterleaved4 (out + 2 * i + 24, y3, load4 (late + i + 12) * vg);
        }
        for (; i + 4 <= n; i += 4)
        {
            const float* a = base + i;
            const float* b = base + i + last;
            Float4 y = (load4 (a) + load4 (b)) * t[0];
            for (int k = 1; k < P; ++k) y += (load4 (a + k) + load4 (b - k)) * t[k];
            storeInterleaved4 (out + 2 * i, y, load4 (late + i) * vg);
        }
        for (; i < n; ++i)
        {
            const float* a = base + i;
            const float* b = base + i + last;
            float y = 0.0f;
            for (int k = 0; k < P; ++k) y += (a[k] + b[-k]) * taps[k];
            out[2 * i] = y;
            out[2 * i + 1] = late[i] * g;
        }
    }

    template <int P>
    inline void runDownFixed (const float* base, const float* cBase, float* out, int n, int last, const float* taps, float g) noexcept
    {
        Float4 t[P];
        for (int k = 0; k < P; ++k) t[k] = four (taps[k]);
        const Float4 vg = four (g);
        int i = 0;
        for (; i + 16 <= n; i += 16)
        {
            const float* a = base + i;
            const float* b = base + i + last;
            Float4 y0 = load4 (cBase + i)      * vg;
            Float4 y1 = load4 (cBase + i + 4)  * vg;
            Float4 y2 = load4 (cBase + i + 8)  * vg;
            Float4 y3 = load4 (cBase + i + 12) * vg;
            for (int k = 0; k < P; ++k)
            {
                y0 += (load4 (a + k)      + load4 (b - k))      * t[k];
                y1 += (load4 (a + k + 4)  + load4 (b - k + 4))  * t[k];
                y2 += (load4 (a + k + 8)  + load4 (b - k + 8))  * t[k];
                y3 += (load4 (a + k + 12) + load4 (b - k + 12)) * t[k];
            }
            store4 (out + i,      y0);
            store4 (out + i + 4,  y1);
            store4 (out + i + 8,  y2);
            store4 (out + i + 12, y3);
        }
        for (; i + 4 <= n; i += 4)
        {
            const float* a = base + i;
            const float* b = base + i + last;
            Float4 y = load4 (cBase + i) * vg;
            for (int k = 0; k < P; ++k) y += (load4 (a + k) + load4 (b - k)) * t[k];
            store4 (out + i, y);
        }
        for (; i < n; ++i)
        {
            const float* a = base + i;
            const float* b = base + i + last;
            float y = cBase[i] * g;
            for (int k = 0; k < P; ++k) y += (a[k] + b[-k]) * taps[k];
            out[i] = y;
        }
    }
}

//==============================================================================
void Oversampler::HalfBand::prepare (float transitionWidth, float stopbandDb, int numChannels, int maxLowBlock, bool isUp)
{
    const auto design = juce::dsp::FilterDesign<float>::designFIRLowpassHalfBandEquirippleMethod (transitionWidth, stopbandDb);
    const float* c = design->getRawCoefficients();
    order = (int) design->getFilterOrder();

    const int numTaps = order + 1, half = numTaps / 2;
    const float scale = isUp ? 2.0f : 1.0f;                  // upsampling gain folded directly into the taps
    pairTaps.clear();
    for (int k = 0; k < half; k += 2) pairTaps.push_back (c[k] * scale);
    centreTap = c[half] * scale;

    pairHistory = order / 2;                                 // the newest tap sits on the sample that has just arrived
    centreDelay = isUp ? order / 4 : half / 2 + 1;           // going down, the odd phase is one half-sample later
    // Rolling buffer reduces memmove frequency by ~4x-8x while keeping samples contiguous for SIMD FIR reads.
    pairCap = pairHistory + std::max (4 * maxLowBlock, 2 * pairHistory + maxLowBlock);
    centreCap = centreDelay + std::max (4 * maxLowBlock, 2 * centreDelay + maxLowBlock);
    pairs.assign ((size_t) numChannels, std::vector<float> ((size_t) pairCap, 0.0f));
    centre.assign (isUp ? 0 : (size_t) numChannels, std::vector<float> ((size_t) centreCap, 0.0f));
    pairWrite.assign ((size_t) numChannels, pairHistory);
    centreWrite.assign (isUp ? 0 : (size_t) numChannels, centreDelay);
}

void Oversampler::HalfBand::reset() noexcept
{
    for (auto& x : pairs)  std::fill (x.begin(), x.end(), 0.0f);
    for (auto& x : centre) std::fill (x.begin(), x.end(), 0.0f);
    std::fill (pairWrite.begin(), pairWrite.end(), pairHistory);
    std::fill (centreWrite.begin(), centreWrite.end(), centreDelay);
}

void Oversampler::up (HalfBand& h, int channel, const float* in, float* out, int n) noexcept
{
    const auto ch = (size_t) channel;
    float* line = h.pairs[ch].data();
    int& wPos = h.pairWrite[ch];
    if (wPos + n > h.pairCap)
    {
        std::memmove (line, line + (wPos - h.pairHistory), (size_t) h.pairHistory * sizeof (float));
        wPos = h.pairHistory;
    }
    float* fresh = line + wPos;
    std::memcpy (fresh, in, (size_t) n * sizeof (float));

    const float* base = fresh - h.pairHistory;
    const float* late = fresh - h.centreDelay;
    const float* taps = h.pairTaps.data();
    const int numPairs = (int) h.pairTaps.size(), last = h.pairHistory;
    const float g = h.centreTap;
    switch (numPairs)
    {
        case 1: runUpFixed<1> (base, late, out, n, last, taps, g); wPos += n; return;
        case 2: runUpFixed<2> (base, late, out, n, last, taps, g); wPos += n; return;
        case 3: runUpFixed<3> (base, late, out, n, last, taps, g); wPos += n; return;
        case 4: runUpFixed<4> (base, late, out, n, last, taps, g); wPos += n; return;
        case 5: runUpFixed<5> (base, late, out, n, last, taps, g); wPos += n; return;
        case 6: runUpFixed<6> (base, late, out, n, last, taps, g); wPos += n; return;
        default: break;
    }
    const Float4 vg = four (g);

    int i = 0;
    for (; i + 16 <= n; i += 16)
    {
        Float4 y0 = four (0.0f), y1 = y0, y2 = y0, y3 = y0;
        accumulatePairs16 (base + i, base + i + last, taps, numPairs, y0, y1, y2, y3);
        storeInterleaved4 (out + 2 * i,      y0, load4 (late + i)      * vg);
        storeInterleaved4 (out + 2 * i + 8,  y1, load4 (late + i + 4)  * vg);
        storeInterleaved4 (out + 2 * i + 16, y2, load4 (late + i + 8)  * vg);
        storeInterleaved4 (out + 2 * i + 24, y3, load4 (late + i + 12) * vg);
    }
    for (; i + 4 <= n; i += 4)
    {
        const float* a = base + i;
        const float* b = base + i + last;
        Float4 y = four (0.0f);
        for (int k = 0; k < numPairs; ++k) y += (load4 (a + k) + load4 (b - k)) * four (taps[k]);
        storeInterleaved4 (out + 2 * i, y, load4 (late + i) * vg);
    }
    for (; i < n; ++i)
    {
        const float* a = base + i;
        const float* b = base + i + last;
        float y = 0.0f;
        for (int k = 0; k < numPairs; ++k) y += (a[k] + b[-k]) * taps[k];
        out[2 * i] = y;
        out[2 * i + 1] = late[i] * g;
    }
    wPos += n;
}

void Oversampler::down (HalfBand& h, int channel, const float* in, float* out, int n) noexcept
{
    const auto ch = (size_t) channel;
    float* line = h.pairs[ch].data();
    float* other = h.centre[ch].data();
    int& pw = h.pairWrite[ch];
    int& cw = h.centreWrite[ch];
    if (pw + n > h.pairCap)
    {
        std::memmove (line, line + (pw - h.pairHistory), (size_t) h.pairHistory * sizeof (float));
        pw = h.pairHistory;
    }
    if (cw + n > h.centreCap)
    {
        std::memmove (other, other + (cw - h.centreDelay), (size_t) h.centreDelay * sizeof (float));
        cw = h.centreDelay;
    }
    deinterleave (in, line + pw, other + cw, n);

    const float* base = line + pw - h.pairHistory;
    const float* cBase = other + cw - h.centreDelay;
    const float* taps = h.pairTaps.data();
    const int numPairs = (int) h.pairTaps.size(), last = h.pairHistory;
    const float g = h.centreTap;
    switch (numPairs)
    {
        case 1: runDownFixed<1> (base, cBase, out, n, last, taps, g); pw += n; cw += n; return;
        case 2: runDownFixed<2> (base, cBase, out, n, last, taps, g); pw += n; cw += n; return;
        case 3: runDownFixed<3> (base, cBase, out, n, last, taps, g); pw += n; cw += n; return;
        case 4: runDownFixed<4> (base, cBase, out, n, last, taps, g); pw += n; cw += n; return;
        case 5: runDownFixed<5> (base, cBase, out, n, last, taps, g); pw += n; cw += n; return;
        case 6: runDownFixed<6> (base, cBase, out, n, last, taps, g); pw += n; cw += n; return;
        default: break;
    }
    const Float4 vg = four (g);

    int i = 0;
    for (; i + 16 <= n; i += 16)
    {
        Float4 y0 = load4 (cBase + i)      * vg;
        Float4 y1 = load4 (cBase + i + 4)  * vg;
        Float4 y2 = load4 (cBase + i + 8)  * vg;
        Float4 y3 = load4 (cBase + i + 12) * vg;
        accumulatePairs16 (base + i, base + i + last, taps, numPairs, y0, y1, y2, y3);
        store4 (out + i,      y0);
        store4 (out + i + 4,  y1);
        store4 (out + i + 8,  y2);
        store4 (out + i + 12, y3);
    }
    for (; i + 4 <= n; i += 4)
    {
        const float* a = base + i;
        const float* b = base + i + last;
        Float4 y = load4 (cBase + i) * vg;
        for (int k = 0; k < numPairs; ++k) y += (load4 (a + k) + load4 (b - k)) * four (taps[k]);
        store4 (out + i, y);
    }
    for (; i < n; ++i)
    {
        const float* a = base + i;
        const float* b = base + i + last;
        float y = cBase[i] * g;
        for (int k = 0; k < numPairs; ++k) y += (a[k] + b[-k]) * taps[k];
        out[i] = y;
    }
    pw += n;
    cw += n;
}

//==============================================================================
void Oversampler::prepare (double sampleRate, int maxBlockSize, int numChannels, int maxFactorIndex)
{
    baseRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxBlock = std::max (1, maxBlockSize);
    numCh = std::max (1, numChannels);
    numFactors = std::clamp (maxFactorIndex, 0, kMaxNumFactors - 1) + 1;

    for (int n = 0; n < kMaxNumFactors - 1; ++n)
    {
        auto& s = stages[(size_t) n];
        if (n >= numFactors - 1) { s = {}; continue; }
        const float width = n == 0 ? 0.5f : 1.0f;
        s.up.prepare (0.10f * width, -90.0f + 10.0f * (float) n, numCh, maxBlock << n, true);
        s.down.prepare (0.12f * width, -75.0f + 10.0f * (float) n, numCh, maxBlock << n, false);
    }

    for (int i = 0; i < kMaxNumFactors; ++i)
    {
        auto& b = buffers[(size_t) i];
        auto& p = pointers[(size_t) i];
        b.clear();
        p.clear();
        if (i >= numFactors) continue;
        b.assign ((size_t) numCh, std::vector<float> ((size_t) (maxBlock << i), 0.0f));
        for (auto& channel : b) p.push_back (channel.data());

        float latency = 0.0f;
        for (int n = 0; n < i; ++n)
            latency += (float) (stages[(size_t) n].up.order + stages[(size_t) n].down.order) * 0.5f / (float) (2 << n);
        float extra = 1.0f - (latency - std::floor (latency));
        if (juce::approximatelyEqual (extra, 1.0f)) extra = 0.0f;
        else if (extra < 0.618f) extra += 1.0f;
        latencies[(size_t) i] = (int) std::lround (latency + extra);
        const float a = (1.0f - extra) / (1.0f + extra);
        rounding[(size_t) i].active = extra > 0.0f;
        rounding[(size_t) i].coefficient = a;
        if (extra > 0.0f)
        {
            const double ad = (double) a;
            rounding[(size_t) i].plan.set (-ad, 1.0 - ad * ad, 1.0, ad);
        }
    }
    roundingState.assign ((size_t) numCh, 0.0);

    requestedIndex.store (std::clamp (requestedIndex.load(), 0, numFactors - 1));
    activeIndex = requestedIndex.load();
    reset();
}

void Oversampler::reset() noexcept
{
    for (auto& s : stages) { s.up.reset(); s.down.reset(); }
    std::fill (roundingState.begin(), roundingState.end(), 0.0);
}

void Oversampler::setFactorIndex (int index) noexcept
{
    requestedIndex.store (std::clamp (index, 0, numFactors - 1));
}

int Oversampler::getLatencySamples (int factorIndex) const noexcept
{
    return latencies[(size_t) std::clamp (factorIndex, 0, numFactors - 1)];
}

juce::dsp::AudioBlock<float> Oversampler::processUp (const juce::dsp::AudioBlock<const float>& input) noexcept
{
    const int requested = requestedIndex.load (std::memory_order_relaxed);
    if (requested != activeIndex)
    {
        activeIndex = requested;
        reset(); // no allocation
    }

    const int n = (int) input.getNumSamples(), channels = (int) input.getNumChannels();
    jassert (n <= maxBlock && channels <= numCh);
    if (numCh == 0 || n > maxBlock || channels > numCh)
        return {};

    for (int c = 0; c < channels; ++c)
    {
        const float* in = input.getChannelPointer ((size_t) c);
        if (activeIndex == 0)
            std::memcpy (buffers[0][(size_t) c].data(), in, (size_t) n * sizeof (float));
        for (int s = 0; s < activeIndex; ++s)
        {
            float* out = buffers[(size_t) s + 1][(size_t) c].data();
            up (stages[(size_t) s].up, c, in, out, n << s);
            in = out;
        }
    }
    return { pointers[(size_t) activeIndex].data(), (size_t) numCh, (size_t) (n << activeIndex) };
}

void Oversampler::processDown (juce::dsp::AudioBlock<float>& output) noexcept
{
    const int n = (int) output.getNumSamples(), channels = (int) output.getNumChannels();
    jassert (n <= maxBlock && channels <= numCh);
    if (n > maxBlock || channels > numCh)
        return;

    const auto& round = rounding[(size_t) activeIndex];
    for (int c = 0; c < channels; ++c)
    {
        float* out = output.getChannelPointer ((size_t) c);
        if (activeIndex == 0)
            std::memcpy (out, buffers[0][(size_t) c].data(), (size_t) n * sizeof (float));
        for (int s = activeIndex - 1; s >= 0; --s)
            down (stages[(size_t) s].down, c, buffers[(size_t) s + 1][(size_t) c].data(), s > 0 ? buffers[(size_t) s][(size_t) c].data() : out, n << s);
    }
    if (round.active)
    {
        int c = 0;
        for (; c + 2 <= channels; c += 2)
            round.plan.processStereo (roundingState[(size_t) c], roundingState[(size_t) c + 1],
                                      output.getChannelPointer ((size_t) c), output.getChannelPointer ((size_t) c + 1), n);
        for (; c < channels; ++c)
            round.plan.processMono (roundingState[(size_t) c], output.getChannelPointer ((size_t) c), n);
    }
}

} // namespace st::dsp
