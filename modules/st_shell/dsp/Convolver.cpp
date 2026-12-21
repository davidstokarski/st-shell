namespace st::dsp
{

PartitionedConvolver::PartitionedConvolver() = default;
PartitionedConvolver::~PartitionedConvolver() = default;

void PartitionedConvolver::Stage::prepare (int partition, int first, int numParts, int channels)
{
    size = partition;
    firstTap = first;
    parts = numParts;
    const int order = juce::roundToInt (std::log2 (2.0 * size));
    fft = std::make_unique<RealFft> (order);
    writerFft = std::make_unique<RealFft> (order);
    for (int c = 0; c < 2; ++c)
    {
        const size_t used = c < channels ? 1 : 0;
        in[(size_t) c].assign (used * 2 * (size_t) size, 0.0f);
        out[(size_t) c].assign (used * (size_t) size, 0.0f);
        outOld[(size_t) c].assign (used * (size_t) size, 0.0f);
        fdl[(size_t) c].assign (used * 2 * (size_t) (parts * size), 0.0f);
        hist[(size_t) c].assign (used && size <= 1024 ? (size_t) (parts + 2) * (size_t) size : 0, 0.0f);
    }
    for (auto& a : acc) a.assign (2 * (size_t) size, 0.0f);
    time.assign (2 * (size_t) size, 0.0f);
    head = fill = histPos = 0;
    fdlWarm = true;
    outNonZero = outOldNonZero = false;
}

void PartitionedConvolver::Stage::reset() noexcept
{
    for (auto* v : { &in, &out, &outOld, &fdl, &hist })
        for (auto& x : *v) std::fill (x.begin(), x.end(), 0.0f);
    fill = histPos = 0;
    fdlWarm = true;
    outNonZero = outOldNonZero = false;
}

void PartitionedConvolver::prepare (int partitionSize, int maxIrLength, int numChannels, int maxIrs, Timing timing)
{
    P = juce::nextPowerOfTwo (std::max (16, partitionSize));
    const int numParts = std::max (1, (maxIrLength + P - 1) / P);
    maxLength = numParts * P;
    numCh = std::clamp (numChannels, 1, 2);
    maxIrCount = std::clamp (maxIrs, 1, 4);
    numStages = direct = 0;

    if (timing == Timing::onePartition)
    {
        latency = P;
        stages[(size_t) numStages++].prepare (P, 0, numParts, numCh);
    }
    else
    {
        latency = 0;
        if (maxLength <= kMostDirect) direct = maxLength;
        else
        {
            direct = std::min (P, kSmall);
            int cur = direct;
            while (cur < maxLength && numStages < kMaxStages)
            {
                const int sz = std::min (cur, kMaxStageSize);
                const int nextSz = std::min (sz * 4, kMaxStageSize);
                if (sz < kMaxStageSize && numStages + 1 < kMaxStages && maxLength >= 3 * nextSz)
                {
                    stages[(size_t) numStages++].prepare (sz, cur, (nextSz - cur) / sz, numCh);
                    cur = nextSz;
                }
                else
                {
                    const int parts = (maxLength - cur + sz - 1) / sz;
                    stages[(size_t) numStages++].prepare (sz, cur, parts, numCh);
                    cur += parts * sz;
                }
            }
        }
    }
    step = P;
    for (int s = 0; s < numStages; ++s) step = std::min (step, stages[(size_t) s].size);

    int largestStage = 16;
    for (auto& slot : slots)
    {
        for (int s = 0; s < kMaxStages; ++s)
        {
            const auto& stage = stages[(size_t) s];
            slot.spectra[(size_t) s].assign (s < numStages ? (size_t) (maxIrCount * stage.parts) * 2 * (size_t) stage.size : 0, 0.0f);
            if (s < numStages) largestStage = std::max (largestStage, stage.size);
        }
        for (int i = 0; i < 4; ++i)
        {
            slot.first[(size_t) i].assign (i < maxIrCount ? (size_t) direct : 0, 0.0f);
            slot.firstRev[(size_t) i].assign (i < maxIrCount ? (size_t) direct : 0, 0.0f);
        }
        slot.numIrs = 0;
        slot.firstStart = 0;
        slot.firstLen = direct;
        slot.used = {};
        slot.activeMask = {};
        slot.stageActive = {};
        slot.routing = Routing::mono;
    }
    shared.store (2);
    writerSlot = 3; activeSlot = 0; prevSlot = 1;

    writerWork.assign (2 * (size_t) largestStage, 0.0f);
    for (int c = 0; c < 2; ++c)
        past[(size_t) c].assign (direct > 0 && c < numCh ? (size_t) (direct + std::max (2048, 4 * direct)) : 0, 0.0f);
    fadeWork.assign (2 * (size_t) step, 0.0f);
    directTmp.assign ((size_t) step, 0.0f);
    for (auto& m : middle) m.assign (numCh > 1 && direct > 0 ? (size_t) (direct + step) : 0, 0.0f);
    pastAt = direct;
    fill = 0;
    fading = false;
}

void PartitionedConvolver::reset() noexcept
{
    for (int s = 0; s < numStages; ++s) stages[(size_t) s].reset();
    for (auto& x : past) std::fill (x.begin(), x.end(), 0.0f);
    pastAt = direct;
    fill = 0;
    fading = false;
}

void PartitionedConvolver::writeImpulseResponses (Routing routing, const float* const* irs, int length)
{
    if (P == 0) return;

    int count = routing == Routing::mono ? 1 : (routing == Routing::matrix ? 4 : 2);
    jassert (count <= maxIrCount);
    jassert (routing != Routing::midSide || numCh == 2);
    count = std::min (count, maxIrCount);

    auto& slot = slots[(size_t) writerSlot];
    length = std::clamp (length, 0, maxLength);
    const float scale = routing == Routing::midSide ? 0.5f : 1.0f;   // mid and side are read as sum and difference

    slot.used = {};
    slot.activeMask = {};
    slot.stageActive = {};

    for (int i = 0; i < count; ++i)
    {
        for (int j = 0; j < direct; ++j)
            slot.first[(size_t) i][(size_t) j] = j < length ? scale * irs[i][j] : 0.0f;

        for (int s = 0; s < numStages; ++s)
        {
            auto& stage = stages[(size_t) s];
            const int size = stage.size, used = std::clamp ((length - stage.firstTap + size - 1) / size, 0, stage.parts);
            const float irScale = scale * stage.fft->forwardScale() * stage.fft->inverseScale();
            slot.used[(size_t) s] = used;
            for (int p = 0; p < used; ++p)
            {
                const int start = stage.firstTap + p * size, n = std::min (size, length - start);
                double l1 = 0.0;
                for (int j = 0; j < n; ++j)
                {
                    const float v = irs[i][start + j];
                    l1 += std::abs ((double) (scale * v));
                    writerWork[(size_t) j] = irScale * v;
                }
                if (l1 >= 2.0e-8)
                {
                    slot.stageActive[(size_t) s] = true;
                    if (p < 64) slot.activeMask[(size_t) s] |= (uint64_t (1) << p);
                }
                std::fill (writerWork.begin() + n, writerWork.begin() + 2 * size, 0.0f);
                float* dest = slot.spectra[(size_t) s].data() + (size_t) (i * stage.parts + p) * 2 * (size_t) size;
                stage.writerFft->forward (writerWork.data(), dest, dest + size);
            }
        }
    }

    // Trim leading/trailing near-zero taps in [0, direct) using exact L1 error budget < 1e-8 (-160 dB guaranteed!)
    int fStart = 0, fEnd = direct;
    if (direct > 0)
    {
        double leadL1 = 0.0;
        while (fStart < direct)
        {
            double m = 0.0;
            for (int i = 0; i < count; ++i) m = std::max (m, (double) std::abs (slot.first[(size_t) i][(size_t) fStart]));
            if (leadL1 + m >= 1.0e-8) break;
            leadL1 += m;
            ++fStart;
        }
        double trailL1 = 0.0;
        while (fEnd > fStart)
        {
            double m = 0.0;
            for (int i = 0; i < count; ++i) m = std::max (m, (double) std::abs (slot.first[(size_t) i][(size_t) (fEnd - 1)]));
            if (trailL1 + m >= 1.0e-8) break;
            trailL1 += m;
            --fEnd;
        }
        slot.firstStart = fStart;
        slot.firstLen = fEnd - fStart;
        for (int i = 0; i < count; ++i)
            for (int k = 0; k < slot.firstLen; ++k)
                slot.firstRev[(size_t) i][(size_t) k] = slot.first[(size_t) i][(size_t) (fStart + slot.firstLen - 1 - k)];
    }
    else
    {
        slot.firstStart = 0;
        slot.firstLen = 0;
    }

    slot.routing = routing;
    slot.numIrs = count;

    writerSlot = shared.exchange (writerSlot | kFresh, std::memory_order_acq_rel) & 3;
}

namespace
{
    /** dest[i] += sum over the taps of h[j] * x[i - j]. */
    void addTaps (const float* x, const float* h, int taps, float* dest, int n) noexcept
    {
        int i = 0;
        for (; i + 32 <= n; i += 32)
        {
            Float4 a = load4 (dest + i), b = load4 (dest + i + 4), c = load4 (dest + i + 8), d = load4 (dest + i + 12);
            Float4 e = load4 (dest + i + 16), f = load4 (dest + i + 20), g = load4 (dest + i + 24), o = load4 (dest + i + 28);
            const float* p = x + i;
            int j = 0;
           #if defined (__aarch64__)
            float32x4_t va = (float32x4_t) a, vb = (float32x4_t) b, vc = (float32x4_t) c, vd = (float32x4_t) d;
            float32x4_t ve = (float32x4_t) e, vf = (float32x4_t) f, vg = (float32x4_t) g, vo = (float32x4_t) o;
            for (; j + 4 <= taps; j += 4, p -= 4)
            {
                const float32x4_t tv = vld1q_f32 (h + j);
                va = vfmaq_laneq_f32 (va, vld1q_f32 (p),      tv, 0); vb = vfmaq_laneq_f32 (vb, vld1q_f32 (p + 4),  tv, 0);
                vc = vfmaq_laneq_f32 (vc, vld1q_f32 (p + 8),  tv, 0); vd = vfmaq_laneq_f32 (vd, vld1q_f32 (p + 12), tv, 0);
                ve = vfmaq_laneq_f32 (ve, vld1q_f32 (p + 16), tv, 0); vf = vfmaq_laneq_f32 (vf, vld1q_f32 (p + 20), tv, 0);
                vg = vfmaq_laneq_f32 (vg, vld1q_f32 (p + 24), tv, 0); vo = vfmaq_laneq_f32 (vo, vld1q_f32 (p + 28), tv, 0);

                va = vfmaq_laneq_f32 (va, vld1q_f32 (p - 1),  tv, 1); vb = vfmaq_laneq_f32 (vb, vld1q_f32 (p + 3),  tv, 1);
                vc = vfmaq_laneq_f32 (vc, vld1q_f32 (p + 7),  tv, 1); vd = vfmaq_laneq_f32 (vd, vld1q_f32 (p + 11), tv, 1);
                ve = vfmaq_laneq_f32 (ve, vld1q_f32 (p + 15), tv, 1); vf = vfmaq_laneq_f32 (vf, vld1q_f32 (p + 19), tv, 1);
                vg = vfmaq_laneq_f32 (vg, vld1q_f32 (p + 23), tv, 1); vo = vfmaq_laneq_f32 (vo, vld1q_f32 (p + 27), tv, 1);

                va = vfmaq_laneq_f32 (va, vld1q_f32 (p - 2),  tv, 2); vb = vfmaq_laneq_f32 (vb, vld1q_f32 (p + 2),  tv, 2);
                vc = vfmaq_laneq_f32 (vc, vld1q_f32 (p + 6),  tv, 2); vd = vfmaq_laneq_f32 (vd, vld1q_f32 (p + 10), tv, 2);
                ve = vfmaq_laneq_f32 (ve, vld1q_f32 (p + 14), tv, 2); vf = vfmaq_laneq_f32 (vf, vld1q_f32 (p + 18), tv, 2);
                vg = vfmaq_laneq_f32 (vg, vld1q_f32 (p + 22), tv, 2); vo = vfmaq_laneq_f32 (vo, vld1q_f32 (p + 26), tv, 2);

                va = vfmaq_laneq_f32 (va, vld1q_f32 (p - 3),  tv, 3); vb = vfmaq_laneq_f32 (vb, vld1q_f32 (p + 1),  tv, 3);
                vc = vfmaq_laneq_f32 (vc, vld1q_f32 (p + 5),  tv, 3); vd = vfmaq_laneq_f32 (vd, vld1q_f32 (p + 9),  tv, 3);
                ve = vfmaq_laneq_f32 (ve, vld1q_f32 (p + 13), tv, 3); vf = vfmaq_laneq_f32 (vf, vld1q_f32 (p + 17), tv, 3);
                vg = vfmaq_laneq_f32 (vg, vld1q_f32 (p + 21), tv, 3); vo = vfmaq_laneq_f32 (vo, vld1q_f32 (p + 25), tv, 3);
            }
            a = (Float4) va; b = (Float4) vb; c = (Float4) vc; d = (Float4) vd;
            e = (Float4) ve; f = (Float4) vf; g = (Float4) vg; o = (Float4) vo;
           #endif
            for (; j < taps; ++j, --p)
            {
                const Float4 t = four (h[j]);
                a += t * load4 (p);      b += t * load4 (p + 4);  c += t * load4 (p + 8);  d += t * load4 (p + 12);
                e += t * load4 (p + 16); f += t * load4 (p + 20); g += t * load4 (p + 24); o += t * load4 (p + 28);
            }
            store4 (dest + i, a);      store4 (dest + i + 4, b);  store4 (dest + i + 8, c);  store4 (dest + i + 12, d);
            store4 (dest + i + 16, e); store4 (dest + i + 20, f); store4 (dest + i + 24, g); store4 (dest + i + 28, o);
        }
        for (; i + 4 <= n; i += 4)
        {
            Float4 a = load4 (dest + i);
            for (int j = 0; j < taps; ++j) a += four (h[j]) * load4 (x + i - j);
            store4 (dest + i, a);
        }
        for (; i < n; ++i)
            for (int j = 0; j < taps; ++j) dest[i] += h[j] * x[i - j];
    }

    /** acc += x * h for `size` packed bins (see RealFft), `count` partitions at once (8 bins/step, unrolled).
        `two`: x is the sum (sign = 1) or the difference (-1) of two inputs. */
    template <int count, bool two>
    void addProducts (float* acc, const float* const* xs, const float* const* others, float sign, const float* const* hs, int size) noexcept
    {
        float* yr = acc;
        float* yi = acc + size;
        float dc = yr[0], nyquist = yi[0];
        for (int p = 0; p < count; ++p)
        {
            float a = xs[p][0], b = xs[p][size];
            if constexpr (two) { a += sign * others[p][0]; b += sign * others[p][size]; }
            dc += a * hs[p][0];
            nyquist += b * hs[p][size];
        }
        const Float4 s = four (sign);
        juce::ignoreUnused (s);
        int k = 0;
        for (; k + 8 <= size; k += 8)
        {
            Float4 r0 = load4 (yr + k),     i0 = load4 (yi + k);
            Float4 r1 = load4 (yr + k + 4), i1 = load4 (yi + k + 4);
            for (int p = 0; p < count; ++p)
            {
                const float* xpr = xs[p] + k;
                const float* xpi = xs[p] + size + k;
                const float* hpr = hs[p] + k;
                const float* hpi = hs[p] + size + k;
                Float4 xr0 = load4 (xpr),     xi0 = load4 (xpi);
                Float4 xr1 = load4 (xpr + 4), xi1 = load4 (xpi + 4);
                if constexpr (two)
                {
                    const float* opr = others[p] + k;
                    const float* opi = others[p] + size + k;
                    xr0 += s * load4 (opr);     xi0 += s * load4 (opi);
                    xr1 += s * load4 (opr + 4); xi1 += s * load4 (opi + 4);
                }
                const Float4 hr0 = load4 (hpr),     hi0 = load4 (hpi);
                const Float4 hr1 = load4 (hpr + 4), hi1 = load4 (hpi + 4);
                r0 += xr0 * hr0; r0 -= xi0 * hi0;
                i0 += xr0 * hi0; i0 += xi0 * hr0;
                r1 += xr1 * hr1; r1 -= xi1 * hi1;
                i1 += xr1 * hi1; i1 += xi1 * hr1;
            }
            store4 (yr + k, r0);     store4 (yi + k, i0);
            store4 (yr + k + 4, r1); store4 (yi + k + 4, i1);
        }
        for (; k < size; k += 4)
        {
            Float4 r = load4 (yr + k), i = load4 (yi + k);
            for (int p = 0; p < count; ++p)
            {
                Float4 xr = load4 (xs[p] + k), xi = load4 (xs[p] + size + k);
                if constexpr (two)
                {
                    xr += s * load4 (others[p] + k);
                    xi += s * load4 (others[p] + size + k);
                }
                const Float4 hr = load4 (hs[p] + k), hi = load4 (hs[p] + size + k);
                r += xr * hr; r -= xi * hi;
                i += xr * hi; i += xi * hr;
            }
            store4 (yr + k, r);
            store4 (yi + k, i);
        }
        yr[0] = dc;
        yi[0] = nyquist;
    }

    template <bool two>
    void addProducts (int count, float* acc, const float* const* xs, const float* const* others, float sign, const float* const* hs, int size) noexcept
    {
        switch (count)
        {
            case 1:  addProducts<1, two> (acc, xs, others, sign, hs, size); break;
            case 2:  addProducts<2, two> (acc, xs, others, sign, hs, size); break;
            case 3:  addProducts<3, two> (acc, xs, others, sign, hs, size); break;
            default: addProducts<4, two> (acc, xs, others, sign, hs, size); break;
        }
    }

    /** Stereo mono-IR FIR: writes dest0/dest1 = sum_j h[j] * x[i - j], loading h once for both channels. */
    void setTapsStereoMono (const float* x0, const float* x1, const float* h, int taps, float* dest0, float* dest1, int n) noexcept
    {
        int i = 0;
        for (; i + 16 <= n; i += 16)
        {
            const float* p0 = x0 + i;
            const float* p1 = x1 + i;
            int j = 0;
           #if defined (__aarch64__)
            float32x4_t a0 = vdupq_n_f32 (0.0f), b0 = a0, c0 = a0, d0 = a0;
            float32x4_t a1 = a0, b1 = a0, c1 = a0, d1 = a0;
            for (; j + 4 <= taps; j += 4, p0 -= 4, p1 -= 4)
            {
                const float32x4_t tv = vld1q_f32 (h + j);
                a0 = vfmaq_laneq_f32 (a0, vld1q_f32 (p0),      tv, 0); b0 = vfmaq_laneq_f32 (b0, vld1q_f32 (p0 + 4),  tv, 0);
                c0 = vfmaq_laneq_f32 (c0, vld1q_f32 (p0 + 8),  tv, 0); d0 = vfmaq_laneq_f32 (d0, vld1q_f32 (p0 + 12), tv, 0);
                a1 = vfmaq_laneq_f32 (a1, vld1q_f32 (p1),      tv, 0); b1 = vfmaq_laneq_f32 (b1, vld1q_f32 (p1 + 4),  tv, 0);
                c1 = vfmaq_laneq_f32 (c1, vld1q_f32 (p1 + 8),  tv, 0); d1 = vfmaq_laneq_f32 (d1, vld1q_f32 (p1 + 12), tv, 0);

                a0 = vfmaq_laneq_f32 (a0, vld1q_f32 (p0 - 1),  tv, 1); b0 = vfmaq_laneq_f32 (b0, vld1q_f32 (p0 + 3),  tv, 1);
                c0 = vfmaq_laneq_f32 (c0, vld1q_f32 (p0 + 7),  tv, 1); d0 = vfmaq_laneq_f32 (d0, vld1q_f32 (p0 + 11), tv, 1);
                a1 = vfmaq_laneq_f32 (a1, vld1q_f32 (p1 - 1),  tv, 1); b1 = vfmaq_laneq_f32 (b1, vld1q_f32 (p1 + 3),  tv, 1);
                c1 = vfmaq_laneq_f32 (c1, vld1q_f32 (p1 + 7),  tv, 1); d1 = vfmaq_laneq_f32 (d1, vld1q_f32 (p1 + 11), tv, 1);

                a0 = vfmaq_laneq_f32 (a0, vld1q_f32 (p0 - 2),  tv, 2); b0 = vfmaq_laneq_f32 (b0, vld1q_f32 (p0 + 2),  tv, 2);
                c0 = vfmaq_laneq_f32 (c0, vld1q_f32 (p0 + 6),  tv, 2); d0 = vfmaq_laneq_f32 (d0, vld1q_f32 (p0 + 10), tv, 2);
                a1 = vfmaq_laneq_f32 (a1, vld1q_f32 (p1 - 2),  tv, 2); b1 = vfmaq_laneq_f32 (b1, vld1q_f32 (p1 + 2),  tv, 2);
                c1 = vfmaq_laneq_f32 (c1, vld1q_f32 (p1 + 6),  tv, 2); d1 = vfmaq_laneq_f32 (d1, vld1q_f32 (p1 + 10), tv, 2);

                a0 = vfmaq_laneq_f32 (a0, vld1q_f32 (p0 - 3),  tv, 3); b0 = vfmaq_laneq_f32 (b0, vld1q_f32 (p0 + 1),  tv, 3);
                c0 = vfmaq_laneq_f32 (c0, vld1q_f32 (p0 + 5),  tv, 3); d0 = vfmaq_laneq_f32 (d0, vld1q_f32 (p0 + 9),  tv, 3);
                a1 = vfmaq_laneq_f32 (a1, vld1q_f32 (p1 - 3),  tv, 3); b1 = vfmaq_laneq_f32 (b1, vld1q_f32 (p1 + 1),  tv, 3);
                c1 = vfmaq_laneq_f32 (c1, vld1q_f32 (p1 + 5),  tv, 3); d1 = vfmaq_laneq_f32 (d1, vld1q_f32 (p1 + 9),  tv, 3);
            }
            Float4 va0 = (Float4) a0, vb0 = (Float4) b0, vc0 = (Float4) c0, vd0 = (Float4) d0;
            Float4 va1 = (Float4) a1, vb1 = (Float4) b1, vc1 = (Float4) c1, vd1 = (Float4) d1;
           #else
            Float4 va0 = four (0.0f), vb0 = va0, vc0 = va0, vd0 = va0;
            Float4 va1 = va0, vb1 = va0, vc1 = va0, vd1 = va0;
           #endif
            for (; j < taps; ++j, --p0, --p1)
            {
                const Float4 t = four (h[j]);
                va0 += t * load4 (p0);     vb0 += t * load4 (p0 + 4); vc0 += t * load4 (p0 + 8); vd0 += t * load4 (p0 + 12);
                va1 += t * load4 (p1);     vb1 += t * load4 (p1 + 4); vc1 += t * load4 (p1 + 8); vd1 += t * load4 (p1 + 12);
            }
            store4 (dest0 + i, va0); store4 (dest0 + i + 4, vb0); store4 (dest0 + i + 8, vc0); store4 (dest0 + i + 12, vd0);
            store4 (dest1 + i, va1); store4 (dest1 + i + 4, vb1); store4 (dest1 + i + 8, vc1); store4 (dest1 + i + 12, vd1);
        }
        for (; i + 4 <= n; i += 4)
        {
            Float4 a0 = four (0.0f), a1 = four (0.0f);
            for (int j = 0; j < taps; ++j)
            {
                const Float4 t = four (h[j]);
                a0 += t * load4 (x0 + i - j);
                a1 += t * load4 (x1 + i - j);
            }
            store4 (dest0 + i, a0);
            store4 (dest1 + i, a1);
        }
        for (; i < n; ++i)
        {
            float s0 = 0.0f, s1 = 0.0f;
            for (int j = 0; j < taps; ++j) { s0 += h[j] * x0[i - j]; s1 += h[j] * x1[i - j]; }
            dest0[i] = s0; dest1[i] = s1;
        }
    }

    /** Stereo mono-IR spectral MAC: processes BOTH L and R together loading h once; firstBatch overwrites acc directly. */
    template <bool firstBatch>
    void addProductsMono2 (float* acc0, float* acc1, const float* const* xs0, const float* const* xs1,
                           const float* const* hs, int count, int size) noexcept
    {
        float* yr0 = acc0; float* yi0 = acc0 + size;
        float* yr1 = acc1; float* yi1 = acc1 + size;
        float dc0 = firstBatch ? 0.0f : yr0[0], nyq0 = firstBatch ? 0.0f : yi0[0];
        float dc1 = firstBatch ? 0.0f : yr1[0], nyq1 = firstBatch ? 0.0f : yi1[0];
        for (int p = 0; p < count; ++p)
        {
            const float h0 = hs[p][0], hn = hs[p][size];
            dc0  += xs0[p][0]    * h0; nyq0 += xs0[p][size] * hn;
            dc1  += xs1[p][0]    * h0; nyq1 += xs1[p][size] * hn;
        }
        int k = 0;
        for (; k + 8 <= size; k += 8)
        {
            Float4 r0a = firstBatch ? four (0.0f) : load4 (yr0 + k);
            Float4 i0a = firstBatch ? four (0.0f) : load4 (yi0 + k);
            Float4 r1a = firstBatch ? four (0.0f) : load4 (yr1 + k);
            Float4 i1a = firstBatch ? four (0.0f) : load4 (yi1 + k);
            Float4 r0b = firstBatch ? four (0.0f) : load4 (yr0 + k + 4);
            Float4 i0b = firstBatch ? four (0.0f) : load4 (yi0 + k + 4);
            Float4 r1b = firstBatch ? four (0.0f) : load4 (yr1 + k + 4);
            Float4 i1b = firstBatch ? four (0.0f) : load4 (yi1 + k + 4);
            Float4 r0a_im = four (0.0f), i0a_im = four (0.0f), r1a_im = four (0.0f), i1a_im = four (0.0f);
            Float4 r0b_im = four (0.0f), i0b_im = four (0.0f), r1b_im = four (0.0f), i1b_im = four (0.0f);
            for (int p = 0; p < count; ++p)
            {
                const float* hp = hs[p] + k;
                const float* x0p = xs0[p] + k;
                const float* x1p = xs1[p] + k;
                const Float4 hra = load4 (hp),           hia = load4 (hp + size);
                const Float4 xr0a = load4 (x0p),         xi0a = load4 (x0p + size);
                const Float4 xr1a = load4 (x1p),         xi1a = load4 (x1p + size);
                r0a += xr0a * hra; r0a_im += xi0a * hia;
                i0a += xr0a * hia; i0a_im += xi0a * hra;
                r1a += xr1a * hra; r1a_im += xi1a * hia;
                i1a += xr1a * hia; i1a_im += xi1a * hra;

                const Float4 hrb = load4 (hp + 4),       hib = load4 (hp + size + 4);
                const Float4 xr0b = load4 (x0p + 4),     xi0b = load4 (x0p + size + 4);
                const Float4 xr1b = load4 (x1p + 4),     xi1b = load4 (x1p + size + 4);
                r0b += xr0b * hrb; r0b_im += xi0b * hib;
                i0b += xr0b * hib; i0b_im += xi0b * hrb;
                r1b += xr1b * hrb; r1b_im += xi1b * hib;
                i1b += xr1b * hib; i1b_im += xi1b * hrb;
            }
            store4 (yr0 + k,     r0a - r0a_im); store4 (yi0 + k,     i0a + i0a_im);
            store4 (yr1 + k,     r1a - r1a_im); store4 (yi1 + k,     i1a + i1a_im);
            store4 (yr0 + k + 4, r0b - r0b_im); store4 (yi0 + k + 4, i0b + i0b_im);
            store4 (yr1 + k + 4, r1b - r1b_im); store4 (yi1 + k + 4, i1b + i1b_im);
        }
        for (; k < size; k += 4)
        {
            Float4 r0 = firstBatch ? four (0.0f) : load4 (yr0 + k);
            Float4 i0 = firstBatch ? four (0.0f) : load4 (yi0 + k);
            Float4 r1 = firstBatch ? four (0.0f) : load4 (yr1 + k);
            Float4 i1 = firstBatch ? four (0.0f) : load4 (yi1 + k);
            for (int p = 0; p < count; ++p)
            {
                const Float4 hr  = load4 (hs[p] + k),         hi  = load4 (hs[p] + size + k);
                const Float4 xr0 = load4 (xs0[p] + k),        xi0 = load4 (xs0[p] + size + k);
                const Float4 xr1 = load4 (xs1[p] + k),        xi1 = load4 (xs1[p] + size + k);
                r0 += xr0 * hr; r0 -= xi0 * hi;
                i0 += xr0 * hi; i0 += xi0 * hr;
                r1 += xr1 * hr; r1 -= xi1 * hi;
                i1 += xr1 * hi; i1 += xi1 * hr;
            }
            store4 (yr0 + k, r0); store4 (yi0 + k, i0);
            store4 (yr1 + k, r1); store4 (yi1 + k, i1);
        }
        yr0[0] = dc0; yi0[0] = nyq0;
        yr1[0] = dc1; yi1[0] = nyq1;
    }

    /** Stereo 2x2 matrix FIR: writes dest0 = x0*h00 + x1*h01, dest1 = x0*h10 + x1*h11, split accumulators. */
    void setTapsMatrix2 (const float* x0, const float* x1, const float* h00, const float* h01, const float* h10, const float* h11,
                         int taps, float* dest0, float* dest1, int n) noexcept
    {
        int i = 0;
        for (; i + 8 <= n; i += 8)
        {
            const float* p0 = x0 + i;
            const float* p1 = x1 + i;
            int j = 0;
           #if defined (__aarch64__)
            float32x4_t a00 = vdupq_n_f32 (0.0f), a01 = a00, b00 = a00, b01 = a00;
            float32x4_t a10 = a00, a11 = a00, b10 = a00, b11 = a00;
            for (; j + 4 <= taps; j += 4, p0 -= 4, p1 -= 4)
            {
                const float32x4_t t00 = vld1q_f32 (h00 + j), t01 = vld1q_f32 (h01 + j);
                const float32x4_t t10 = vld1q_f32 (h10 + j), t11 = vld1q_f32 (h11 + j);
                auto step = [&] (int off, auto laneIdx) noexcept
                {
                    constexpr int L = decltype (laneIdx)::value;
                    const float32x4_t u0 = vld1q_f32 (p0 + off),     v0 = vld1q_f32 (p0 + off + 4);
                    const float32x4_t u1 = vld1q_f32 (p1 + off),     v1 = vld1q_f32 (p1 + off + 4);
                    a00 = vfmaq_laneq_f32 (a00, u0, t00, L); b00 = vfmaq_laneq_f32 (b00, v0, t00, L);
                    a01 = vfmaq_laneq_f32 (a01, u1, t01, L); b01 = vfmaq_laneq_f32 (b01, v1, t01, L);
                    a10 = vfmaq_laneq_f32 (a10, u0, t10, L); b10 = vfmaq_laneq_f32 (b10, v0, t10, L);
                    a11 = vfmaq_laneq_f32 (a11, u1, t11, L); b11 = vfmaq_laneq_f32 (b11, v1, t11, L);
                };
                step ( 0, std::integral_constant<int, 0>{});
                step (-1, std::integral_constant<int, 1>{});
                step (-2, std::integral_constant<int, 2>{});
                step (-3, std::integral_constant<int, 3>{});
            }
            Float4 va0 = (Float4) vaddq_f32 (a00, a01), vb0 = (Float4) vaddq_f32 (b00, b01);
            Float4 va1 = (Float4) vaddq_f32 (a10, a11), vb1 = (Float4) vaddq_f32 (b10, b11);
           #else
            Float4 va0 = four (0.0f), vb0 = va0, va1 = va0, vb1 = va0;
           #endif
            for (; j < taps; ++j, --p0, --p1)
            {
                const Float4 u0 = load4 (p0), v0 = load4 (p0 + 4);
                const Float4 u1 = load4 (p1), v1 = load4 (p1 + 4);
                const Float4 c00 = four (h00[j]), c01 = four (h01[j]), c10 = four (h10[j]), c11 = four (h11[j]);
                va0 += c00 * u0 + c01 * u1; vb0 += c00 * v0 + c01 * v1;
                va1 += c10 * u0 + c11 * u1; vb1 += c10 * v0 + c11 * v1;
            }
            store4 (dest0 + i, va0); store4 (dest0 + i + 4, vb0);
            store4 (dest1 + i, va1); store4 (dest1 + i + 4, vb1);
        }
        for (; i + 4 <= n; i += 4)
        {
            Float4 a0 = four (0.0f), a1 = four (0.0f);
            for (int j = 0; j < taps; ++j)
            {
                const Float4 u0 = load4 (x0 + i - j), u1 = load4 (x1 + i - j);
                a0 += four (h00[j]) * u0 + four (h01[j]) * u1;
                a1 += four (h10[j]) * u0 + four (h11[j]) * u1;
            }
            store4 (dest0 + i, a0); store4 (dest1 + i, a1);
        }
        for (; i < n; ++i)
        {
            float s0 = 0.0f, s1 = 0.0f;
            for (int j = 0; j < taps; ++j)
            {
                const float u0 = x0[i - j], u1 = x1[i - j];
                s0 += h00[j] * u0 + h01[j] * u1;
                s1 += h10[j] * u0 + h11[j] * u1;
            }
            dest0[i] = s0; dest1[i] = s1;
        }
    }

    /** Stereo 2x2 matrix spectral MAC: loads x0/x1 ONCE per partition for all 4 IRs; firstBatch skips zero-fill. */
    template <bool firstBatch>
    void addProductsMatrix2 (float* acc0, float* acc1, const float* const* xs0, const float* const* xs1,
                             const float* const* h00, const float* const* h01, const float* const* h10, const float* const* h11,
                             int count, int size) noexcept
    {
        float* yr0 = acc0; float* yi0 = acc0 + size;
        float* yr1 = acc1; float* yi1 = acc1 + size;
        float dc0 = firstBatch ? 0.0f : yr0[0], nyq0 = firstBatch ? 0.0f : yi0[0];
        float dc1 = firstBatch ? 0.0f : yr1[0], nyq1 = firstBatch ? 0.0f : yi1[0];
        for (int p = 0; p < count; ++p)
        {
            const float x0d = xs0[p][0], x0n = xs0[p][size], x1d = xs1[p][0], x1n = xs1[p][size];
            dc0  += x0d * h00[p][0]    + x1d * h01[p][0];
            nyq0 += x0n * h00[p][size] + x1n * h01[p][size];
            dc1  += x0d * h10[p][0]    + x1d * h11[p][0];
            nyq1 += x0n * h10[p][size] + x1n * h11[p][size];
        }
        for (int k = 0; k < size; k += 4)
        {
            Float4 r0a = firstBatch ? four (0.0f) : load4 (yr0 + k);
            Float4 i0a = firstBatch ? four (0.0f) : load4 (yi0 + k);
            Float4 r1a = firstBatch ? four (0.0f) : load4 (yr1 + k);
            Float4 i1a = firstBatch ? four (0.0f) : load4 (yi1 + k);
            Float4 r0b = four (0.0f), i0b = four (0.0f), r1b = four (0.0f), i1b = four (0.0f);
            Float4 r0c = four (0.0f), i0c = four (0.0f), r1c = four (0.0f), i1c = four (0.0f);
            Float4 r0d = four (0.0f), i0d = four (0.0f), r1d = four (0.0f), i1d = four (0.0f);
            for (int p = 0; p < count; ++p)
            {
                const Float4 xr0 = load4 (xs0[p] + k), xi0 = load4 (xs0[p] + size + k);
                const Float4 xr1 = load4 (xs1[p] + k), xi1 = load4 (xs1[p] + size + k);
                const Float4 a0r = load4 (h00[p] + k), a0i = load4 (h00[p] + size + k);
                const Float4 a1r = load4 (h01[p] + k), a1i = load4 (h01[p] + size + k);
                const Float4 b0r = load4 (h10[p] + k), b0i = load4 (h10[p] + size + k);
                const Float4 b1r = load4 (h11[p] + k), b1i = load4 (h11[p] + size + k);
                r0a += xr0 * a0r; r0b += xi0 * a0i; r0c += xr1 * a1r; r0d += xi1 * a1i;
                i0a += xr0 * a0i; i0b += xi0 * a0r; i0c += xr1 * a1i; i0d += xi1 * a1r;
                r1a += xr0 * b0r; r1b += xi0 * b0i; r1c += xr1 * b1r; r1d += xi1 * b1i;
                i1a += xr0 * b0i; i1b += xi0 * b0r; i1c += xr1 * b1i; i1d += xi1 * b1r;
            }
            store4 (yr0 + k, (r0a - r0b) + (r0c - r0d));
            store4 (yi0 + k, (i0a + i0b) + (i0c + i0d));
            store4 (yr1 + k, (r1a - r1b) + (r1c - r1d));
            store4 (yi1 + k, (i1a + i1b) + (i1c + i1d));
        }
        yr0[0] = dc0; yi0[0] = nyq0;
        yr1[0] = dc1; yi1[0] = nyq1;
    }

    /** Stereo mid/side spectral MAC: loads x0/x1 ONCE per partition, accumulates mid in acc0 and side in acc1. */
    template <bool firstBatch>
    void addProductsMidSide2 (float* acc0, float* acc1, const float* const* xs0, const float* const* xs1,
                              const float* const* hm, const float* const* hs, int count, int size) noexcept
    {
        float* yr0 = acc0; float* yi0 = acc0 + size;
        float* yr1 = acc1; float* yi1 = acc1 + size;
        float dc0 = firstBatch ? 0.0f : yr0[0], nyq0 = firstBatch ? 0.0f : yi0[0];
        float dc1 = firstBatch ? 0.0f : yr1[0], nyq1 = firstBatch ? 0.0f : yi1[0];
        for (int p = 0; p < count; ++p)
        {
            const float x0d = xs0[p][0], x0n = xs0[p][size], x1d = xs1[p][0], x1n = xs1[p][size];
            dc0  += (x0d + x1d) * hm[p][0];    nyq0 += (x0n + x1n) * hm[p][size];
            dc1  += (x0d - x1d) * hs[p][0];    nyq1 += (x0n - x1n) * hs[p][size];
        }
        for (int k = 0; k < size; k += 4)
        {
            Float4 r0 = firstBatch ? four (0.0f) : load4 (yr0 + k);
            Float4 i0 = firstBatch ? four (0.0f) : load4 (yi0 + k);
            Float4 r1 = firstBatch ? four (0.0f) : load4 (yr1 + k);
            Float4 i1 = firstBatch ? four (0.0f) : load4 (yi1 + k);
            for (int p = 0; p < count; ++p)
            {
                const Float4 xr0 = load4 (xs0[p] + k), xi0 = load4 (xs0[p] + size + k);
                const Float4 xr1 = load4 (xs1[p] + k), xi1 = load4 (xs1[p] + size + k);
                const Float4 mr = xr0 + xr1, mi = xi0 + xi1;
                const Float4 sr = xr0 - xr1, si = xi0 - xi1;
                const Float4 hmr = load4 (hm[p] + k), hmi = load4 (hm[p] + size + k);
                const Float4 hsr = load4 (hs[p] + k), hsi = load4 (hs[p] + size + k);
                r0 += mr * hmr; r0 -= mi * hmi;
                i0 += mr * hmi; i0 += mi * hmr;
                r1 += sr * hsr; r1 -= si * hsi;
                i1 += sr * hsi; i1 += si * hsr;
            }
            store4 (yr0 + k, r0); store4 (yi0 + k, i0);
            store4 (yr1 + k, r1); store4 (yi1 + k, i1);
        }
        yr0[0] = dc0; yi0[0] = nyq0;
        yr1[0] = dc1; yi1[0] = nyq1;
    }

    /** Stereo diagonal spectral MAC: processes both channels together with 8-partition batching, no zero-fill. */
    template <bool firstBatch>
    void addProductsDiagonal2 (float* acc0, float* acc1, const float* const* xs0, const float* const* xs1,
                               const float* const* h0, const float* const* h1, int count, int size) noexcept
    {
        float* yr0 = acc0; float* yi0 = acc0 + size;
        float* yr1 = acc1; float* yi1 = acc1 + size;
        float dc0 = firstBatch ? 0.0f : yr0[0], nyq0 = firstBatch ? 0.0f : yi0[0];
        float dc1 = firstBatch ? 0.0f : yr1[0], nyq1 = firstBatch ? 0.0f : yi1[0];
        for (int p = 0; p < count; ++p)
        {
            dc0  += xs0[p][0] * h0[p][0]; nyq0 += xs0[p][size] * h0[p][size];
            dc1  += xs1[p][0] * h1[p][0]; nyq1 += xs1[p][size] * h1[p][size];
        }
        for (int k = 0; k < size; k += 4)
        {
            Float4 r0 = firstBatch ? four (0.0f) : load4 (yr0 + k);
            Float4 i0 = firstBatch ? four (0.0f) : load4 (yi0 + k);
            Float4 r1 = firstBatch ? four (0.0f) : load4 (yr1 + k);
            Float4 i1 = firstBatch ? four (0.0f) : load4 (yi1 + k);
            for (int p = 0; p < count; ++p)
            {
                const Float4 xr0 = load4 (xs0[p] + k), xi0 = load4 (xs0[p] + size + k);
                const Float4 hr0 = load4 (h0[p] + k),  hi0 = load4 (h0[p] + size + k);
                const Float4 xr1 = load4 (xs1[p] + k), xi1 = load4 (xs1[p] + size + k);
                const Float4 hr1 = load4 (h1[p] + k),  hi1 = load4 (h1[p] + size + k);
                r0 += xr0 * hr0; r0 -= xi0 * hi0;
                i0 += xr0 * hi0; i0 += xi0 * hr0;
                r1 += xr1 * hr1; r1 -= xi1 * hi1;
                i1 += xr1 * hi1; i1 += xi1 * hr1;
            }
            store4 (yr0 + k, r0); store4 (yi0 + k, i0);
            store4 (yr1 + k, r1); store4 (yi1 + k, i1);
        }
        yr0[0] = dc0; yi0[0] = nyq0;
        yr1[0] = dc1; yi1[0] = nyq1;
    }

    /** Mid and side next to each other -> left and right. */
    void toLeftRight (float* mid, float* side, int n) noexcept
    {
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            const Float4 m = load4 (mid + i), s = load4 (side + i);
            store4 (mid + i, m + s);
            store4 (side + i, m - s);
        }
        for (; i < n; ++i) { const float m = mid[i], s = side[i]; mid[i] = m + s; side[i] = m - s; }
    }
}

