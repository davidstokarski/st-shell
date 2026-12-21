namespace st::dsp
{

namespace
{
    constexpr double kParamRampMs = 20.0;

    inline float inverseRatio (float r) noexcept
    {
        return r >= UpDownCompressor::kInfiniteRatio ? 0.0f : 1.0f / std::max (1.0f, r);
    }
} // namespace

//==============================================================================
float UpDownCompressor::curveGainDb (float x, const Curve& c) noexcept
{
    const float W = c.knee;
    float g = 0.0f;

    // Downward (reduction above threshold): downSlope = 1/R - 1 <= 0
    {
        const float d = x - c.downT;
        if (W > 0.0f && 2.0f * std::abs (d) <= W)
        {
            const float t = d + 0.5f * W;
            g += c.downSlope * t * t / (2.0f * W);
        }
        else if (d > 0.0f)
        {
            g += c.downSlope * d;
        }
    }

    // Upward (boost below threshold): upSlope = 1 - 1/R >= 0
    {
        const float d = c.upT - x;
        float u = 0.0f;
        if (W > 0.0f && 2.0f * std::abs (d) <= W)
        {
            const float t = d + 0.5f * W;
            u = c.upSlope * t * t / (2.0f * W);
        }
        else if (d > 0.0f)
        {
            u = c.upSlope * d;
        }

        if (u > 0.0f)
        {
            u = std::min (u, c.maxUp);
            if (c.fadeDb > 0.0f)
            {
                const float t = std::clamp ((x - c.floorDb) / c.fadeDb, 0.0f, 1.0f);
                u *= t * t * (3.0f - 2.0f * t);
            }
            else if (x <= c.floorDb)
            {
                u = 0.0f;
            }
            g += u;
        }
    }

    return g * c.depth;
}

/** curveGainDb() without branches: precomputed reciprocals, zero divisions. */
inline float UpDownCompressor::blockGainDb (float x, const Curve& c) noexcept
{
    const float W = c.knee, half = 0.5f * W, invTwoW = c.invTwoW;
    auto bend = [=] (float d, float slope)
    {
        const float t = d + half;
        const float inKnee = slope * t * t * invTwoW;
        const float past = d > 0.0f ? slope * d : 0.0f;
        const bool knee = W > 0.0f && 2.0f * std::abs (d) <= W;
        return knee ? inKnee : past;
    };
    const float down = bend (x - c.downT, c.downSlope);
    float u = bend (c.upT - x, c.upSlope);
    u = u < c.maxUp ? u : c.maxUp;
    float t = (x - c.floorDb) * c.invFadeDb;
    t = t < 0.0f ? 0.0f : t;
    t = t > 1.0f ? 1.0f : t;
    const float faded = u * (t * t * (3.0f - 2.0f * t));
    const float gated = x <= c.floorDb ? 0.0f : u;
    const float up = c.fadeDb > 0.0f ? faded : gated;
    return (u > 0.0f ? down + up : down) * c.depth;
}

inline Float4 UpDownCompressor::blockGainDb4 (Float4 x, const Curve& c) noexcept
{
    const Float4 zero = four (0.0f), one = four (1.0f), two = four (2.0f);
    const Float4 W = four (c.knee), half = four (0.5f * c.knee), invTwoW = four (c.invTwoW);
    const bool hasKnee = c.knee > 0.0f;
    auto bend = [&] (Float4 d, Float4 slope) noexcept
    {
        const Float4 past = ifLarger (d, zero, slope * d, zero);
        if (! hasKnee) return past;
        const Float4 t = d + half;
        const Float4 inKnee = slope * (t * t) * invTwoW;
        // in knee iff 2*|d| <= W, i.e. !(2*|d| > W)
        return ifLarger (two * magnitude (d), W, past, inKnee);
    };
    const Float4 down = bend (x - four (c.downT), four (c.downSlope));
    Float4 u = smaller (bend (four (c.upT) - x, four (c.upSlope)), four (c.maxUp));
    Float4 up;
    if (c.fadeDb > 0.0f)
    {
        Float4 t = smaller (larger ((x - four (c.floorDb)) * four (c.invFadeDb), zero), one);
        up = u * (t * t * (four (3.0f) - two * t));
    }
    else
    {
        up = ifLarger (x, four (c.floorDb), u, zero);
    }
    const Float4 total = ifLarger (u, zero, down + up, down);
    return total * four (c.depth);
}

float UpDownCompressor::computeStaticGainDb (float inputDb, const Params& p) noexcept
{
    const float knee = std::max (0.0f, p.kneeDb);
    const float fade = std::max (0.0f, p.upwardFloorFadeDb);
    const Curve c { p.downThresholdDb, inverseRatio (p.downRatio) - 1.0f,
                    p.upThresholdDb,   1.0f - inverseRatio (p.upRatio),
                    knee, knee > 0.0f ? 0.5f / knee : 0.0f,
                    std::max (0.0f, p.maxUpwardGainDb),
                    p.upwardFloorDb, fade, fade > 0.0f ? 1.0f / fade : 0.0f,
                    std::clamp (p.depth, -1.0f, 1.0f) };
    return curveGainDb (inputDb, c);
}

UpDownCompressor::Curve UpDownCompressor::currentCurve() const noexcept
{
    const float knee = smoothers[sKnee].getCurrent();
    const float fade = std::max (0.0f, params.upwardFloorFadeDb);
    return { smoothers[sDownT].getCurrent(), smoothers[sDownSlope].getCurrent(),
             smoothers[sUpT].getCurrent(),   smoothers[sUpSlope].getCurrent(),
             knee, knee > 0.0f ? 0.5f / knee : 0.0f,
             smoothers[sMaxUp].getCurrent(),
             params.upwardFloorDb, fade, fade > 0.0f ? 1.0f / fade : 0.0f,
             smoothers[sDepth].getCurrent() };
}

//==============================================================================
void UpDownCompressor::prepare (double sampleRate, int /*maxBlockSize*/, int numChannels)
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    numCh = std::clamp (numChannels, 1, kMaxChannels);
    for (auto& s : smoothers)
        s.prepare (fs, kParamRampMs);
    firstBlock = true;
    setParams (params);
    reset();
}

