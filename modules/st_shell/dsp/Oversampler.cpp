namespace st::dsp
{

//==============================================================================
void Oversampler::HalfBand::prepare (float transitionWidth, float stopbandDb, int numChannels, int maxLowBlock, bool isUp)
{
    const auto design = juce::dsp::FilterDesign<float>::designFIRLowpassHalfBandEquirippleMethod (transitionWidth, stopbandDb);
    const float* c = design->getRawCoefficients();
    order = (int) design->getFilterOrder();

    const int numTaps = order + 1, half = numTaps / 2;
    pairTaps.clear();
    for (int k = 0; k < half; k += 2) pairTaps.push_back (c[k]);
    centreTap = c[half];

    pairHistory = order / 2;                                 // the newest tap sits on the sample that has just arrived
    centreDelay = isUp ? order / 4 : half / 2 + 1;           // going down, the odd phase is one half-sample later
    pairs.assign ((size_t) numChannels, std::vector<float> ((size_t) (pairHistory + maxLowBlock), 0.0f));
    centre.assign (isUp ? 0 : (size_t) numChannels, std::vector<float> ((size_t) (centreDelay + maxLowBlock), 0.0f));
}

void Oversampler::HalfBand::reset() noexcept
{
    for (auto& x : pairs)  std::fill (x.begin(), x.end(), 0.0f);
    for (auto& x : centre) std::fill (x.begin(), x.end(), 0.0f);
}

/** x[0] is the oldest sample the first output needs, x[pairHistory] the newest. */
void Oversampler::HalfBand::filter (const float* x, float* out, int n) const noexcept
{
    const float* taps = pairTaps.data();
    const int numPairs = (int) pairTaps.size(), last = pairHistory;

    int i = 0;
    for (; i + 16 <= n; i += 16)
    {
        const float* a = x + i;
        const float* b = x + i + last;
        Float4 y0 = four (0.0f), y1 = y0, y2 = y0, y3 = y0;
        for (int k = 0; k < numPairs; ++k)
        {
            const Float4 t = four (taps[k]);
            y0 += (load4 (a + k)      + load4 (b - k)) * t;
            y1 += (load4 (a + k + 4)  + load4 (b - k + 4)) * t;
            y2 += (load4 (a + k + 8)  + load4 (b - k + 8)) * t;
            y3 += (load4 (a + k + 12) + load4 (b - k + 12)) * t;
        }
        store4 (out + i, y0);
        store4 (out + i + 4, y1);
        store4 (out + i + 8, y2);
        store4 (out + i + 12, y3);
    }
    for (; i + 4 <= n; i += 4)
    {
        const float* a = x + i;
        const float* b = x + i + last;
        Float4 y = four (0.0f);
        for (int k = 0; k < numPairs; ++k) y += (load4 (a + k) + load4 (b - k)) * four (taps[k]);
        store4 (out + i, y);
    }
    for (; i < n; ++i)
    {
        const float* a = x + i;
        const float* b = x + i + last;
        float y = 0.0f;
        for (int k = 0; k < numPairs; ++k) y += (a[k] + b[-k]) * taps[k];
        out[i] = y;
    }
}

void Oversampler::up (HalfBand& h, int channel, const float* in, float* out, int n) noexcept
{
    auto& line = h.pairs[(size_t) channel];
    float* x = line.data();
    float* fresh = x + h.pairHistory;
    for (int i = 0; i < n; ++i) fresh[i] = 2.0f * in[i];

    const float* late = fresh - h.centreDelay;
    const float g = h.centreTap;
    float block[256];
    for (int start = 0; start < n; start += 256)
    {
        const int len = std::min (256, n - start);
        h.filter (x + start, block, len);
        float* o = out + 2 * start;
        const float* c = late + start;
        for (int i = 0; i < len; ++i)
        {
            o[2 * i] = block[i];
            o[2 * i + 1] = c[i] * g;
        }
    }
    std::memmove (x, x + n, (size_t) h.pairHistory * sizeof (float));
}

void Oversampler::down (HalfBand& h, int channel, const float* in, float* out, int n) noexcept
{
    auto& line = h.pairs[(size_t) channel];
    auto& other = h.centre[(size_t) channel];
    float* x = line.data();
    float* c = other.data();
    float* even = x + h.pairHistory;
    float* odd = c + h.centreDelay;
    for (int i = 0; i < n; ++i)
    {
        even[i] = in[2 * i];
        odd[i] = in[2 * i + 1];
    }

    const float g = h.centreTap;
    float block[256];
    for (int start = 0; start < n; start += 256)
    {
        const int len = std::min (256, n - start);
        h.filter (x + start, block, len);
        for (int i = 0; i < len; ++i) out[start + i] = block[i] + c[start + i] * g;
    }
    std::memmove (x, x + n, (size_t) h.pairHistory * sizeof (float));
    std::memmove (c, c + n, (size_t) h.centreDelay * sizeof (float));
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
        // the first stage sits right above the audible range and is twice as steep; later ones need less attenuation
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
        rounding[(size_t) i] = { extra > 0.0f, (1.0f - extra) / (1.0f + extra) };
    }
    roundingState.assign ((size_t) numCh, {});

    requestedIndex.store (std::clamp (requestedIndex.load(), 0, numFactors - 1));
    activeIndex = requestedIndex.load();
    reset();
}

void Oversampler::reset() noexcept
{
    for (auto& s : stages) { s.up.reset(); s.down.reset(); }
    for (auto& s : roundingState) s.fill (0.0f);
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
            std::copy (in, in + n, buffers[0][(size_t) c].data());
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

    const auto round = rounding[(size_t) activeIndex];
    for (int c = 0; c < channels; ++c)
    {
        float* out = output.getChannelPointer ((size_t) c);
        if (activeIndex == 0)
            std::copy_n (buffers[0][(size_t) c].data(), n, out);
        for (int s = activeIndex - 1; s >= 0; --s)
            down (stages[(size_t) s].down, c, buffers[(size_t) s + 1][(size_t) c].data(), s > 0 ? buffers[(size_t) s][(size_t) c].data() : out, n << s);

        if (round.active)
        {
            auto [before, y] = roundingState[(size_t) c];
            const float a = round.coefficient;
            for (int i = 0; i < n; ++i)
            {
                const float x = out[i];
                y = before + a * (x - y);
                before = x;
                out[i] = y;
            }
            roundingState[(size_t) c] = { before, y };
        }
    }
}

} // namespace st::dsp