void addSpectra (float* sum, const float* const* x, const float* const* h, int count, int size) noexcept
{
    constexpr int most = 4;
    for (int p = 0; p < count; p += most) addProducts<false> (juce::jmin (most, count - p), sum, x + p, nullptr, 1.0f, h + p, size);
}

void PartitionedConvolver::firstTaps (const Slot& slot, float* const* dest, int nc, int n) noexcept
{
    const float* x[2] = { past[0].data() + pastAt, numCh > 1 ? past[1].data() + pastAt : nullptr };
    auto taps = [&slot] (int ir) { return slot.first[(size_t) ir].data(); };
    if (slot.numIrs == 0)
    {
        for (int c = 0; c < nc; ++c) std::copy (x[c], x[c] + n, dest[c]);   // no IR yet: the input passes
        return;
    }
    const int fStart = slot.firstStart, fLen = slot.firstLen;
    if (fLen <= 0)
    {
        for (int c = 0; c < nc; ++c) std::fill (dest[c], dest[c] + n, 0.0f);
        return;
    }
   #if ST_FFT_VDSP
    if (fLen >= 16 && n >= 16)
    {
        auto rev = [&slot] (int ir) { return slot.firstRev[(size_t) ir].data(); };
        const int off = fStart + fLen - 1;
        switch (slot.routing)
        {
            case Routing::mono:
                for (int c = 0; c < nc; ++c)
                    vDSP_conv (x[c] - off, 1, rev (0), 1, dest[c], 1, (vDSP_Length) n, (vDSP_Length) fLen);
                return;
            case Routing::diagonal:
                for (int c = 0; c < nc; ++c)
                    vDSP_conv (x[c] - off, 1, rev (std::min (c, slot.numIrs - 1)), 1, dest[c], 1, (vDSP_Length) n, (vDSP_Length) fLen);
                return;
            case Routing::matrix:
                if (nc == 2 && numCh == 2)
                {
                    float* tmp = directTmp.data();
                    vDSP_conv (x[0] - off, 1, rev (0), 1, dest[0], 1, (vDSP_Length) n, (vDSP_Length) fLen);
                    vDSP_conv (x[1] - off, 1, rev (1), 1, tmp,     1, (vDSP_Length) n, (vDSP_Length) fLen);
                    vDSP_vadd (dest[0], 1, tmp, 1, dest[0], 1, (vDSP_Length) n);
                    vDSP_conv (x[0] - off, 1, rev (2), 1, dest[1], 1, (vDSP_Length) n, (vDSP_Length) fLen);
                    vDSP_conv (x[1] - off, 1, rev (3), 1, tmp,     1, (vDSP_Length) n, (vDSP_Length) fLen);
                    vDSP_vadd (dest[1], 1, tmp, 1, dest[1], 1, (vDSP_Length) n);
                    return;
                }
                break;
            case Routing::midSide:
                if (nc == 2)
                {
                    float* m = middle[0].data();
                    float* s = middle[1].data();
                    const float* l = x[0] - off;
                    const float* r = x[1] - off;
                    const int len = fLen - 1 + n;
                    int i = 0;
                    for (; i + 4 <= len; i += 4)
                    {
                        const Float4 lv = load4 (l + i), rv = load4 (r + i);
                        store4 (m + i, lv + rv);
                        store4 (s + i, lv - rv);
                    }
                    for (; i < len; ++i) { m[i] = l[i] + r[i]; s[i] = l[i] - r[i]; }
                    vDSP_conv (m, 1, rev (0), 1, dest[0], 1, (vDSP_Length) n, (vDSP_Length) fLen);
                    vDSP_conv (s, 1, rev (1), 1, dest[1], 1, (vDSP_Length) n, (vDSP_Length) fLen);
                    toLeftRight (dest[0], dest[1], n);
                    return;
                }
                break;
        }
    }
   #endif
    if (slot.routing == Routing::mono && nc == 2)
    {
        setTapsStereoMono (x[0] - fStart, x[1] - fStart, taps (0) + fStart, fLen, dest[0], dest[1], n);
        return;
    }
    if (slot.routing == Routing::matrix && nc == 2 && numCh == 2)
    {
        setTapsMatrix2 (x[0] - fStart, x[1] - fStart, taps (0) + fStart, taps (1) + fStart, taps (2) + fStart, taps (3) + fStart, fLen, dest[0], dest[1], n);
        return;
    }
    for (int c = 0; c < nc; ++c) std::fill (dest[c], dest[c] + n, 0.0f);
    switch (slot.routing)
    {
        case Routing::mono:     for (int c = 0; c < nc; ++c) addTaps (x[c] - fStart, taps (0) + fStart, fLen, dest[c], n); break;
        case Routing::diagonal: for (int c = 0; c < nc; ++c) addTaps (x[c] - fStart, taps (std::min (c, slot.numIrs - 1)) + fStart, fLen, dest[c], n); break;
        case Routing::matrix:
            for (int c = 0; c < nc; ++c)
                for (int in = 0; in < numCh; ++in) addTaps (x[in] - fStart, taps (2 * c + in) + fStart, fLen, dest[c], n);
            break;
        case Routing::midSide:
        {
            if (nc < 2) break;
            float* m = middle[0].data();
            float* s = middle[1].data();
            const float* l = x[0] - direct;
            const float* r = x[1] - direct;
            for (int i = 0; i < direct + n; ++i) { m[i] = l[i] + r[i]; s[i] = l[i] - r[i]; }
            addTaps (m + direct - fStart, taps (0) + fStart, fLen, dest[0], n);
            addTaps (s + direct - fStart, taps (1) + fStart, fLen, dest[1], n);
            toLeftRight (dest[0], dest[1], n);
            break;
        }
    }
}