void UpDownCompressor::reset() noexcept
{
    env.fill (0.0f);
    meanSq.fill (0.0f);
    meterGainDb.store (0.0f);
    meterLevelDb.store (kMinusInfDb);
}

void UpDownCompressor::updateBallistics() noexcept
{
    attCoeff = onePoleCoeff (params.attackMs, fs);
    relCoeff = onePoleCoeff (params.releaseMs, fs);
    rmsCoeff = onePoleCoeff (std::max (0.1f, params.rmsWindowMs), fs);
    rmsPlan.set (1.0 - (double) rmsCoeff, (double) rmsCoeff, 1.0 - (double) rmsCoeff, (double) rmsCoeff);
}

void UpDownCompressor::setParams (const Params& p) noexcept
{
    params = p;
    const float targets[kNumSmoothers] = {
        p.downThresholdDb,
        inverseRatio (p.downRatio) - 1.0f,
        p.upThresholdDb,
        1.0f - inverseRatio (p.upRatio),
        std::max (0.0f, p.kneeDb),
        std::max (0.0f, p.maxUpwardGainDb),
        std::clamp (p.depth, -1.0f, 1.0f),
        std::clamp (p.stereoLink, 0.0f, 1.0f),
        std::clamp (p.rmsBlend, 0.0f, 1.0f)
    };

    for (int i = 0; i < kNumSmoothers; ++i)
    {
        if (firstBlock)
            smoothers[(size_t) i].setCurrentAndTarget (targets[i]);
        else
            smoothers[(size_t) i].setTarget (targets[i]);
    }
    updateBallistics();
}

