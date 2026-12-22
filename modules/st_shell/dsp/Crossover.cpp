namespace st::dsp
{

namespace
{
    constexpr double kSqrt2 = 1.4142135623730951;
    constexpr double kKa = 0.7653668647301796;  // 2 sin(pi/8)  -> Q 1.3066
    constexpr double kKb = 1.8477590650225735;  // 2 sin(3pi/8) -> Q 0.5412

    constexpr std::array<float, Crossover::kMaxCrossovers> kDefaultFreqs { 100.0f, 400.0f, 1600.0f, 4000.0f,
                                                                           7000.0f, 10000.0f, 14000.0f };

    inline Double2 flushPair (Double2 x) noexcept
    {
        return pair (st::dsp::flushDenormal (first (x)), st::dsp::flushDenormal (second (x)));
    }
} // namespace

Crossover::Crossover()
{
    for (size_t i = 0; i < freqTarget.size(); ++i)
        freqTarget[i].store (kDefaultFreqs[i]);
}

void Crossover::constrainFrequencies (float* f, int n, double sampleRate) noexcept
{
    if (n <= 0)
        return;
    const float lo = kMinFrequencyHz;
    const float hi = std::max (lo, (float) (kMaxFrequencyRatio * sampleRate));
    const float r = kMinNeighbourRatio;

    for (int i = 0; i < n; ++i)
    {
        float v = std::isfinite (f[i]) ? std::clamp (f[i], lo, hi) : lo;
        if (i > 0)
            v = std::max (v, f[i - 1] * r);
        f[i] = v;
    }
    f[n - 1] = std::min (f[n - 1], hi);
    for (int i = n - 2; i >= 0; --i)
        f[i] = std::min (f[i], f[i + 1] / r);
    for (int i = 0; i < n; ++i)   // only matters if the range can't fit n crossovers
        f[i] = std::max (f[i], lo);
}

//==============================================================================
void Crossover::prepare (double sampleRate, int /*maxBlockSize*/, int numChannels)
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    sampleRateAtomic.store (fs);
    numCh = std::max (1, numChannels);
    state.assign ((size_t) (numCh + 1) / 2, PairState {});
    activeBands = 0; // forces snapping of all smoothed frequencies at the next process()
    reset();
}

void Crossover::reset() noexcept
{
    for (auto& s : state)
        s = PairState {};
    activeBands = 0;
    freqsDirty = true;
    smoothingActive = false;
}

void Crossover::setNumBands (int n) noexcept          { numBandsTarget.store (std::clamp (n, 1, kMaxBands)); }
void Crossover::setSlope (Slope s) noexcept           { slopeTarget.store ((int) s); }
void Crossover::setSmoothingTimeMs (float ms) noexcept { smoothingMs.store (std::max (0.0f, ms)); }

void Crossover::setCrossoverFrequency (int index, float hz) noexcept
{
    if (index >= 0 && index < kMaxCrossovers && std::isfinite (hz))
        freqTarget[(size_t) index].store (hz);
}

float Crossover::getCrossoverFrequency (int index) const noexcept
{
    return (index >= 0 && index < kMaxCrossovers) ? freqTarget[(size_t) index].load() : 0.0f;
}