void PartitionedConvolver::process (float* const* channels, int numChannels, int numSamples) noexcept
{
    if (P == 0) return;
    const int nc = std::min (numCh, numChannels);

    int pos = 0;
    while (pos < numSamples)
    {
        const int k = std::min (step - fill % step, numSamples - pos);
        float* io[2] = { channels[0] + pos, nc > 1 ? channels[1] + pos : nullptr };

        for (int s = 0; s < numStages; ++s)
        {
            auto& stage = stages[(size_t) s];
            for (int c = 0; c < nc; ++c) std::copy (io[c], io[c] + k, stage.in[(size_t) c].data() + stage.size + stage.fill);
        }
        if (direct > 0)
        {
            if (pastAt + k > (int) past[0].size())
            {
                for (int c = 0; c < nc; ++c) std::copy (past[(size_t) c].begin() + (pastAt - direct), past[(size_t) c].begin() + pastAt, past[(size_t) c].begin());
                pastAt = direct;
            }
            for (int c = 0; c < nc; ++c) std::copy (io[c], io[c] + k, past[(size_t) c].data() + pastAt);
        }

        gather (io, nc, k, false);
        if (fading)
        {
            float* old[2] = { fadeWork.data(), fadeWork.data() + step };
            gather (old, nc, k, true);
            const float inv = 1.0f / (float) P;
            for (int c = 0; c < nc; ++c)
                for (int i = 0; i < k; ++i)
                {
                    const float t = (float) (fill + i + 1) * inv;
                    io[c][i] = old[c][i] + (io[c][i] - old[c][i]) * t;
                }
        }
        pastAt += direct > 0 ? k : 0;
        fill += k;
        pos += k;
        for (int s = 0; s < numStages; ++s) stages[(size_t) s].fill += k;

        if (fill == P)
        {
            fill = 0;
            boundary();
        }
        for (int s = 0; s < numStages; ++s)
            if (stages[(size_t) s].fill == stages[(size_t) s].size) run (s);
    }
}

