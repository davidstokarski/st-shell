namespace st::dsp
{

//==============================================================================
// BiquadCoeffs
//==============================================================================
BiquadCoeffs BiquadCoeffs::design (BiquadType type, double sampleRate, double freq, double q, double gainDb) noexcept
{
    const double fs = sampleRate > 0.0 ? sampleRate : 44100.0;
    const double f  = std::clamp (freq, 1.0e-3, 0.4999 * fs);
    q = std::max (q, 1.0e-4);

    const double w0 = kTwoPi * f / fs;
    const double cw = std::cos (w0);
    const double sw = std::sin (w0);
    const double sh = std::sin (0.5 * w0);
    const double oneMinusCos = 2.0 * sh * sh; // accurate for tiny w0
    const double alpha = sw / (2.0 * q);
    const double A = std::pow (10.0, gainDb / 40.0);

    double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

    switch (type)
    {
        case BiquadType::lowPass:
            b0 = 0.5 * oneMinusCos; b1 = oneMinusCos; b2 = b0;
            a0 = 1.0 + alpha; a1 = -2.0 * cw; a2 = 1.0 - alpha;
            break;
        case BiquadType::highPass:
            b0 = 0.5 * (1.0 + cw); b1 = -(1.0 + cw); b2 = b0;
            a0 = 1.0 + alpha; a1 = -2.0 * cw; a2 = 1.0 - alpha;
            break;
        case BiquadType::bandPass:
            b0 = alpha; b1 = 0.0; b2 = -alpha;
            a0 = 1.0 + alpha; a1 = -2.0 * cw; a2 = 1.0 - alpha;
            break;
        case BiquadType::notch:
            b0 = 1.0; b1 = -2.0 * cw; b2 = 1.0;
            a0 = 1.0 + alpha; a1 = -2.0 * cw; a2 = 1.0 - alpha;
            break;
        case BiquadType::allPass:
            b0 = 1.0 - alpha; b1 = -2.0 * cw; b2 = 1.0 + alpha;
            a0 = 1.0 + alpha; a1 = -2.0 * cw; a2 = 1.0 - alpha;
            break;
        case BiquadType::peak:
            b0 = 1.0 + alpha * A; b1 = -2.0 * cw; b2 = 1.0 - alpha * A;
            a0 = 1.0 + alpha / A; a1 = -2.0 * cw; a2 = 1.0 - alpha / A;
            break;
        case BiquadType::lowShelf:
        {
            const double sa = 2.0 * std::sqrt (A) * alpha;
            b0 = A * ((A + 1) - (A - 1) * cw + sa);
            b1 = 2 * A * ((A - 1) - (A + 1) * cw);
            b2 = A * ((A + 1) - (A - 1) * cw - sa);
            a0 = (A + 1) + (A - 1) * cw + sa;
            a1 = -2 * ((A - 1) + (A + 1) * cw);
            a2 = (A + 1) + (A - 1) * cw - sa;
            break;
        }
        case BiquadType::highShelf:
        {
            const double sa = 2.0 * std::sqrt (A) * alpha;
            b0 = A * ((A + 1) + (A - 1) * cw + sa);
            b1 = -2 * A * ((A - 1) + (A + 1) * cw);
            b2 = A * ((A + 1) + (A - 1) * cw - sa);
            a0 = (A + 1) - (A - 1) * cw + sa;
            a1 = 2 * ((A - 1) - (A + 1) * cw);
            a2 = (A + 1) - (A - 1) * cw - sa;
            break;
        }
    }

    const double inv = 1.0 / a0;
    return { b0 * inv, b1 * inv, b2 * inv, a1 * inv, a2 * inv };
}

std::complex<double> BiquadCoeffs::response (double hz, double sampleRate) const noexcept
{
    const double w = kTwoPi * hz / sampleRate;
    const std::complex<double> z1 = std::polar (1.0, -w);
    const std::complex<double> z2 = z1 * z1;
    return (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
}

//==============================================================================
// Biquad block processing
//==============================================================================
void Biquad::process (float* data, int numSamples, int channel) noexcept
{
    FastNoDenormals noDenormals;
    if (numSamples >= kBlockFrom)
    {
        getPlan().processMono (s1[(size_t) channel], s2[(size_t) channel], data, numSamples);
        return;
    }
    double z1 = s1[(size_t) channel], z2 = s2[(size_t) channel];
    const auto c = coeffs;
    for (int i = 0; i < numSamples; ++i)
    {
        const double x = data[i];
        const double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        data[i] = (float) y;
    }
    s1[(size_t) channel] = flushDenormal (z1);
    s2[(size_t) channel] = flushDenormal (z2);
}

void Biquad::process (float* left, float* right, int numSamples) noexcept
{
    FastNoDenormals noDenormals;
    if (numSamples >= kBlockFrom)
    {
        getPlan().processStereo (s1[0], s2[0], s1[1], s2[1], left, right, numSamples);
        return;
    }
    Double2 z1 = pair (s1[0], s1[1]), z2 = pair (s2[0], s2[1]);
    const Double2 b0 = pair (coeffs.b0), b1 = pair (coeffs.b1), b2 = pair (coeffs.b2), a1 = pair (coeffs.a1), a2 = pair (coeffs.a2);
    for (int i = 0; i < numSamples; ++i)
    {
        const Double2 x = pair (left[i], right[i]);
        const Double2 y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        left[i] = (float) first (y);
        right[i] = (float) second (y);
    }
    s1[0] = flushDenormal (first (z1));
    s1[1] = flushDenormal (second (z1));
    s2[0] = flushDenormal (first (z2));
    s2[1] = flushDenormal (second (z2));
}

void Biquad::process (juce::AudioBuffer<float>& buffer, int numSamples) noexcept
{
    const int chans = std::min (numCh, buffer.getNumChannels());
    int ch = 0;
    if (chans >= 2)
    {
        process (buffer.getWritePointer (0), buffer.getWritePointer (1), numSamples);
        ch = 2;
    }
    for (; ch < chans; ++ch)
        process (buffer.getWritePointer (ch), numSamples, ch);
}

void Biquad::processCascade (Biquad* const* filters, int count, float* data, int numSamples, int channel) noexcept
{
    if (count <= 0 || numSamples <= 0)
        return;
    FastNoDenormals noDenormals;
    const auto ch = (size_t) channel;
    int idx = 0;
    while (idx < count)
    {
        const int rem = count - idx;
        if (rem >= 4)
        {
            const BlockSectionPlan* plans[4] { &filters[idx]->getPlan(), &filters[idx + 1]->getPlan(),
                                               &filters[idx + 2]->getPlan(), &filters[idx + 3]->getPlan() };
            double* s1p[4] { &filters[idx]->s1[ch], &filters[idx + 1]->s1[ch],
                             &filters[idx + 2]->s1[ch], &filters[idx + 3]->s1[ch] };
            double* s2p[4] { &filters[idx]->s2[ch], &filters[idx + 1]->s2[ch],
                             &filters[idx + 2]->s2[ch], &filters[idx + 3]->s2[ch] };
            BlockSectionPlan::processMonoTdfCascade<4> (plans, s1p, s2p, data, numSamples);
            idx += 4;
        }
        else if (rem == 3)
        {
            const BlockSectionPlan* plans[3] { &filters[idx]->getPlan(), &filters[idx + 1]->getPlan(), &filters[idx + 2]->getPlan() };
            double* s1p[3] { &filters[idx]->s1[ch], &filters[idx + 1]->s1[ch], &filters[idx + 2]->s1[ch] };
            double* s2p[3] { &filters[idx]->s2[ch], &filters[idx + 1]->s2[ch], &filters[idx + 2]->s2[ch] };
            BlockSectionPlan::processMonoTdfCascade<3> (plans, s1p, s2p, data, numSamples);
            idx += 3;
        }
        else if (rem == 2)
        {
            const BlockSectionPlan* plans[2] { &filters[idx]->getPlan(), &filters[idx + 1]->getPlan() };
            double* s1p[2] { &filters[idx]->s1[ch], &filters[idx + 1]->s1[ch] };
            double* s2p[2] { &filters[idx]->s2[ch], &filters[idx + 1]->s2[ch] };
            BlockSectionPlan::processMonoTdfCascade<2> (plans, s1p, s2p, data, numSamples);
            idx += 2;
        }
        else
        {
            filters[idx]->process (data, numSamples, channel);
            ++idx;
        }
    }
}

void Biquad::processCascade (Biquad* const* filters, int count, float* left, float* right, int numSamples) noexcept
{
    if (count <= 0 || numSamples <= 0)
        return;
    if (count == 1)
    {
        filters[0]->process (left, right, numSamples);
        return;
    }
    FastNoDenormals noDenormals;
    constexpr int kTile = 64;
    Double2 io[kTile];
    for (int off = 0; off < numSamples; off += kTile)
    {
        const int m = std::min (kTile, numSamples - off);
        int i = 0;
        for (; i + 4 <= m; i += 4)
        {
            Double2 l01, l23, r01, r23;
            widen (load4 (left + off + i), l01, l23);
            widen (load4 (right + off + i), r01, r23);
            io[i]     = zipLow (l01, r01);
            io[i + 1] = zipHigh (l01, r01);
            io[i + 2] = zipLow (l23, r23);
            io[i + 3] = zipHigh (l23, r23);
        }
        for (; i < m; ++i) io[i] = pair ((double) left[off + i], (double) right[off + i]);

        int idx = 0;
        while (idx < count)
        {
            const int rem = count - idx;
            auto runN = [&] (auto tag)
            {
                constexpr int N = decltype (tag)::value;
                const BlockSectionPlan* plans[N];
                Double2 s1v[N], s2v[N];
                Double2* s1p[N];
                Double2* s2p[N];
                for (int s = 0; s < N; ++s)
                {
                    auto* f = filters[idx + s];
                    plans[s] = &f->getPlan();
                    s1v[s] = pair (f->s1[0], f->s1[1]);
                    s2v[s] = pair (f->s2[0], f->s2[1]);
                    s1p[s] = &s1v[s];
                    s2p[s] = &s2v[s];
                }
                BlockSectionPlan::processDouble2TdfCascade<N> (plans, s1p, s2p, io, m);
                for (int s = 0; s < N; ++s)
                {
                    auto* f = filters[idx + s];
                    f->s1[0] = flushDenormal (first (s1v[s]));  f->s1[1] = flushDenormal (second (s1v[s]));
                    f->s2[0] = flushDenormal (first (s2v[s]));  f->s2[1] = flushDenormal (second (s2v[s]));
                }
                idx += N;
            };
            if (rem >= 4)      runN (std::integral_constant<int, 4> {});
            else if (rem == 3) runN (std::integral_constant<int, 3> {});
            else if (rem == 2) runN (std::integral_constant<int, 2> {});
            else
            {
                auto* f = filters[idx++];
                Double2 s1v = pair (f->s1[0], f->s1[1]), s2v = pair (f->s2[0], f->s2[1]);
                f->getPlan().processDouble2 (s1v, s2v, io, m);
                f->s1[0] = flushDenormal (first (s1v));  f->s1[1] = flushDenormal (second (s1v));
                f->s2[0] = flushDenormal (first (s2v));  f->s2[1] = flushDenormal (second (s2v));
            }
        }

        i = 0;
        for (; i + 4 <= m; i += 4)
        {
            store4 (left + off + i,  narrow (zipLow (io[i], io[i + 1]),  zipLow (io[i + 2], io[i + 3])));
            store4 (right + off + i, narrow (zipHigh (io[i], io[i + 1]), zipHigh (io[i + 2], io[i + 3])));
        }
        for (; i < m; ++i)
        {
            left[off + i]  = (float) first (io[i]);
            right[off + i] = (float) second (io[i]);
        }
    }
}

//==============================================================================
// Svf
//==============================================================================
SvfCoeffs SvfCoeffs::design (SvfMode mode, double sampleRate, double freq, double q, double gainDb) noexcept
{
    const double fs = sampleRate > 0.0 ? sampleRate : 44100.0;
    const double f  = std::clamp (freq, 1.0e-3, 0.4999 * fs);
    q = std::max (q, 1.0e-4);

    SvfCoeffs c;
    double g = std::tan (kPi * f / fs);
    double k = 1.0 / q;
    const double A = std::pow (10.0, gainDb / 40.0);

    switch (mode)
    {
        case SvfMode::lowPass:   c.m0 = 0;  c.m1 = 0;  c.m2 = 1;  break;
        case SvfMode::bandPass:  c.m0 = 0;  c.m1 = k;  c.m2 = 0;  break;
        case SvfMode::highPass:  c.m0 = 1;  c.m1 = -k; c.m2 = -1; break;
        case SvfMode::notch:     c.m0 = 1;  c.m1 = -k; c.m2 = 0;  break;
        case SvfMode::peak:      c.m0 = -1; c.m1 = k;  c.m2 = 2;  break; // low - high
        case SvfMode::allPass:   c.m0 = 1;  c.m1 = -2 * k; c.m2 = 0; break;
        case SvfMode::bell:
            k = 1.0 / (q * A);
            c.m0 = 1; c.m1 = k * (A * A - 1.0); c.m2 = 0;
            break;
        case SvfMode::lowShelf:
            g /= std::sqrt (A);
            c.m0 = 1; c.m1 = k * (A - 1.0); c.m2 = A * A - 1.0;
            break;
        case SvfMode::highShelf:
            g *= std::sqrt (A);
            c.m0 = A * A; c.m1 = k * (1.0 - A) * A; c.m2 = 1.0 - A * A;
            break;
    }

    c.g = g;
    c.k = k;
    c.a1 = 1.0 / (1.0 + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    return c;
}

std::complex<double> SvfCoeffs::response (double hz, double sampleRate) const noexcept
{
    // Digital response = analog prototype at the bilinear-warped frequency.
    const double wa = std::tan (kPi * std::clamp (hz, 0.0, 0.4999999 * sampleRate) / sampleRate) / g;
    const std::complex<double> s (0.0, wa);
    const std::complex<double> den = s * s + k * s + 1.0;
    const std::complex<double> v1 = s / den, v2 = 1.0 / den;
    return m0 + m1 * v1 + m2 * v2;
}

void Svf::process (float* data, int numSamples, int channel) noexcept
{
    FastNoDenormals noDenormals;
    if (numSamples >= kBlockFrom)
    {
        getPlan().processMono (ic1[(size_t) channel], ic2[(size_t) channel], data, numSamples);
        return;
    }
    const auto k = c;
    double s1 = ic1[(size_t) channel], s2 = ic2[(size_t) channel];
    for (int i = 0; i < numSamples; ++i)
    {
        const double x = data[i];
        const double v3 = x - s2;
        const double v1 = k.a1 * s1 + k.a2 * v3;
        const double v2 = s2 + k.a2 * s1 + k.a3 * v3;
        s1 = 2.0 * v1 - s1;
        s2 = 2.0 * v2 - s2;
        data[i] = (float) (k.m0 * x + k.m1 * v1 + k.m2 * v2);
    }
    ic1[(size_t) channel] = flushDenormal (s1);
    ic2[(size_t) channel] = flushDenormal (s2);
}

void Svf::process (float* left, float* right, int numSamples) noexcept
{
    FastNoDenormals noDenormals;
    if (numSamples >= kBlockFrom)
    {
        getPlan().processStereo (ic1[0], ic2[0], ic1[1], ic2[1], left, right, numSamples);
        return;
    }
    Double2 s1 = pair (ic1[0], ic1[1]), s2 = pair (ic2[0], ic2[1]);
    const Double2 a1 = pair (c.a1), a2 = pair (c.a2), a3 = pair (c.a3), m0 = pair (c.m0), m1 = pair (c.m1), m2 = pair (c.m2), two = pair (2.0);
    for (int i = 0; i < numSamples; ++i)
    {
        const Double2 x = pair (left[i], right[i]);
        const Double2 v3 = x - s2;
        const Double2 v1 = a1 * s1 + a2 * v3;
        const Double2 v2 = s2 + a2 * s1 + a3 * v3;
        s1 = two * v1 - s1;
        s2 = two * v2 - s2;
        const Double2 y = m0 * x + m1 * v1 + m2 * v2;
        left[i] = (float) first (y);
        right[i] = (float) second (y);
    }
    ic1[0] = flushDenormal (first (s1));
    ic1[1] = flushDenormal (second (s1));
    ic2[0] = flushDenormal (first (s2));
    ic2[1] = flushDenormal (second (s2));
}

void Svf::process (juce::AudioBuffer<float>& buffer, int numSamples) noexcept
{
    const int chans = std::min (numCh, buffer.getNumChannels());
    int ch = 0;
    if (chans >= 2)
    {
        process (buffer.getWritePointer (0), buffer.getWritePointer (1), numSamples);
        ch = 2;
    }
    for (; ch < chans; ++ch)
        process (buffer.getWritePointer (ch), numSamples, ch);
}

//==============================================================================
// OnePole
//==============================================================================
void OnePole::process (float* data, int numSamples, int channel) noexcept
{
    FastNoDenormals noDenormals;
    if (numSamples >= kBlockFrom)
    {
        getPlan().processMono (state[(size_t) channel], data, numSamples);
        return;
    }
    for (int i = 0; i < numSamples; ++i)
        data[i] = processSample (channel, data[i]);
    state[(size_t) channel] = flushDenormal (state[(size_t) channel]);
}

void OnePole::process (float* left, float* right, int numSamples) noexcept
{
    FastNoDenormals noDenormals;
    if (numSamples >= kBlockFrom)
    {
        getPlan().processStereo (state[0], state[1], left, right, numSamples);
        return;
    }
    Double2 s = pair (state[0], state[1]);
    const Double2 g = pair (G), two = pair (2.0);
    auto run = [&] (auto output)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const Double2 x = pair (left[i], right[i]);
            const Double2 v = (x - s) * g;
            const Double2 lp = v + s;
            s = lp + v;
            const Double2 y = output (x, lp);
            left[i] = (float) first (y);
            right[i] = (float) second (y);
        }
    };
    switch (type)
    {
        case OnePoleType::lowPass:  run ([] (Double2, Double2 lp) { return lp; }); break;
        case OnePoleType::highPass: run ([] (Double2 x, Double2 lp) { return x - lp; }); break;
        case OnePoleType::allPass:  run ([two] (Double2 x, Double2 lp) { return two * lp - x; }); break;
    }
    state[0] = flushDenormal (first (s));
    state[1] = flushDenormal (second (s));
}

void OnePole::process (juce::AudioBuffer<float>& buffer, int numSamples) noexcept
{
    const int chans = std::min (numCh, buffer.getNumChannels());
    int ch = 0;
    if (chans >= 2)
    {
        process (buffer.getWritePointer (0), buffer.getWritePointer (1), numSamples);
        ch = 2;
    }
    for (; ch < chans; ++ch)
        process (buffer.getWritePointer (ch), numSamples, ch);
}

std::complex<double> OnePole::getResponse (OnePoleType type, double sampleRate, double cutoffHz, double evalHz) noexcept
{
    const double g = std::tan (kPi * std::clamp (cutoffHz, 0.01, 0.49 * sampleRate) / sampleRate);
    const std::complex<double> s (0.0, std::tan (kPi * std::clamp (evalHz, 0.0, 0.4999999 * sampleRate) / sampleRate) / g);
    const std::complex<double> lp = 1.0 / (s + 1.0);
    switch (type)
    {
        case OnePoleType::lowPass:  return lp;
        case OnePoleType::highPass: return 1.0 - lp;
        case OnePoleType::allPass:  return 2.0 * lp - 1.0;
    }
    return lp;
}

//==============================================================================
// TiltFilter
//==============================================================================
void TiltFilter::updateCoeffs (float tilt) noexcept
{
    lastTilt = tilt;
    const double hiDb = (double) tilt * (double) maxGainDb;
    const double gHi = std::pow (10.0, hiDb / 20.0);
    const double wp = std::tan (kPi * std::clamp (pivot, 1.0, 0.49 * fs) / fs) * gHi; // warped pole
    G = wp / (1.0 + wp);
    gainHi = gHi;
    gainLo = 1.0 / gHi;
    planDirty = true;
}

std::complex<double> TiltFilter::getResponse (double sampleRate, double pivotHz, float tilt, float maxGainDb, double evalHz) noexcept
{
    const double gHi = std::pow (10.0, (double) std::clamp (tilt, -1.0f, 1.0f) * (double) maxGainDb / 20.0);
    const double wp = std::tan (kPi * std::clamp (pivotHz, 1.0, 0.49 * sampleRate) / sampleRate) * gHi;
    const std::complex<double> s (0.0, std::tan (kPi * std::clamp (evalHz, 0.0, 0.4999999 * sampleRate) / sampleRate));
    const std::complex<double> lp = wp / (s + wp);
    return gHi * (1.0 - lp) + lp / gHi;
}

void TiltFilter::process (juce::AudioBuffer<float>& buffer, int numSamples) noexcept
{
    FastNoDenormals noDenormals;
    const int chans = std::min (numCh, buffer.getNumChannels());

    if (! smoother.isSmoothing())
    {
        if (! juce::exactlyEqual (smoother.getCurrent(), lastTilt))
            updateCoeffs (smoother.getCurrent());
        if (numSamples >= kBlockFrom)
        {
            const auto& p = getPlan();
            for (int ch = 0; ch < chans; ch += 2)
            {
                if (ch + 1 < chans)
                    p.processStereo (state[(size_t) ch], state[(size_t) ch + 1], buffer.getWritePointer (ch), buffer.getWritePointer (ch + 1), numSamples);
                else
                    p.processMono (state[(size_t) ch], buffer.getWritePointer (ch), numSamples);
            }
            return;
        }
        for (int ch = 0; ch < chans; ch += 2)
        {
            auto* a = buffer.getWritePointer (ch);
            if (ch + 1 == chans)
            {
                for (int i = 0; i < numSamples; ++i) a[i] = processSample (ch, a[i]);
                break;
            }
            auto* b = buffer.getWritePointer (ch + 1);
            Double2 s = pair (state[(size_t) ch], state[(size_t) ch + 1]);
            const Double2 g = pair (G), hi = pair (gainHi), lo = pair (gainLo);
            for (int i = 0; i < numSamples; ++i)
            {
                const Double2 x = pair (a[i], b[i]);
                const Double2 v = (x - s) * g;
                const Double2 lp = v + s;
                s = lp + v;
                const Double2 y = hi * (x - lp) + lo * lp;
                a[i] = (float) first (y);
                b[i] = (float) second (y);
            }
            state[(size_t) ch] = first (s);
            state[(size_t) ch + 1] = second (s);
        }
    }
    else
    {
        for (int i = 0; i < numSamples; ++i)
        {
            updateCoeffs (smoother.getNext());
            for (int ch = 0; ch < chans; ++ch)
            {
                auto* d = buffer.getWritePointer (ch);
                d[i] = processSample (ch, d[i]);
            }
        }
    }

    for (int ch = 0; ch < chans; ++ch)
        state[(size_t) ch] = flushDenormal (state[(size_t) ch]);
}

void TiltFilter::process (juce::AudioBuffer<float>& buffer, int numSamples, const float* tiltPerSample) noexcept
{
    FastNoDenormals noDenormals;
    const int chans = std::min (numCh, buffer.getNumChannels());

    for (int i = 0; i < numSamples; ++i)
    {
        const float t = std::clamp (tiltPerSample[i], -1.0f, 1.0f);
        if (! juce::exactlyEqual (t, lastTilt))
            updateCoeffs (t);
        for (int ch = 0; ch < chans; ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            d[i] = processSample (ch, d[i]);
        }
    }
    smoother.setCurrentAndTarget (lastTilt);

    for (int ch = 0; ch < chans; ++ch)
        state[(size_t) ch] = flushDenormal (state[(size_t) ch]);
}

} // namespace st::dsp