//==============================================================================
void UpDownCompressor::process (juce::AudioBuffer<float>& audio, int numSamples, const juce::AudioBuffer<float>* detector) noexcept
{
    FastNoDenormals noDenormals;
    firstBlock = false;

    const int chans = std::min (numCh, audio.getNumChannels());
    if (chans <= 0 || numSamples <= 0)
        return;

    std::array<float*, kMaxChannels> out {};
    std::array<const float*, kMaxChannels> det {};
    for (int ch = 0; ch < chans; ++ch)
    {
        out[(size_t) ch] = audio.getWritePointer (ch);
        if (detector != nullptr && detector->getNumChannels() > 0)
            det[(size_t) ch] = detector->getReadPointer (std::min (ch, detector->getNumChannels() - 1));
        else
            det[(size_t) ch] = out[(size_t) ch];
    }

    std::array<float, kMaxChannels> lastGain {};

    auto anySmoothing = [this]
    {
        for (auto& s : smoothers)
            if (s.isSmoothing())
                return true;
        return false;
    };

    int n = 0;
    while (n < numSamples && anySmoothing())   // settings on the move: sample by sample
    {
        for (auto& s : smoothers)
            s.getNext();
        const Curve curve = currentCurve();
        const float link = smoothers[sLink].getCurrent();
        const float blend = smoothers[sBlend].getCurrent();

        // Detection (all channels read before any is written -> detector may alias audio).
        std::array<float, kMaxChannels> d {};
        float dMax = 0.0f;
        for (int ch = 0; ch < chans; ++ch)
        {
            const float x = det[(size_t) ch][n];
            const float a = std::abs (x);
            float& ms = meanSq[(size_t) ch];
            ms += rmsCoeff * (x * x - ms);
            const float v = blend > 0.0f ? a + blend * (std::sqrt (ms) - a) : a;
            d[(size_t) ch] = v;
            dMax = std::max (dMax, v);
        }

        for (int ch = 0; ch < chans; ++ch)
        {
            const float dl = d[(size_t) ch] + link * (dMax - d[(size_t) ch]);
            float& e = env[(size_t) ch];
            e += (dl > e ? attCoeff : relCoeff) * (dl - e);
            const float g = curveGainDb (fastGainToDb (e), curve);
            out[(size_t) ch][n] *= fastDbToGain (g);
            lastGain[(size_t) ch] = g;
        }
        ++n;
    }
    for (; n < numSamples; n += kPiece)
    {
        std::array<float*, kMaxChannels> o {};
        std::array<const float*, kMaxChannels> i {};
        for (int ch = 0; ch < chans; ++ch)
        {
            o[(size_t) ch] = out[(size_t) ch] + n;
            i[(size_t) ch] = det[(size_t) ch] + n;
        }
        processSteady (o.data(), i.data(), chans, std::min (kPiece, numSamples - n), lastGain.data());
    }

    // Denormal flush + meters.
    float meterGain = 0.0f, meterLevel = kMinusInfDb;
    for (int ch = 0; ch < chans; ++ch)
    {
        if (env[(size_t) ch] < 1.0e-9f)    env[(size_t) ch] = 0.0f;
        if (meanSq[(size_t) ch] < 1.0e-18f) meanSq[(size_t) ch] = 0.0f;
        if (std::abs (lastGain[(size_t) ch]) > std::abs (meterGain))
            meterGain = lastGain[(size_t) ch];
        meterLevel = std::max (meterLevel, gainToDb (env[(size_t) ch]));
    }
    meterGainDb.store (meterGain, std::memory_order_relaxed);
    meterLevelDb.store (meterLevel, std::memory_order_relaxed);
}