/** What comes out for the next n samples with today's IR (or the one that fades out). */
void PartitionedConvolver::gather (float* const* dest, int nc, int n, bool old) noexcept
{
    if (direct > 0) firstTaps (slots[(size_t) (old ? prevSlot : activeSlot)], dest, nc, n);
    else            for (int c = 0; c < nc; ++c) std::fill (dest[c], dest[c] + n, 0.0f);
    for (int s = 0; s < numStages; ++s)
    {
        const auto& stage = stages[(size_t) s];
        if (! (old ? stage.outOldNonZero : stage.outNonZero)) continue;
        for (int c = 0; c < nc; ++c)
        {
            const float* ready = (old ? stage.outOld : stage.out)[(size_t) c].data() + stage.fill;
            float* d = dest[c];
            int i = 0;
            for (; i + 4 <= n; i += 4) store4 (d + i, load4 (d + i) + load4 (ready + i));
            for (; i < n; ++i) d[i] += ready[i];
        }
    }
}

/** Every P samples: a new IR comes in here, and the one before has faded out. */
void PartitionedConvolver::boundary() noexcept
{
    fading = false;
    if ((shared.load (std::memory_order_acquire) & kFresh) != 0)
    {
        const int fresh = shared.exchange (prevSlot, std::memory_order_acq_rel) & 3;
        prevSlot = activeSlot;
        activeSlot = fresh;
        fading = true;
        // Larger Gardner stages (size > P) mid-partition keep prevSlot's remaining tail in outOld and compute activeSlot now.
        for (int s = 0; s < numStages; ++s)
        {
            auto& stage = stages[(size_t) s];
            if (stage.fill > 0 && stage.fill < stage.size)
            {
                if (! stage.fdlWarm && slots[(size_t) activeSlot].stageActive[(size_t) s]) warmStageFdl (s);
                stage.outOldNonZero = stage.outNonZero;
                if (stage.outNonZero)
                    for (int c = 0; c < numCh; ++c)
                        std::copy (stage.out[(size_t) c].begin() + stage.fill,
                                   stage.out[(size_t) c].end(),
                                   stage.outOld[(size_t) c].begin() + stage.fill);
                stage.outNonZero = produce (s, slots[(size_t) activeSlot], stage.out);
            }
        }
    }
}