//==============================================================================
void Crossover::updateCoeffs (int i) noexcept
{
    const double f = std::exp2 (curLog2[(size_t) i]);
    const double g = std::tan (kPi * f / fs);
    auto& c = coeffs[(size_t) i];

    auto svfCoeffs = [g] (double k, double& a1, double& a2, double& a3)
    {
        a1 = 1.0 / (1.0 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    };

    double a1, a2, a3;
    if (activeSlope == Slope::db12)
    {
        svfCoeffs (2.0, a1, a2, a3);
        c.lr2Split.setSvf (a1, a2, a3, 0.0, 0.0, 1.0, -1.0, 2.0, 1.0);
        const double opG = g / (1.0 + g);
        c.lr2Ap.set (1.0 - 2.0 * opG, 2.0 * opG, 2.0 - 2.0 * opG, 2.0 * opG - 1.0);
    }
    else if (activeSlope == Slope::db24)
    {
        svfCoeffs (kSqrt2, a1, a2, a3);
        c.lr4Split0.setSvf (a1, a2, a3, 0.0, 0.0, 1.0, 1.0, -kSqrt2, -1.0);
        c.lr4Lp = BlockSectionPlan::fromSvf (a1, a2, a3, 0.0, 0.0, 1.0);
        c.lr4Hp = BlockSectionPlan::fromSvf (a1, a2, a3, 1.0, -kSqrt2, -1.0);
        c.lr4Ap = BlockSectionPlan::fromSvf (a1, a2, a3, 1.0, -2.0 * kSqrt2, 0.0);
    }
    else
    {
        svfCoeffs (kKa, a1, a2, a3);
        c.lr8Split0.setSvf (a1, a2, a3, 0.0, 0.0, 1.0, 1.0, -kKa, -1.0);
        c.lr8LpA = BlockSectionPlan::fromSvf (a1, a2, a3, 0.0, 0.0, 1.0);
        c.lr8HpA = BlockSectionPlan::fromSvf (a1, a2, a3, 1.0, -kKa, -1.0);
        c.lr8ApA = BlockSectionPlan::fromSvf (a1, a2, a3, 1.0, -2.0 * kKa, 0.0);

        svfCoeffs (kKb, a1, a2, a3);
        c.lr8LpB = BlockSectionPlan::fromSvf (a1, a2, a3, 0.0, 0.0, 1.0);
        c.lr8HpB = BlockSectionPlan::fromSvf (a1, a2, a3, 1.0, -kKb, -1.0);
        c.lr8ApB = BlockSectionPlan::fromSvf (a1, a2, a3, 1.0, -2.0 * kKb, 0.0);
    }

    coeffLog2[(size_t) i] = curLog2[(size_t) i];
}

void Crossover::applyPendingStructureChanges() noexcept
{
    const int nb = numBandsTarget.load (std::memory_order_relaxed);
    const auto sl = (Slope) slopeTarget.load (std::memory_order_relaxed);
    const int nS = nb - 1;

    std::array<float, kMaxCrossovers> f {};
    bool changed = freqsDirty || (nb != activeBands);
    for (int i = 0; i < nS; ++i)
    {
        f[(size_t) i] = freqTarget[(size_t) i].load (std::memory_order_relaxed);
        if (! juce::exactlyEqual (f[(size_t) i], lastRawFreqs[(size_t) i]))
            changed = true;
    }

    if (changed)
    {
        for (int i = 0; i < nS; ++i) lastRawFreqs[(size_t) i] = f[(size_t) i];
        freqsDirty = false;
        constrainFrequencies (f.data(), nS, fs);
        smoothingActive = false;
        for (int i = 0; i < nS; ++i)
        {
            tgtLog2[(size_t) i] = std::log2 ((double) f[(size_t) i]);
            if (activeBands > 0 && ! juce::exactlyEqual (curLog2[(size_t) i], tgtLog2[(size_t) i]))
                smoothingActive = true;
        }
    }

    if (activeBands == 0)
    {
        // First block after prepare/reset: snap everything.
        activeSlope = sl;
        for (int i = 0; i < nS; ++i)
        {
            curLog2[(size_t) i] = tgtLog2[(size_t) i];
            updateCoeffs (i);
        }
        activeBands = nb;
        smoothingActive = false;
        return;
    }

    if (sl != activeSlope)
    {
        const bool toLR8 = (sl == Slope::db48 && activeSlope != Slope::db48);
        const bool apKindChanged = ((sl == Slope::db12) != (activeSlope == Slope::db12));
        for (auto& cs : state)
        {
            for (auto& sp : cs.split)
            {
                if (toLR8)
                    for (int s : { 2, 3, 5, 6 })
                        sp.sec[(size_t) s] = {};
                if (activeSlope == Slope::db12) // LR2 used section 0 only
                    sp.sec[1] = sp.sec[4] = {};
            }
            for (auto& row : cs.ap)
                for (auto& a : row)
                {
                    if (apKindChanged) a = {};
                    else if (toLR8)    a.sec[1] = {};
                }
        }
        activeSlope = sl;
        for (int i = 0; i < std::min (activeBands - 1, nS); ++i)
            updateCoeffs (i);
    }

    if (nb != activeBands)
    {
        const int oldS = activeBands - 1;
        for (int j = oldS; j < nS; ++j)  // newly activated crossovers
        {
            for (auto& cs : state)
            {
                cs.split[(size_t) j] = {};
                for (int b = 0; b < j; ++b)
                    cs.ap[(size_t) b][(size_t) j] = {};
            }
            curLog2[(size_t) j] = tgtLog2[(size_t) j];
            updateCoeffs (j);
        }
        activeBands = nb;
    }
}

void Crossover::advanceSmoothing (int len) noexcept
{
    const int nS = activeBands - 1;
    const double tauSamples = (double) smoothingMs.load (std::memory_order_relaxed) * 0.001 * fs;
    const double alpha = tauSamples <= 1.0 ? 1.0 : 1.0 - std::exp (-(double) len / tauSamples);

    bool stillMoving = false;
    for (int i = 0; i < nS; ++i)
    {
        auto& cur = curLog2[(size_t) i];
        const double tgt = tgtLog2[(size_t) i];
        if (! juce::exactlyEqual (cur, tgt))
        {
            cur += alpha * (tgt - cur);
            if (std::abs (tgt - cur) < 1.0e-5)
                cur = tgt;
            else
                stillMoving = true;
        }
        if (! juce::exactlyEqual (cur, coeffLog2[(size_t) i]))
            updateCoeffs (i);
    }
    smoothingActive = stillMoving;
}

//==============================================================================
template <int SlopeIdx>
void Crossover::processRange (PairState& ps, const float* inA, const float* inB, float* const* outA, float* const* outB, int len, bool alone) noexcept
{
    constexpr int kTile = 64;
    const int nS = activeBands - 1;
    Double2 rest[kTile], lo[kTile];

    auto writeBand = [alone] (const Double2* src, float* dstA, float* dstB, int m) noexcept
    {
        int i = 0;
        if (alone)
        {
            for (; i + 4 <= m; i += 4)
                store4 (dstA + i, narrow (zipLow (src[i], src[i + 1]), zipLow (src[i + 2], src[i + 3])));
            for (; i < m; ++i) dstA[i] = (float) first (src[i]);
        }
        else
        {
            for (; i + 4 <= m; i += 4)
            {
                store4 (dstA + i, narrow (zipLow (src[i], src[i + 1]), zipLow (src[i + 2], src[i + 3])));
                store4 (dstB + i, narrow (zipHigh (src[i], src[i + 1]), zipHigh (src[i + 2], src[i + 3])));
            }
            for (; i < m; ++i)
            {
                dstA[i] = (float) first (src[i]);
                dstB[i] = (float) second (src[i]);
            }
        }
    };

    for (int off = 0; off < len; off += kTile)
    {
        const int m = std::min (kTile, len - off);
        int i = 0;
        if (alone)
        {
            const Double2 zero = pair (0.0);
            for (; i + 4 <= m; i += 4)
            {
                Double2 l01, l23;
                widen (load4 (inA + off + i), l01, l23);
                rest[i]     = zipLow (l01, zero);
                rest[i + 1] = zipHigh (l01, zero);
                rest[i + 2] = zipLow (l23, zero);
                rest[i + 3] = zipHigh (l23, zero);
            }
            for (; i < m; ++i) rest[i] = pair ((double) inA[off + i], 0.0);
        }
        else
        {
            for (; i + 4 <= m; i += 4)
            {
                Double2 l01, l23, r01, r23;
                widen (load4 (inA + off + i), l01, l23);
                widen (load4 (inB + off + i), r01, r23);
                rest[i]     = zipLow (l01, r01);
                rest[i + 1] = zipHigh (l01, r01);
                rest[i + 2] = zipLow (l23, r23);
                rest[i + 3] = zipHigh (l23, r23);
            }
            for (; i < m; ++i) rest[i] = pair ((double) inA[off + i], (double) inB[off + i]);
        }

        for (int k = 0; k < nS; ++k)
        {
            const auto& c = coeffs[(size_t) k];
            auto& sec = ps.split[(size_t) k].sec;

            if constexpr (SlopeIdx == 0)
            {
                c.lr2Split.processDouble2 (sec[0].s1, sec[0].s2, rest, lo, rest, m);
            }
            else if constexpr (SlopeIdx == 1)
            {
                c.lr4Split0.processDouble2 (sec[0].s1, sec[0].s2, rest, lo, rest, m);
                c.lr4Lp.processDouble2 (sec[1].s1, sec[1].s2, lo, m);
                c.lr4Hp.processDouble2 (sec[4].s1, sec[4].s2, rest, m);
            }
            else
            {
                c.lr8Split0.processDouble2 (sec[0].s1, sec[0].s2, rest, lo, rest, m);
                c.lr8LpB.processDouble2 (sec[1].s1, sec[1].s2, lo, m);
                c.lr8LpA.processDouble2 (sec[2].s1, sec[2].s2, lo, m);
                c.lr8LpB.processDouble2 (sec[3].s1, sec[3].s2, lo, m);
                c.lr8HpB.processDouble2 (sec[4].s1, sec[4].s2, rest, m);
                c.lr8HpA.processDouble2 (sec[5].s1, sec[5].s2, rest, m);
                c.lr8HpB.processDouble2 (sec[6].s1, sec[6].s2, rest, m);
            }

            auto& apRow = ps.ap[(size_t) k];
            for (int j = k + 1; j < nS; ++j)
            {
                const auto& cj = coeffs[(size_t) j];
                auto& a = apRow[(size_t) j].sec;
                if constexpr (SlopeIdx == 0)
                    cj.lr2Ap.processDouble2 (a[0].s1, lo, m);
                else if constexpr (SlopeIdx == 1)
                    cj.lr4Ap.processDouble2 (a[0].s1, a[0].s2, lo, m);
                else
                {
                    cj.lr8ApA.processDouble2 (a[0].s1, a[0].s2, lo, m);
                    cj.lr8ApB.processDouble2 (a[1].s1, a[1].s2, lo, m);
                }
            }

            writeBand (lo, outA[k] + off, alone ? nullptr : outB[k] + off, m);
        }

        writeBand (rest, outA[nS] + off, alone ? nullptr : outB[nS] + off, m);
    }
}

void Crossover::process (const juce::AudioBuffer<float>& input, juce::AudioBuffer<float>* bandOutputs, int numSamples) noexcept
{
    if (state.empty() || bandOutputs == nullptr || numSamples <= 0)
        return;

    FastNoDenormals noDenormals;
    applyPendingStructureChanges();

    const int nb = activeBands;
    const int chans = std::min (numCh, input.getNumChannels());

    if (nb == 1)
    {
        for (int ch = 0; ch < chans; ++ch)
            if (bandOutputs[0].getWritePointer (ch) != input.getReadPointer (ch))
                bandOutputs[0].copyFrom (ch, 0, input, ch, 0, numSamples);
        return;
    }

    auto runChunk = [&] (int start, int len)
    {
        for (int ch = 0; ch < chans; ch += 2)
        {
            const bool alone = ch + 1 >= chans;
            std::array<float*, kMaxBands> outA {}, outB {};
            for (int b = 0; b < nb; ++b)
            {
                outA[(size_t) b] = bandOutputs[b].getWritePointer (ch, start);
                outB[(size_t) b] = alone ? nullptr : bandOutputs[b].getWritePointer (ch + 1, start);
            }
            const float* inA = input.getReadPointer (ch, start);
            const float* inB = alone ? nullptr : input.getReadPointer (ch + 1, start);
            auto& ps = state[(size_t) ch / 2];

            switch (activeSlope)
            {
                case Slope::db12: processRange<0> (ps, inA, inB, outA.data(), outB.data(), len, alone); break;
                case Slope::db24: processRange<1> (ps, inA, inB, outA.data(), outB.data(), len, alone); break;
                case Slope::db48: processRange<2> (ps, inA, inB, outA.data(), outB.data(), len, alone); break;
            }
        }
    };

    if (! smoothingActive)
    {
        runChunk (0, numSamples);
    }
    else
    {
        for (int start = 0; start < numSamples; start += kCoeffUpdateInterval)
        {
            const int len = std::min (kCoeffUpdateInterval, numSamples - start);
            advanceSmoothing (len);
            runChunk (start, len);
        }
    }

    // Flush near-denormal states once per block (cheap insurance on platforms where
    // FTZ does not cover doubles).
    const size_t nS = (size_t) nb - 1;
    for (int ch = 0; ch < chans; ch += 2)
    {
        auto& ps = state[(size_t) ch / 2];
        for (size_t k = 0; k < nS; ++k)
        {
            for (auto& s : ps.split[k].sec) { s.s1 = flushPair (s.s1); s.s2 = flushPair (s.s2); }
            for (size_t j = k + 1; j < nS; ++j)
                for (auto& s : ps.ap[k][j].sec) { s.s1 = flushPair (s.s1); s.s2 = flushPair (s.s2); }
        }
    }
}

//==============================================================================
std::complex<double> Crossover::getBandResponse (int band, double hz) const noexcept
{
    const int nb = numBandsTarget.load (std::memory_order_relaxed);
    const auto sl = (Slope) slopeTarget.load (std::memory_order_relaxed);
    const double sr = sampleRateAtomic.load (std::memory_order_relaxed);
    const int nS = nb - 1;

    if (band < 0 || band >= nb)
        return 0.0;
    if (nb == 1)
        return 1.0;

    std::array<float, kMaxCrossovers> f {};
    for (int i = 0; i < nS; ++i)
        f[(size_t) i] = freqTarget[(size_t) i].load (std::memory_order_relaxed);
    constrainFrequencies (f.data(), nS, sr);

    const double wEval = std::tan (kPi * std::clamp (hz, 0.0, 0.4999999 * sr) / sr);

    std::complex<double> h = 1.0;
    for (int j = 0; j < nS; ++j)
    {
        const double g = std::tan (kPi * (double) f[(size_t) j] / sr);
        const std::complex<double> s (0.0, wEval / g);
        const auto s2 = s * s;

        std::complex<double> lo, hi, ap;
        switch (sl)
        {
            case Slope::db12:
            {
                const auto d = s2 + 2.0 * s + 1.0;
                lo = 1.0 / d;
                hi = -s2 / d;
                ap = (1.0 - s) / (1.0 + s);
                break;
            }
            case Slope::db24:
            {
                const auto d = s2 + kSqrt2 * s + 1.0;
                lo = 1.0 / (d * d);
                hi = (s2 * s2) / (d * d);
                ap = (s2 - kSqrt2 * s + 1.0) / d;
                break;
            }
            case Slope::db48:
            {
                const auto da = s2 + kKa * s + 1.0;
                const auto db = s2 + kKb * s + 1.0;
                const auto d = da * db;
                const auto s4 = s2 * s2;
                lo = 1.0 / (d * d);
                hi = (s4 * s4) / (d * d);
                ap = ((s2 - kKa * s + 1.0) * (s2 - kKb * s + 1.0)) / d;
                break;
            }
        }

        if (j < band)       h *= hi;   // band sits above this crossover
        else if (j == band) h *= lo;   // band's own upper edge
        else                h *= ap;   // compensation allpass
    }
    return h;
}

float Crossover::getBandMagnitude (int band, float hz) const noexcept
{
    return (float) std::abs (getBandResponse (band, (double) hz));
}

} // namespace st::dsp
