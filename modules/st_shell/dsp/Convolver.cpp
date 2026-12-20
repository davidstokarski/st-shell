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
    }
    for (auto& a : acc) a.assign (2 * (size_t) size, 0.0f);
    time.assign (2 * (size_t) size, 0.0f);
    head = fill = 0;
}

void PartitionedConvolver::Stage::reset() noexcept
{
    for (auto* v : { &in, &out, &outOld, &fdl })
        for (auto& x : *v) std::fill (x.begin(), x.end(), 0.0f);
    fill = 0;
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
            if (numParts > 1) stages[(size_t) numStages++].prepare (P, P, numParts - 1, numCh);
            if (P > kSmall)   stages[(size_t) numStages++].prepare (kSmall, kSmall, P / kSmall - 1, numCh);
        }
    }
    step = P;
    for (int s = 0; s < numStages; ++s) step = std::min (step, stages[(size_t) s].size);

    int largestStage = 16;
    for (auto& slot : slots)
    {
        for (int s = 0; s < 2; ++s)
        {
            const auto& stage = stages[(size_t) s];
            slot.spectra[(size_t) s].assign (s < numStages ? (size_t) (maxIrCount * stage.parts) * 2 * (size_t) stage.size : 0, 0.0f);
            if (s < numStages) largestStage = std::max (largestStage, stage.size);
        }
        for (int i = 0; i < 4; ++i) slot.first[(size_t) i].assign (i < maxIrCount ? (size_t) direct : 0, 0.0f);
        slot.numIrs = 0;
        slot.used = {};
        slot.routing = Routing::mono;
    }
    shared.store (2);
    writerSlot = 3; activeSlot = 0; prevSlot = 1;

    writerWork.assign (2 * (size_t) largestStage, 0.0f);
    for (int c = 0; c < 2; ++c)
        past[(size_t) c].assign (direct > 0 && c < numCh ? (size_t) (direct + std::max (2048, 4 * direct)) : 0, 0.0f);
    fadeWork.assign (2 * (size_t) step, 0.0f);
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

    for (int i = 0; i < count; ++i)
    {
        for (int j = 0; j < direct; ++j) slot.first[(size_t) i][(size_t) j] = j < length ? scale * irs[i][j] : 0.0f;

        for (int s = 0; s < numStages; ++s)
        {
            auto& stage = stages[(size_t) s];
            const int size = stage.size, used = std::clamp ((length - stage.firstTap + size - 1) / size, 0, stage.parts);
            slot.used[(size_t) s] = used;
            for (int p = 0; p < used; ++p)
            {
                const int start = stage.firstTap + p * size, n = std::min (size, length - start);
                for (int j = 0; j < n; ++j) writerWork[(size_t) j] = scale * irs[i][start + j];
                std::fill (writerWork.begin() + n, writerWork.begin() + 2 * size, 0.0f);
                float* dest = slot.spectra[(size_t) s].data() + (size_t) (i * stage.parts + p) * 2 * (size_t) size;
                stage.writerFft->forward (writerWork.data(), dest, dest + size);
            }
        }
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
            for (int j = 0; j < taps; ++j, --p)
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

    /** acc += x * h for `size` packed bins (see RealFft), `count` partitions at once. `two`: x is the sum (sign = 1) or the
        difference (-1) of two inputs. */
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
        for (int k = 0; k < size; k += 4)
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

    /** Mid and side next to each other -> left and right. */
    void toLeftRight (float* mid, float* side, int n) noexcept
    {
        for (int i = 0; i < n; ++i) { const float m = mid[i], s = side[i]; mid[i] = m + s; side[i] = m - s; }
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
    for (int c = 0; c < nc; ++c) std::fill (dest[c], dest[c] + n, 0.0f);
    switch (slot.routing)
    {
        case Routing::mono:     for (int c = 0; c < nc; ++c) addTaps (x[c], taps (0), direct, dest[c], n); break;
        case Routing::diagonal: for (int c = 0; c < nc; ++c) addTaps (x[c], taps (std::min (c, slot.numIrs - 1)), direct, dest[c], n); break;
        case Routing::matrix:
            for (int c = 0; c < nc; ++c)
                for (int in = 0; in < numCh; ++in) addTaps (x[in], taps (2 * c + in), direct, dest[c], n);
            break;
        case Routing::midSide:
        {
            if (nc < 2) break;
            float* m = middle[0].data();
            float* s = middle[1].data();
            const float* l = x[0] - direct;
            const float* r = x[1] - direct;
            for (int i = 0; i < direct + n; ++i) { m[i] = l[i] + r[i]; s[i] = l[i] - r[i]; }
            addTaps (m + direct, taps (0), direct, dest[0], n);
            addTaps (s + direct, taps (1), direct, dest[1], n);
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
        for (int c = 0; c < nc; ++c)
        {
            const auto& stage = stages[(size_t) s];
            const float* ready = (old ? stage.outOld : stage.out)[(size_t) c].data() + stage.fill;
            for (int i = 0; i < n; ++i) dest[c][i] += ready[i];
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
    }
}

/** A stage has collected a partition of input: work out what it adds to the next one. */
void PartitionedConvolver::run (int index) noexcept
{
    auto& stage = stages[(size_t) index];
    const int size = stage.size;
    stage.fill = 0;
    stage.head = stage.head + 1 < stage.parts ? stage.head + 1 : 0;
    for (int c = 0; c < numCh; ++c)
    {
        auto& in = stage.in[(size_t) c];
        float* bins = stage.fdl[(size_t) c].data() + (size_t) stage.head * 2 * (size_t) size;
        stage.fft->forward (in.data(), bins, bins + size);
        std::copy (in.begin() + size, in.end(), in.begin());   // slide the window
    }
    produce (index, slots[(size_t) activeSlot], stage.out);
    if (fading) produce (index, slots[(size_t) prevSlot], stage.outOld);
}

void PartitionedConvolver::produce (int index, const Slot& slot, std::array<std::vector<float>, 2>& dest) noexcept
{
    auto& stage = stages[(size_t) index];
    const int size = stage.size;
    if (slot.numIrs == 0)
    {
        // no IR yet: the input passes (the sample by sample part does it where there is one)
        for (int c = 0; c < numCh; ++c)
            if (stage.firstTap > 0) std::fill (dest[(size_t) c].begin(), dest[(size_t) c].end(), 0.0f);
            else                    std::copy (stage.in[(size_t) c].begin(), stage.in[(size_t) c].begin() + size, dest[(size_t) c].begin());   // has slid already
        return;
    }

    const int used = slot.used[(size_t) index];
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
        for (int k = 0; k < used; k += 4)
        {
            const int count = std::min (4, used - k);
            for (int p = 0; p < count; ++p)
            {
                int at = stage.head - (k + p);
                if (at < 0) at += stage.parts;
                xs[p] = x + (size_t) at * 2 * (size_t) size;
                if (two) ys[p] = y + (size_t) at * 2 * (size_t) size;
                hs[p] = h + (size_t) (k + p) * 2 * (size_t) size;
            }
            float* acc = stage.acc[(size_t) out].data();
            if (two) addProducts<true> (count, acc, xs, ys, sign, hs, size);
            else     addProducts<false> (count, acc, xs, ys, sign, hs, size);
        }
    };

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
            if (numCh < 2) break;
            add (0, 0, 0, 1.0f);
            add (1, 0, 1, -1.0f);
            toLeftRight (stage.acc[0].data(), stage.acc[1].data(), 2 * size);
            break;
    }
    for (int c = 0; c < numCh; ++c)
    {
        float* acc = stage.acc[(size_t) c].data();
        stage.fft->inverse (acc, acc + size, stage.time.data());
        std::copy (stage.time.begin() + size, stage.time.end(), dest[(size_t) c].begin());
    }
}

} // namespace st::dsp