void PartitionedConvolver::warmStageFdl (int index) noexcept
{
    auto& stage = stages[(size_t) index];
    const int size = stage.size;
    if (stage.hist[0].empty()) { stage.fdlWarm = true; return; }
    const int histLen = (int) stage.hist[0].size();
    // Backfill all `parts` FDL slots from the raw input history ring ending at `histPos`.
    for (int p = 0; p < stage.parts; ++p)
    {
        int slotIdx = stage.head - p;
        if (slotIdx < 0) slotIdx += stage.parts;
        const int endPos = stage.histPos - p * size;
        const int startPos = endPos - 2 * size;
        for (int c = 0; c < numCh; ++c)
        {
            const float* h = stage.hist[(size_t) c].data();
            float* tmp = stage.time.data();
            for (int i = 0; i < 2 * size; ++i)
            {
                int idx = (startPos + i) % histLen;
                if (idx < 0) idx += histLen;
                tmp[i] = h[idx];
            }
            float* bins = stage.fdl[(size_t) c].data() + (size_t) slotIdx * 2 * (size_t) size;
            stage.fft->forwardUnscaled (tmp, bins, bins + size);
        }
    }
    stage.fdlWarm = true;
}

/** A stage has collected a partition of input: work out what it adds to the next one. */
void PartitionedConvolver::run (int index) noexcept
{
    auto& stage = stages[(size_t) index];
    const int size = stage.size;
    stage.fill = 0;
    stage.head = stage.head + 1 < stage.parts ? stage.head + 1 : 0;

    // Record raw partition in small-stage history ring so we can skip forward FFT while dormant and backfill on wake!
    const bool hasHist = ! stage.hist[0].empty();
    if (hasHist)
    {
        const int histLen = (int) stage.hist[0].size();
        for (int c = 0; c < numCh; ++c)
        {
            const float* src = stage.in[(size_t) c].data() + size;
            std::copy (src, src + size, stage.hist[(size_t) c].data() + stage.histPos);
        }
        stage.histPos += size;
        if (stage.histPos >= histLen) stage.histPos = 0;
    }

    const auto& act = slots[(size_t) activeSlot];
    const auto& prv = slots[(size_t) prevSlot];
    const bool actNeeds = act.numIrs == 0 ? (stage.firstTap == 0) : act.stageActive[(size_t) index];
    const bool prvNeeds = fading && (prv.numIrs == 0 ? (stage.firstTap == 0) : prv.stageActive[(size_t) index]);

    if (hasHist && ! actNeeds && ! prvNeeds)
    {
        for (int c = 0; c < numCh; ++c)
        {
            auto& in = stage.in[(size_t) c];
            std::copy (in.begin() + size, in.end(), in.begin());
        }
        stage.fdlWarm = false;
        stage.outNonZero = false;
        stage.outOldNonZero = false;
        return;
    }

    if (! stage.fdlWarm)
    {
        warmStageFdl (index);
        for (int c = 0; c < numCh; ++c)
        {
            auto& in = stage.in[(size_t) c];
            std::copy (in.begin() + size, in.end(), in.begin());
        }
    }
    else
    {
        for (int c = 0; c < numCh; ++c)
        {
            auto& in = stage.in[(size_t) c];
            float* bins = stage.fdl[(size_t) c].data() + (size_t) stage.head * 2 * (size_t) size;
           #if defined (__aarch64__)
            if (stage.fft->supportsSplitTime())
            {
                const float* src = in.data();
                float* ev = bins;
                float* od = bins + size;
                for (int i = 0; i < size; i += 4)
                {
                    const float32x4x2_t d = vld2q_f32 (src + 2 * i);
                    vst1q_f32 (ev + i, d.val[0]);
                    vst1q_f32 (od + i, d.val[1]);
                }
                stage.fft->forwardSplitUnscaled (ev, od);
            }
            else
           #endif
            {
                stage.fft->forwardUnscaled (in.data(), bins, bins + size);
            }
            std::copy (in.begin() + size, in.end(), in.begin());   // slide the window
        }
    }
    stage.outNonZero = produce (index, act, stage.out);
    stage.outOldNonZero = fading ? produce (index, prv, stage.outOld) : false;
}

