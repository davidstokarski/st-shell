namespace st
{

//==============================================================================
void MeterSource::prepare (double sampleRate, float rmsWindowMs)
{
    rmsCoeff = (float) std::exp (-1.0 / (juce::jmax (1.0, sampleRate) * rmsWindowMs * 0.001));
    const double a = (double) rmsCoeff, b = 1.0 - a;
    double p = 1.0;
    for (int i = 15; i >= 0; --i)
    {
        rmsWeights[i] = (float) (b * p);
        p *= a;
    }
    rmsA16 = (float) p;
    reset();
}

void MeterSource::reset()
{
    for (auto& p : peaks) p.store (0.0f);
    for (auto& r : rmsValues) r.store (0.0f);
    meanSquare.fill (0.0f);
}

void MeterSource::push (const float* const* channels, int numChannels, int numSamples) noexcept
{
    const int nc = juce::jmin (numChannels, maxChannels);
    channelsSeen.store (nc, std::memory_order_relaxed);

    const float a = rmsCoeff, b = 1.0f - a, a16 = rmsA16;
    using namespace dsp;
    const Float4 w0 = load4 (rmsWeights), w1 = load4 (rmsWeights + 4),
                 w2 = load4 (rmsWeights + 8), w3 = load4 (rmsWeights + 12);

    if (nc == 2 && numSamples >= 16)
    {
        const float* xL = channels[0];
        const float* xR = channels[1];
        float ms0 = meanSquare[0], ms1 = meanSquare[1];
        Float4 pL0 = four (0.0f), pL1 = pL0, pR0 = pL0, pR1 = pL0;
        int i = 0;
        for (; i + 16 <= numSamples; i += 16)
        {
            const Float4 l0 = load4 (xL + i), l1 = load4 (xL + i + 4), l2 = load4 (xL + i + 8), l3 = load4 (xL + i + 12);
            const Float4 r0 = load4 (xR + i), r1 = load4 (xR + i + 4), r2 = load4 (xR + i + 8), r3 = load4 (xR + i + 12);
            pL0 = larger (pL0, larger (magnitude (l0), magnitude (l1)));
            pL1 = larger (pL1, larger (magnitude (l2), magnitude (l3)));
            pR0 = larger (pR0, larger (magnitude (r0), magnitude (r1)));
            pR1 = larger (pR1, larger (magnitude (r2), magnitude (r3)));
            const Float4 sL = (l0 * l0 * w0 + l1 * l1 * w1) + (l2 * l2 * w2 + l3 * l3 * w3);
            const Float4 sR = (r0 * r0 * w0 + r1 * r1 * w1) + (r2 * r2 * w2 + r3 * r3 * w3);
            ms0 = a16 * ms0 + dsp::sum (sL);
            ms1 = a16 * ms1 + dsp::sum (sR);
        }
        float pk0 = largest (larger (pL0, pL1)), pk1 = largest (larger (pR0, pR1));
        for (; i < numSamples; ++i)
        {
            const float vl = xL[i], vr = xR[i];
            pk0 = juce::jmax (pk0, std::abs (vl));
            pk1 = juce::jmax (pk1, std::abs (vr));
            ms0 = a * ms0 + b * vl * vl;
            ms1 = a * ms1 + b * vr * vr;
        }
        const float ms[2] = { (std::isfinite (ms0) && ms0 >= 1.0e-20f) ? ms0 : 0.0f,
                              (std::isfinite (ms1) && ms1 >= 1.0e-20f) ? ms1 : 0.0f };
        const float pk[2] = { pk0, pk1 };
        for (size_t c = 0; c < 2; ++c)
        {
            meanSquare[c] = ms[c];
            auto& peakAtomic = peaks[c];
            float prev = peakAtomic.load (std::memory_order_relaxed);
            while (pk[c] > prev && ! peakAtomic.compare_exchange_weak (prev, pk[c], std::memory_order_relaxed)) {}
            rmsValues[c].store (std::sqrt (ms[c]), std::memory_order_relaxed);
        }
        return;
    }

    for (int c = 0; c < nc; ++c)
    {
        const float* x = channels[c];
        float pk = 0.0f;
        float ms = meanSquare[(size_t) c];
        int i = 0;

        if (numSamples >= 16)
        {
            Float4 p0 = four (0.0f), p1 = p0;
            for (; i + 16 <= numSamples; i += 16)
            {
                const Float4 x0 = load4 (x + i), x1 = load4 (x + i + 4), x2 = load4 (x + i + 8), x3 = load4 (x + i + 12);
                p0 = larger (p0, larger (magnitude (x0), magnitude (x1)));
                p1 = larger (p1, larger (magnitude (x2), magnitude (x3)));
                ms = a16 * ms + dsp::sum ((x0 * x0 * w0 + x1 * x1 * w1) + (x2 * x2 * w2 + x3 * x3 * w3));
            }
            pk = largest (larger (p0, p1));
        }
        for (; i < numSamples; ++i)
        {
            const float v = x[i];
            pk = juce::jmax (pk, std::abs (v));
            ms = a * ms + b * v * v;
        }

        if (! std::isfinite (ms)) ms = 0.0f;
        if (ms < 1.0e-20f) ms = 0.0f;
        meanSquare[(size_t) c] = ms;

        auto& peakAtomic = peaks[(size_t) c];
        float prev = peakAtomic.load (std::memory_order_relaxed);
        while (pk > prev && ! peakAtomic.compare_exchange_weak (prev, pk, std::memory_order_relaxed)) {}

        rmsValues[(size_t) c].store (std::sqrt (ms), std::memory_order_relaxed);
    }
}

MeterSource::Reading MeterSource::read() noexcept
{
    Reading r;
    r.numChannels = channelsSeen.load();
    for (size_t c = 0; c < (size_t) maxChannels; ++c)
    {
        r.peak[c] = peaks[c].exchange (0.0f, std::memory_order_relaxed);
        r.rms[c] = rmsValues[c].load (std::memory_order_relaxed);
    }
    if (r.numChannels == 1)
    {
        r.peak[1] = r.peak[0];
        r.rms[1] = r.rms[0];
    }
    return r;
}

//==============================================================================
AnalyzerSource::AnalyzerSource() : buffer ((size_t) fifoSize, 0.0f), history ((size_t) historySize, 0.0f) {}

void AnalyzerSource::prepare (double sr)
{
    sampleRate.store (sr);
    fifo.reset();
}

void AnalyzerSource::push (const float* const* channels, int numChannels, int numSamples) noexcept
{
    if (numChannels <= 0)
        return;

    const bool feed = active.load (std::memory_order_relaxed);
    for (int done = 0; done < numSamples;)
    {
        // history tap (always): the mono sum, up to the end of the ring at a time
        const uint32_t w = historyWrite.load (std::memory_order_relaxed);
        const int at = (int) (w & (uint32_t) (historySize - 1));
        const int n = juce::jmin (numSamples - done, historySize - at);
        float* mono = history.data() + at;
        const float g = 1.0f / (float) numChannels;
        if (numChannels == 2)
        {
            const float* l = channels[0] + done;
            const float* r = channels[1] + done;
            using namespace dsp;
            const Float4 half = four (0.5f);
            int i = 0;
            for (; i + 16 <= n; i += 16)
            {
                store4 (mono + i,      (load4 (l + i)      + load4 (r + i))      * half);
                store4 (mono + i + 4,  (load4 (l + i + 4)  + load4 (r + i + 4))  * half);
                store4 (mono + i + 8,  (load4 (l + i + 8)  + load4 (r + i + 8))  * half);
                store4 (mono + i + 12, (load4 (l + i + 12) + load4 (r + i + 12)) * half);
            }
            for (; i + 4 <= n; i += 4)
                store4 (mono + i, (load4 (l + i) + load4 (r + i)) * half);
            for (; i < n; ++i) mono[i] = (l[i] + r[i]) * 0.5f;
        }
        else if (numChannels == 1)
        {
            std::memcpy (mono, channels[0] + done, (size_t) n * sizeof (float));
        }
        else
            for (int i = 0; i < n; ++i)
            {
                float sum = 0.0f;
                for (int c = 0; c < numChannels; ++c) sum += channels[c][done + i];
                mono[i] = sum * g;
            }

        // the plug-in's own display
        if (const int toWrite = feed ? juce::jmin (n, fifo.getFreeSpace()) : 0; toWrite > 0)
        {
            int s1, n1, s2, n2;
            fifo.prepareToWrite (toWrite, s1, n1, s2, n2);
            std::copy_n (mono, n1, buffer.data() + s1);
            std::copy_n (mono + n1, n2, buffer.data() + s2);
            fifo.finishedWrite (n1 + n2);
        }
        historyWrite.store (w + (uint32_t) n, std::memory_order_release);
        done += n;
    }
}

void AnalyzerSource::readLatest (float* dest, int n) const noexcept
{
    n = juce::jlimit (0, historySize, n);
    readFrom (historyWrite.load (std::memory_order_acquire) - (uint32_t) n, dest, n);
}

void AnalyzerSource::readFrom (uint32_t position, float* dest, int n) const noexcept
{
    n = juce::jlimit (0, historySize, n);
    const int at = (int) (position & (uint32_t) (historySize - 1)), untilEnd = juce::jmin (n, historySize - at);
    std::memcpy (dest, history.data() + at, (size_t) untilEnd * sizeof (float));
    std::memcpy (dest + untilEnd, history.data(), (size_t) (n - untilEnd) * sizeof (float));
}

int AnalyzerSource::pull (float* dest, int max) noexcept
{
    const int toRead = juce::jmin (max, fifo.getNumReady());
    int s1, n1, s2, n2;
    fifo.prepareToRead (toRead, s1, n1, s2, n2);
    if (n1 > 0) std::copy (buffer.begin() + s1, buffer.begin() + s1 + n1, dest);
    if (n2 > 0) std::copy (buffer.begin() + s2, buffer.begin() + s2 + n2, dest + n1);
    fifo.finishedRead (n1 + n2);
    return n1 + n2;
}

//==============================================================================
SpectrumAnalyzer::SpectrumAnalyzer (AnalyzerSource& s, Options o) : source (s), opts (o)
{
    fftSize = 1 << opts.fftOrder;
    fft = std::make_unique<dsp::RealFft> (opts.fftOrder);
    ring.assign ((size_t) fftSize, 0.0f);
    silentSamples = fftSize;
    window.resize ((size_t) fftSize);
    juce::dsp::WindowingFunction<float>::fillWindowingTables (window.data(), (size_t) fftSize,
                                                             juce::dsp::WindowingFunction<float>::blackmanHarris, false);
    // Scaled here, so that a bin's power needs no factor any more: a sine at full scale reads 0 dB
    // (coherent gain of the window ~0.35875).
    juce::FloatVectorOperations::multiply (window.data(), fft->forwardScale() * 2.0f / ((float) fftSize * 0.35875f), fftSize);
    time.assign ((size_t) fftSize, 0.0f);
    re.assign ((size_t) fftSize / 2, 0.0f);
    im.assign ((size_t) fftSize / 2, 0.0f);
    power.assign ((size_t) fftSize / 2 + 1, 0.0f);
    levels.assign ((size_t) opts.numDisplayPoints, opts.floorDb);
    shown = levels;
    targets.assign ((size_t) opts.numDisplayPoints, opts.floorDb);
    freqs.resize ((size_t) opts.numDisplayPoints);
    scratch.resize (8192);

    for (int i = 0; i < opts.numDisplayPoints; ++i)
    {
        const float t = (float) i / (float) (opts.numDisplayPoints - 1);
        freqs[(size_t) i] = opts.minHz * std::pow (opts.maxHz / opts.minHz, t);
    }
}

void SpectrumAnalyzer::clear()
{
    std::fill (ring.begin(), ring.end(), 0.0f);
    silentSamples = fftSize;
    std::fill (levels.begin(), levels.end(), opts.floorDb);
}

void SpectrumAnalyzer::rebuildMapping (double sr)
{
    lastSampleRate = sr;
    targetsAreSilence = false;
    const float binHz = (float) (sr / fftSize);
    const int numBins = fftSize / 2 + 1, n = opts.numDisplayPoints;
    points.resize ((size_t) n);
    numSeparateBins = 0;

    for (int i = 0; i < n; ++i)
    {
        const float f = freqs[(size_t) i];
        const float fLo = (i > 0 ? std::sqrt (f * freqs[(size_t) i - 1]) : f);
        const float fHi = (i < n - 1 ? std::sqrt (f * freqs[(size_t) i + 1]) : f);
        const float bLo = fLo / binHz, bHi = fHi / binHz;

        auto& p = points[(size_t) i];
        p.offsetDb = opts.slopeDbPerOct * std::log2 (f / 1000.0f);
        p.aboveNyquist = f > sr * 0.5;

        if (bHi - bLo < 1.0f)
        {
            const float pos = juce::jlimit (0.0f, (float) (numBins - 2), f / binHz);
            p.first = (int) pos;
            p.last = p.first - 1;
            p.fraction = pos - (float) p.first;
            if (! p.aboveNyquist) numSeparateBins = juce::jmax (numSeparateBins, p.first + 2);
        }
        else
        {
            p.first = juce::jlimit (0, numBins - 1, (int) std::ceil (bLo));
            p.last = juce::jlimit (p.first, numBins - 1, (int) std::floor (bHi));
            p.fraction = 0.0f;
        }
    }
    binDb.assign ((size_t) numSeparateBins, opts.floorDb);
}

/** Into the ring, a stretch at a time. */
void SpectrumAnalyzer::feed (const float* samples, int n) noexcept
{
    // A block this quiet leaves every bin at the floor, whatever its content (|bin| <= 2 * the largest sample).
    const float inaudible = 0.5f * std::pow (10.0f, opts.floorDb * 0.05f);
    const auto range = juce::FloatVectorOperations::findMinAndMax (samples, n);
    const bool silent = range.getStart() > -inaudible && range.getEnd() < inaudible;
    silentSamples = silent ? juce::jmin (fftSize, silentSamples + n) : 0;

    for (int done = 0; done < n;)
    {
        const int len = juce::jmin (n - done, fftSize - ringPos);
        std::memcpy (ring.data() + ringPos, samples + done, (size_t) len * sizeof (float));
        ringPos = (ringPos + len) & (fftSize - 1);
        done += len;
    }
}

/** The transform of what is in the ring, as smoothed dB values of the display points. */
void SpectrumAnalyzer::readTargets() noexcept
{
    const dsp::FastNoDenormals noDenormals;
    const bool silence = silentSamples >= fftSize;
    if (silence && targetsAreSilence) return;   // they are the same every time
    targetsAreSilence = silence;

    const float floorPower = std::pow (10.0f, opts.floorDb * 0.1f);
    const int numBins = fftSize / 2 + 1;

    if (silence)
    {
        std::fill (power.begin(), power.end(), floorPower);
    }
    else
    {
        using namespace dsp;
        const int older = fftSize - ringPos;
        juce::FloatVectorOperations::multiply (time.data(), ring.data() + ringPos, window.data(), older);
        juce::FloatVectorOperations::multiply (time.data() + older, ring.data(), window.data() + older, ringPos);
        fft->forwardUnscaled (time.data(), re.data(), im.data());

        const Float4 least = four (floorPower);
        for (int b = 0; b < fftSize / 2; b += 4)
        {
            const Float4 r = load4 (re.data() + b), i = load4 (im.data() + b);
            store4 (power.data() + b, larger (r * r + i * i, least));   // (in this order: not-a-number ends at the floor)
        }
        power[0] = juce::jmax (floorPower, re[0] * re[0]);
        power[(size_t) numBins - 1] = juce::jmax (floorPower, im[0] * im[0]);
    }

    auto toDb = [] (float p) { return 10.0f * std::log10 (juce::jlimit (1.0e-14f, 1.0e20f, p)); };
    for (int b = 0; b < numSeparateBins; ++b)
        binDb[(size_t) b] = toDb (power[(size_t) b]);

    // 1) Per display point: power-average the bins it covers (or interpolate when narrower than a bin).
    for (int i = 0; i < opts.numDisplayPoints; ++i)
    {
        const auto& p = points[(size_t) i];
        float db = opts.floorDb;
        if (p.aboveNyquist) {}
        else if (p.last < p.first)
        {
            const float a = binDb[(size_t) p.first];
            db = a + (binDb[(size_t) p.first + 1] - a) * p.fraction;
        }
        else
        {
            float sum = 0.0f;
            for (int b = p.first; b <= p.last; ++b) sum += power[(size_t) b];
            db = toDb (sum / (float) (p.last - p.first + 1));
        }
        targets[(size_t) i] = db + p.offsetDb;
    }

    // 2) Fractional-octave smoothing across display points (keeps the curve calm and readable).
    for (int pass = 0; pass < opts.smoothingPasses; ++pass)
    {
        float prev = targets[0];
        for (int i = 1; i < opts.numDisplayPoints - 1; ++i)
        {
            const float cur = targets[(size_t) i];
            targets[(size_t) i] = 0.25f * prev + 0.5f * cur + 0.25f * targets[(size_t) i + 1];
            prev = cur;
        }
    }
}

/** Compares with the levels at the time of the last yes, so that slow movements add up until they are seen. */
bool SpectrumAnalyzer::movedVisibly() noexcept
{
    constexpr float visible = 0.01f;   // dB: a fraction of a pixel in any display
    const float low = opts.lowestShownDb;
    for (size_t i = 0; i < levels.size(); ++i)
        if (std::abs (juce::jmax (low, levels[i]) - juce::jmax (low, shown[i])) > visible)
        {
            shown = levels;
            return true;
        }
    return false;
}

bool SpectrumAnalyzer::update (double elapsedSeconds)
{
    ST_PROFILE_SCOPE ("SpectrumAnalyzer::update");
    const double sr = source.getSampleRate();
    if (std::abs (sr - lastSampleRate) > 0.5)
        rebuildMapping (sr);

    // Pull everything available into the ring buffer.
    int got = 0;
    if (opts.nonConsuming)
    {
        // Read exactly [lastHistory, w): continuous samples even when the audio thread writes meanwhile.
        const uint32_t w = source.getHistoryPosition();
        const uint32_t avail = historyPrimed ? w - lastHistory : w;
        const uint32_t limit = (uint32_t) juce::jmin ((int) scratch.size(), AnalyzerSource::historySize / 2);
        const uint32_t start = avail > limit ? w - limit : (historyPrimed ? lastHistory : 0u);
        const int fresh = (int) juce::jmin (avail, limit);
        historyPrimed = true;
        lastHistory = w;
        got = fresh;
        if (fresh > 0)
        {
            source.readFrom (start, scratch.data(), fresh);
            feed (scratch.data(), fresh);
        }
    }
    else
    {
        int n = 0;
        while ((n = source.pull (scratch.data(), (int) scratch.size())) > 0)
        {
            feed (scratch.data(), n);
            got += n;
        }
    }
    newSamples += got;

    pendingSeconds += elapsedSeconds;
    idleSeconds = got > 0 ? 0.0 : idleSeconds + elapsedSeconds;

    if (newSamples < (opts.hopSize > 0 ? opts.hopSize : 64))
    {
        // Audio is still arriving (just not a whole hop yet, e.g. big host buffers): hold, don't flicker.
        if (idleSeconds < 0.12) return false;

        // No data any more (transport stopped): let the display decay gracefully.
        const float fall = (float) (opts.releaseDbPerSec * pendingSeconds);
        pendingSeconds = 0.0;
        for (auto& l : levels)
            l = juce::jmax (opts.floorDb, l - fall);
        return movedVisibly();
    }

    newSamples = 0;
    const double since = juce::jmin (0.25, pendingSeconds);
    const float fall = (float) (opts.releaseDbPerSec * since);
    // rise smoothing per elapsed time (opts.attack is the share per 1/60 s), so the analyser feels the same at
    // 60 Hz, 120 Hz or with an FFT only every few frames
    const float rise = 1.0f - std::pow (1.0f - juce::jlimit (0.0f, 0.999f, opts.attack), (float) juce::jmax (0.25, since * 60.0));
    pendingSeconds = 0.0;

    readTargets();

    // 3) Ballistics
    for (int i = 0; i < opts.numDisplayPoints; ++i)
    {
        const float db = targets[(size_t) i];
        auto& l = levels[(size_t) i];
        if (db > l) l += (db - l) * rise;
        else        l = juce::jmax (db, l - fall);
    }

    return movedVisibly();
}

juce::Path SpectrumAnalyzer::createPath (juce::Rectangle<float> b, float minDb, float maxDb, float minHz, float maxHz, bool closed) const
{
    juce::Path p;
    const float logMin = std::log (minHz), logRange = std::log (maxHz) - logMin;
    bool started = false;
    juce::Point<float> prev;

    for (int i = 0; i < (int) levels.size(); ++i)
    {
        const float f = freqs[(size_t) i];
        if (f < minHz * 0.9f || f > maxHz * 1.1f) continue;

        const float x = b.getX() + b.getWidth() * (std::log (f) - logMin) / logRange;
        const float y = juce::jmap (juce::jlimit (minDb - 6.0f, maxDb, levels[(size_t) i]), minDb, maxDb, b.getBottom(), b.getY());
        const juce::Point<float> pt (x, y);

        if (! started)
        {
            if (closed) { p.startNewSubPath (x, b.getBottom()); p.lineTo (pt); }
            else p.startNewSubPath (pt);
            started = true;
        }
        else
        {
            const auto mid = (prev + pt) * 0.5f;
            p.quadraticTo (prev, mid);
        }
        prev = pt;
    }

    if (started)
    {
        p.lineTo (prev);
        if (closed)
        {
            p.lineTo (prev.x, b.getBottom());
            p.closeSubPath();
        }
    }
    return p;
}

void SpectrumAnalyzer::createOutline (juce::Rectangle<float> b, float minDb, float maxDb, float minHz, float maxHz, std::vector<juce::Point<float>>& out, float tolerance) const
{
    out.clear();
    // the points are evenly spaced in log (frequency), so in x as well
    const int n = (int) levels.size();
    if (n < 2) return;
    const float logMin = std::log (minHz), perLog = b.getWidth() / (std::log (maxHz) - logMin);
    const float stepLog = std::log (opts.maxHz / opts.minHz) / (float) (n - 1), logFirst = std::log (opts.minHz);
    const int first = juce::jlimit (0, n - 1, (int) std::ceil ((std::log (minHz * 0.9f) - logFirst) / stepLog - 1.0e-3f));
    const int last = juce::jlimit (0, n - 1, (int) std::floor ((std::log (maxHz * 1.1f) - logFirst) / stepLog + 1.0e-3f));
    if (last <= first) return;

    const float dx = stepLog * perLog, x0 = b.getX() + (logFirst + stepLog * (float) first - logMin) * perLog;
    const float perDb = -b.getHeight() / (maxDb - minDb), top = b.getY();
    auto yAt = [&] (int i) { return top + (juce::jlimit (minDb - 6.0f, maxDb, levels[(size_t) i]) - maxDb) * perDb; };

    // Quadratic pieces from middle to middle of neighbouring points, bent towards the point between: split until a piece
    // is flat to a tenth of a pixel (at the usual tolerance); then what isn't needed is left out again.
    const float flat = 0.4f * tolerance;
    out.reserve ((size_t) (last - first) * 2 + 4);
    float before = yAt (first), here = yAt (first + 1), x = x0 + dx;
    out.push_back ({ x0, before });
    out.push_back ({ x0 + 0.5f * dx, 0.5f * (before + here) });
    for (int i = first + 1; i < last; ++i, x += dx)
    {
        const float next = yAt (i + 1);
        const float startY = 0.5f * (before + here), endY = 0.5f * (here + next);
        const float bend = std::abs (before - 2.0f * here + next) * 0.125f;   // from the straight line, in pixels
        const int pieces = bend < flat ? 1 : (bend < 4.0f * flat ? 2 : (bend < 16.0f * flat ? 4 : 8));
        for (int k = 1; k < pieces; ++k)
        {
            const float t = (float) k / (float) pieces, u = 1.0f - t;
            out.push_back ({ x + (t - 0.5f) * dx, u * u * startY + 2.0f * u * t * here + t * t * endY });
        }
        out.push_back ({ x + 0.5f * dx, endY });
        before = here;
        here = next;
    }
    out.push_back ({ x, here });
    thinOut (out, tolerance - flat);
}

void SpectrumAnalyzer::thinOut (std::vector<juce::Point<float>>& line, float tolerance)
{
    if (line.size() < 3) return;
    // from the last point that stays: the slopes that pass close enough to every point since
    constexpr float any = std::numeric_limits<float>::max();
    size_t kept = 0;
    auto from = line[0];
    float least = -any, most = any;
    for (size_t i = 1; i < line.size(); ++i)
    {
        const auto p = line[i];
        float dx = juce::jmax (1.0e-6f, p.x - from.x);
        if (const float slope = (p.y - from.y) / dx; slope < least || slope > most)
        {
            from = line[++kept] = line[i - 1];     // (kept < i: nothing still needed is overwritten)
            dx = juce::jmax (1.0e-6f, p.x - from.x);
            least = -any;
            most = any;
        }
        least = juce::jmax (least, (p.y - tolerance - from.y) / dx);
        most = juce::jmin (most, (p.y + tolerance - from.y) / dx);
    }
    line[++kept] = line.back();
    line.resize (kept + 1);
}

} // namespace st