/** No setting moves: detection, ballistics and gain one after the other, each over the whole piece. */
void UpDownCompressor::processSteady (float* const* out, const float* const* det, int chans, int n, float* lastGain) noexcept
{
    const Curve curve = currentCurve();
    const float link = smoothers[sLink].getCurrent(), blend = smoothers[sBlend].getCurrent();
    const float rms = rmsCoeff, att = attCoeff, rel = relCoeff;
    alignas (16) float level[kMaxChannels][kPiece], loudest[kPiece];

    auto follow = [=] (float d, float max, float& e) noexcept
    {
        const float dl = d + link * (max - d);
        e += (dl > e ? att : rel) * (dl - e);
        return e;
    };

    if (chans == 2)
    {
        const float* a = det[0];
        const float* b = det[1];
        float e0 = env[0], e1 = env[1];
        const bool sharedGain = link >= 1.0f && juce::exactlyEqual (e0, e1);
        if (blend > 0.0f)
        {
            // Mean-square filter is an LTI 1-pole; run via cached BlockPolePlan in stereo, then SIMD sqrt + blend.
            alignas (16) float sq0[kPiece], sq1[kPiece];
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 va = load4 (a + i), vb = load4 (b + i);
                store4 (sq0 + i, va * va);
                store4 (sq1 + i, vb * vb);
            }
            for (; i < n; ++i) { sq0[i] = a[i] * a[i]; sq1[i] = b[i] * b[i]; }
            double m0 = meanSq[0], m1 = meanSq[1];
            rmsPlan.processStereo (m0, m1, sq0, sq1, n);
            meanSq[0] = (float) m0; meanSq[1] = (float) m1;

            const Float4 vb = four (blend), vZero = four (0.0f);
            i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 aa = magnitude (load4 (a + i)), ab = magnitude (load4 (b + i));
                const Float4 r0 = squareRoot (larger (load4 (sq0 + i), vZero));
                const Float4 r1 = squareRoot (larger (load4 (sq1 + i), vZero));
                store4 (sq0 + i, aa + vb * (r0 - aa));
                store4 (sq1 + i, ab + vb * (r1 - ab));
            }
            for (; i < n; ++i)
            {
                const float aa = std::abs (a[i]), ab = std::abs (b[i]);
                sq0[i] = aa + blend * (std::sqrt (std::max (0.0f, sq0[i])) - aa);
                sq1[i] = ab + blend * (std::sqrt (std::max (0.0f, sq1[i])) - ab);
            }
            if (sharedGain)
            {
                for (int k = 0; k < n; ++k)
                {
                    const float mx = sq0[k] > sq1[k] ? sq0[k] : sq1[k];
                    e0 += (mx > e0 ? att : rel) * (mx - e0);
                    level[0][k] = e0;
                }
                env[0] = env[1] = e0;
            }
            else
            {
                for (int k = 0; k < n; ++k)
                {
                    const float l = sq0[k], r = sq1[k], mx = l > r ? l : r;
                    level[0][k] = follow (l, mx, e0);
                    level[1][k] = follow (r, mx, e1);
                }
                env[0] = e0; env[1] = e1;
            }
        }
        else
        {
            double m0 = meanSq[0], m1 = meanSq[1];
            rmsPlan.advanceStereoSquared (m0, m1, a, b, n);
            meanSq[0] = (float) m0; meanSq[1] = (float) m1;
            if (sharedGain)
            {
                for (int k = 0; k < n; ++k)
                {
                    const float l = std::abs (a[k]), r = std::abs (b[k]), mx = l > r ? l : r;
                    e0 += (mx > e0 ? att : rel) * (mx - e0);
                    level[0][k] = e0;
                }
                env[0] = env[1] = e0;
            }
            else
            {
                for (int k = 0; k < n; ++k)
                {
                    const float l = std::abs (a[k]), r = std::abs (b[k]), mx = l > r ? l : r;
                    level[0][k] = follow (l, mx, e0);
                    level[1][k] = follow (r, mx, e1);
                }
                env[0] = e0; env[1] = e1;
            }
        }

        const Float4 tiny = four (1.0e-30f), floor = four (kMinusInfDb);
        const Float4 loDb = four (-755.0f), hiDb = four (764.0f);
        if (sharedGain)
        {
            float* g = level[0];
            float* o0 = out[0];
            float* o1 = out[1];
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 db = larger (quickGainToDb (larger (load4 (g + i), tiny)), floor);
                const Float4 gr = blockGainDb4 (db, curve);
                store4 (g + i, gr);
                const Float4 lin = quickDbToGain (larger (smaller (gr, hiDb), loDb));
                store4 (o0 + i, load4 (o0 + i) * lin);
                store4 (o1 + i, load4 (o1 + i) * lin);
            }
            for (; i < n; ++i)
            {
                const float gr = blockGainDb (quickGainToDb (g[i]), curve);
                g[i] = gr;
                const float lin = quickDbToGain (gr);
                o0[i] *= lin;
                o1[i] *= lin;
            }
            lastGain[0] = lastGain[1] = g[n - 1];
            return;
        }
        for (int ch = 0; ch < 2; ++ch)
        {
            float* g = level[ch];
            float* o = out[ch];
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 db = larger (quickGainToDb (larger (load4 (g + i), tiny)), floor);
                const Float4 gr = blockGainDb4 (db, curve);
                store4 (g + i, gr);
                store4 (o + i, load4 (o + i) * quickDbToGain (larger (smaller (gr, hiDb), loDb)));
            }
            for (; i < n; ++i)
            {
                const float gr = blockGainDb (quickGainToDb (g[i]), curve);
                g[i] = gr;
                o[i] *= quickDbToGain (gr);
            }
            lastGain[ch] = g[n - 1];
        }
        return;
    }

    std::fill_n (loudest, n, 0.0f);
    for (int ch = 0; ch < chans; ++ch)
    {
        if (blend > 0.0f)
        {
            float m = meanSq[(size_t) ch];
            for (int i = 0; i < n; ++i)
            {
                const float x = det[ch][i], a = std::abs (x);
                m += rms * (x * x - m);
                const float v = a + blend * (std::sqrt (m) - a);
                level[ch][i] = v;
                loudest[i] = std::max (loudest[i], v);
            }
            meanSq[(size_t) ch] = m;
        }
        else
        {
            for (int i = 0; i < n; ++i)
            {
                const float a = std::abs (det[ch][i]);
                level[ch][i] = a;
                loudest[i] = std::max (loudest[i], a);
            }
        }
    }
    for (int ch = 0; ch < chans; ++ch)
    {
        float e = env[(size_t) ch];
        for (int i = 0; i < n; ++i) level[ch][i] = follow (level[ch][i], loudest[i], e);
        env[(size_t) ch] = e;
    }

    const Float4 tiny = four (1.0e-30f), floor = four (kMinusInfDb);
    const Float4 loDb = four (-755.0f), hiDb = four (764.0f);
    for (int ch = 0; ch < chans; ++ch)
    {
        float* g = level[ch];
        float* o = out[ch];
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            const Float4 db = larger (quickGainToDb (larger (load4 (g + i), tiny)), floor);
            const Float4 gr = blockGainDb4 (db, curve);
            store4 (g + i, gr);
            store4 (o + i, load4 (o + i) * quickDbToGain (larger (smaller (gr, hiDb), loDb)));
        }
        for (; i < n; ++i)
        {
            const float gr = blockGainDb (quickGainToDb (g[i]), curve);
            g[i] = gr;
            o[i] *= quickDbToGain (gr);
        }
        lastGain[ch] = g[n - 1];
    }
}

} // namespace st::dsp