bool PartitionedConvolver::produce (int index, const Slot& slot, std::array<std::vector<float>, 2>& dest) noexcept
{
    auto& stage = stages[(size_t) index];
    const int size = stage.size;
    if (slot.numIrs == 0)
    {
        // no IR yet: the input passes (the sample by sample part does it where there is one)
        if (stage.firstTap > 0) return false;
        for (int c = 0; c < numCh; ++c)
            std::copy (stage.in[(size_t) c].begin(), stage.in[(size_t) c].begin() + size, dest[(size_t) c].begin());   // has slid already
        return true;
    }

    const int used = slot.used[(size_t) index];
    if (used == 0 || ! slot.stageActive[(size_t) index])
        return false;

    const uint64_t mask = slot.activeMask[(size_t) index];
    int activeIdx[128];
    int nAct = 0;
    for (int p = 0; p < used; ++p)
        if (p >= 64 || (mask & (uint64_t (1) << p)) != 0)
            activeIdx[nAct++] = p;
    if (nAct == 0) return false;

    // output += input * ir; with sign: output += (left + sign * right) * ir
    auto add = [&] (int out, int in, int ir, float sign = 0.0f)
    {
        const bool two = sign < 0.0f || sign > 0.0f;
        const float* h = slot.spectra[(size_t) index].data() + (size_t) (ir * stage.parts) * 2 * (size_t) size;
        const float* x = stage.fdl[(size_t) in].data();
        const float* y = stage.fdl[1].data();
        const float* xs[4];
        const float* ys[4] {};
        const float* hs[4];
        for (int k = 0; k < nAct; k += 4)
        {
            const int count = std::min (4, nAct - k);
            for (int q = 0; q < count; ++q)
            {
                const int p = activeIdx[k + q];
                int at = stage.head - p;
                if (at < 0) at += stage.parts;
                xs[q] = x + (size_t) at * 2 * (size_t) size;
                if (two) ys[q] = y + (size_t) at * 2 * (size_t) size;
                hs[q] = h + (size_t) p * 2 * (size_t) size;
            }
            float* acc = stage.acc[(size_t) out].data();
            if (two) addProducts<true> (count, acc, xs, ys, sign, hs, size);
            else     addProducts<false> (count, acc, xs, ys, sign, hs, size);
        }
    };

    if (numCh == 2)
    {
        const float* baseH = slot.spectra[(size_t) index].data();
        const size_t irStride = (size_t) stage.parts * 2 * (size_t) size;
        const float* x0 = stage.fdl[0].data();
        const float* x1 = stage.fdl[1].data();
        float* acc0 = stage.acc[0].data();
        float* acc1 = stage.acc[1].data();
        constexpr int kBatch = 4;
        const float* xs0[kBatch];
        const float* xs1[kBatch];
        if (slot.routing == Routing::mono)
        {
            const float* hs[kBatch];
            for (int k = 0; k < nAct; k += kBatch)
            {
                const int count = std::min (kBatch, nAct - k);
                for (int q = 0; q < count; ++q)
                {
                    const int p = activeIdx[k + q];
                    int at = stage.head - p;
                    if (at < 0) at += stage.parts;
                    xs0[q] = x0 + (size_t) at * 2 * (size_t) size;
                    xs1[q] = x1 + (size_t) at * 2 * (size_t) size;
                    hs[q]  = baseH + (size_t) p * 2 * (size_t) size;
                }
                if (k == 0) addProductsMono2<true>  (acc0, acc1, xs0, xs1, hs, count, size);
                else        addProductsMono2<false> (acc0, acc1, xs0, xs1, hs, count, size);
            }
        }
        else if (slot.routing == Routing::diagonal)
        {
            const float* h0Base = baseH;
            const float* h1Base = baseH + (size_t) std::min (1, slot.numIrs - 1) * irStride;
            const float* h0s[kBatch];
            const float* h1s[kBatch];
            for (int k = 0; k < nAct; k += kBatch)
            {
                const int count = std::min (kBatch, nAct - k);
                for (int q = 0; q < count; ++q)
                {
                    const int p = activeIdx[k + q];
                    int at = stage.head - p;
                    if (at < 0) at += stage.parts;
                    xs0[q] = x0 + (size_t) at * 2 * (size_t) size;
                    xs1[q] = x1 + (size_t) at * 2 * (size_t) size;
                    h0s[q] = h0Base + (size_t) p * 2 * (size_t) size;
                    h1s[q] = h1Base + (size_t) p * 2 * (size_t) size;
                }
                if (k == 0) addProductsDiagonal2<true>  (acc0, acc1, xs0, xs1, h0s, h1s, count, size);
                else        addProductsDiagonal2<false> (acc0, acc1, xs0, xs1, h0s, h1s, count, size);
            }
        }
        else if (slot.routing == Routing::midSide)
        {
            const float* hmBase = baseH;
            const float* hsBase = baseH + irStride;
            const float* hms[kBatch];
            const float* hss[kBatch];
            for (int k = 0; k < nAct; k += kBatch)
            {
                const int count = std::min (kBatch, nAct - k);
                for (int q = 0; q < count; ++q)
                {
                    const int p = activeIdx[k + q];
                    int at = stage.head - p;
                    if (at < 0) at += stage.parts;
                    xs0[q] = x0 + (size_t) at * 2 * (size_t) size;
                    xs1[q] = x1 + (size_t) at * 2 * (size_t) size;
                    hms[q] = hmBase + (size_t) p * 2 * (size_t) size;
                    hss[q] = hsBase + (size_t) p * 2 * (size_t) size;
                }
                if (k == 0) addProductsMidSide2<true>  (acc0, acc1, xs0, xs1, hms, hss, count, size);
                else        addProductsMidSide2<false> (acc0, acc1, xs0, xs1, hms, hss, count, size);
            }
            toLeftRight (acc0, acc1, 2 * size);
        }
        else
        {
            const float* h00Base = baseH;
            const float* h01Base = baseH + irStride;
            const float* h10Base = baseH + 2 * irStride;
            const float* h11Base = baseH + 3 * irStride;
            constexpr int kMatBatch = 4;
            const float* h00s[kMatBatch]; const float* h01s[kMatBatch];
            const float* h10s[kMatBatch]; const float* h11s[kMatBatch];
            for (int k = 0; k < nAct; k += kMatBatch)
            {
                const int count = std::min (kMatBatch, nAct - k);
                for (int q = 0; q < count; ++q)
                {
                    const int p = activeIdx[k + q];
                    int at = stage.head - p;
                    if (at < 0) at += stage.parts;
                    xs0[q]  = x0 + (size_t) at * 2 * (size_t) size;
                    xs1[q]  = x1 + (size_t) at * 2 * (size_t) size;
                    const size_t off = (size_t) p * 2 * (size_t) size;
                    h00s[q] = h00Base + off; h01s[q] = h01Base + off;
                    h10s[q] = h10Base + off; h11s[q] = h11Base + off;
                }
                if (k == 0) addProductsMatrix2<true>  (acc0, acc1, xs0, xs1, h00s, h01s, h10s, h11s, count, size);
                else        addProductsMatrix2<false> (acc0, acc1, xs0, xs1, h00s, h01s, h10s, h11s, count, size);
            }
        }
    }
    else
    {
        for (int c = 0; c < numCh; ++c) std::fill (stage.acc[(size_t) c].begin(), stage.acc[(size_t) c].end(), 0.0f);
        switch (slot.routing)
        {
            case Routing::mono:     for (int c = 0; c < numCh; ++c) add (c, c, 0); break;
            case Routing::diagonal: for (int c = 0; c < numCh; ++c) add (c, c, std::min (c, slot.numIrs - 1)); break;
            case Routing::matrix:
                for (int c = 0; c < numCh; ++c)
                    for (int in = 0; in < numCh; ++in) add (c, in, 2 * c + in);
                break;
            case Routing::midSide:
                break;
        }
    }
    for (int c = 0; c < numCh; ++c)
    {
        float* acc = stage.acc[(size_t) c].data();
        stage.fft->inverseSecondHalfUnscaled (acc, acc + size, dest[(size_t) c].data());
    }
    return true;
}

} // namespace st::dsp
