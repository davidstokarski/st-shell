// ST Shell DSP tests. Console app; exit code = number of failed checks.

#include <algorithm>
#include <random>
#include <st_shell/st_shell.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

using namespace st::dsp;

namespace
{
int gChecks = 0, gFailures = 0;

void check (bool ok, const std::string& what)
{
    ++gChecks;
    if (! ok)
    {
        ++gFailures;
        std::printf ("  FAIL: %s\n", what.c_str());
    }
}

std::string fmt (const char* f, ...)
{
    char buf[512];
    va_list args;
    va_start (args, f);
    std::vsnprintf (buf, sizeof (buf), f, args);
    va_end (args);
    return buf;
}

double toDb (double mag) { return 20.0 * std::log10 (std::max (mag, 1.0e-12)); }

const char* slopeName (Crossover::Slope s)
{
    switch (s)
    {
        case Crossover::Slope::db12: return "LR2";
        case Crossover::Slope::db24: return "LR4";
        case Crossover::Slope::db48: return "LR8";
    }
    return "?";
}

/** Magnitude spectrum (N/2+1 bins) of a real signal of length N (power of two). */
std::vector<float> magnitudeSpectrum (const float* x, int order)
{
    const int n = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) (2 * n), 0.0f);
    std::copy (x, x + n, buf.begin());
    fft.performFrequencyOnlyForwardTransform (buf.data(), true);
    buf.resize ((size_t) (n / 2 + 1));
    return buf;
}

std::vector<float> crossoverFreqs (int numBands)
{
    const int nS = numBands - 1;
    std::vector<float> f;
    if (nS <= 0)
        return f;
    if (nS == 1)
        return { 1000.0f };
    // <= 5 bands: 2.5-octave spacing from 40 Hz ("wide" bands); otherwise fill 50 Hz..15 kHz.
    const double spacing = nS <= 4 ? 2.5 : std::log2 (15000.0 / 50.0) / (nS - 1);
    const double start = nS <= 4 ? 40.0 : 50.0;
    for (int i = 0; i < nS; ++i)
        f.push_back ((float) (start * std::exp2 (spacing * i)));
    return f;
}

//==============================================================================
void testCrossoverImpulse()
{
    std::printf ("\n[Crossover] impulse: sum flatness, band centres, analytic match\n");
    const Crossover::Slope slopes[] = { Crossover::Slope::db12, Crossover::Slope::db24, Crossover::Slope::db48 };

    for (double fs : { 48000.0, 384000.0 })
    {
        const int order = fs > 100000.0 ? 18 : 15;
        const int N = 1 << order;
        const int block = 512;

        std::vector<juce::AudioBuffer<float>> bands (Crossover::kMaxBands);
        for (auto& b : bands)
            b.setSize (1, N);
        juce::AudioBuffer<float> in (1, N);

        for (auto slope : slopes)
        {
            double worstSum = 0.0, worstAnalytic = 0.0;
            std::string centreLine;

            for (int nb = 1; nb <= Crossover::kMaxBands; ++nb)
            {
                Crossover xo;
                xo.setNumBands (nb);
                xo.setSlope (slope);
                const auto freqs = crossoverFreqs (nb);
                for (int i = 0; i < (int) freqs.size(); ++i)
                    xo.setCrossoverFrequency (i, freqs[(size_t) i]);
                xo.prepare (fs, block, 1);

                in.clear();
                in.setSample (0, 0, 1.0f);
                for (auto& b : bands)
                    b.clear();

                for (int start = 0; start < N; start += block)
                {
                    juce::AudioBuffer<float> inView (in.getArrayOfWritePointers(), 1, start, block);
                    std::array<juce::AudioBuffer<float>, Crossover::kMaxBands> outViews;
                    for (int b = 0; b < Crossover::kMaxBands; ++b)
                        outViews[(size_t) b] = juce::AudioBuffer<float> (bands[(size_t) b].getArrayOfWritePointers(), 1, start, block);
                    xo.process (inView, outViews.data(), block);
                }

                // Sum flatness
                std::vector<float> sum ((size_t) N, 0.0f);
                bool finite = true;
                for (int b = 0; b < nb; ++b)
                {
                    const float* d = bands[(size_t) b].getReadPointer (0);
                    for (int i = 0; i < N; ++i)
                    {
                        sum[(size_t) i] += d[i];
                        finite = finite && std::isfinite (d[i]);
                    }
                }
                check (finite, fmt ("finite output fs=%.0f %s bands=%d", fs, slopeName (slope), nb));

                const auto sumMag = magnitudeSpectrum (sum.data(), order);
                const double binHz = fs / N;
                double maxDev = 0.0;
                for (int k = (int) std::ceil (20.0 / binHz); k <= (int) (20000.0 / binHz); ++k)
                    maxDev = std::max (maxDev, std::abs (toDb (sumMag[(size_t) k])));
                worstSum = std::max (worstSum, maxDev);
                check (maxDev <= 0.05, fmt ("sum flat fs=%.0f %s bands=%d dev=%.4f dB", fs, slopeName (slope), nb, maxDev));

                // Per-band: analytic vs measured, and centre level
                double minCentreDb = 0.0;
                for (int b = 0; b < nb; ++b)
                {
                    const auto mag = magnitudeSpectrum (bands[(size_t) b].getReadPointer (0), order);
                    double maxErr = 0.0;
                    for (int p = 0; p <= 160; ++p)
                    {
                        const double fTarget = 20.0 * std::pow (1000.0, p / 160.0);
                        const int k = std::max (1, (int) std::lround (fTarget / binHz));
                        const double fBin = k * binHz;
                        const double analytic = xo.getBandMagnitude (b, (float) fBin);
                        if (toDb (analytic) < -60.0)
                            continue;
                        maxErr = std::max (maxErr, std::abs (toDb (mag[(size_t) k]) - toDb (analytic)));
                    }
                    worstAnalytic = std::max (worstAnalytic, maxErr);
                    check (maxErr <= 0.2, fmt ("analytic match fs=%.0f %s bands=%d band=%d err=%.4f dB",
                                               fs, slopeName (slope), nb, b, maxErr));

                    // Edge bands: centre half a band-width beyond the outermost crossover.
                    const double ratio = nb > 2 ? (double) freqs[1] / freqs[0] : 8.0;
                    double centre;
                    if (nb == 1)           centre = 1000.0;
                    else if (b == 0)            centre = freqs[0] / std::sqrt (ratio);
                    else if (b == nb - 1)  centre = std::min (20000.0, freqs[(size_t) b - 1] * std::sqrt (ratio));
                    else                   centre = std::sqrt ((double) freqs[(size_t) b - 1] * freqs[(size_t) b]);
                    const int k = (int) std::lround (centre / binHz);
                    const double measured = toDb (mag[(size_t) k]);
                    const double analytic = toDb (xo.getBandMagnitude (b, (float) (k * binHz)));
                    check (std::abs (measured - analytic) <= 0.2,
                           fmt ("centre analytic fs=%.0f %s bands=%d band=%d meas=%.3f ana=%.3f",
                                fs, slopeName (slope), nb, b, measured, analytic));
                    minCentreDb = std::min (minCentreDb, measured);

                    if (nb <= 5) // wide (2.5 octave) bands: centre must be ~0 dB
                    {
                        // Theory for 2.5-octave bands: LR8 ~-0.01, LR4 ~-0.53, LR2 ~-2.83 dB
                        // (LR2's 12 dB/oct skirts overlap a lot; it's inherent, not an error).
                        const double tol = slope == Crossover::Slope::db48 ? 0.15 : slope == Crossover::Slope::db24 ? 0.6 : 3.0;
                        check (measured >= -tol && measured <= 0.05,
                               fmt ("centre ~0 dB fs=%.0f %s bands=%d band=%d level=%.3f dB (tol %.2f)",
                                    fs, slopeName (slope), nb, b, measured, tol));
                    }
                }
                centreLine += fmt (" %d:%.2f", nb, minCentreDb);
            }

            std::printf ("  fs=%6.0f %s  worst sum deviation %.5f dB | worst analytic err %.4f dB | min centre dB per band count:%s\n",
                         fs, slopeName (slope), worstSum, worstAnalytic, centreLine.c_str());
        }
    }
}

//==============================================================================
struct SweepResult { std::array<float, Crossover::kMaxBands> maxJump {}; float sumJump = 0; float sumErr = 0; bool finite = true; };

SweepResult runSweep (Crossover::Slope slope, int mode /*0 static lo, 1 static hi, 2 sweep, 3 jumps*/,
                      const juce::AudioBuffer<float>& input, double fs, int nb)
{
    const int block = 64, chans = input.getNumChannels(), total = input.getNumSamples();
    Crossover xo;
    xo.setNumBands (nb);
    xo.setSlope (slope);
    xo.setCrossoverFrequency (0, 120.0f);
    xo.setCrossoverFrequency (1, mode == 1 ? 6000.0f : 300.0f);
    xo.setCrossoverFrequency (2, 9000.0f);
    xo.prepare (fs, block, chans);

    std::vector<juce::AudioBuffer<float>> bands (Crossover::kMaxBands);
    for (auto& b : bands)
        b.setSize (chans, block);

    SweepResult r;
    std::array<std::array<float, 2>, Crossover::kMaxBands> prev {};
    std::array<float, 2> prevSum {};
    juce::AudioBuffer<float> blk (chans, block);
    const int skip = (int) (0.05 * fs); // ignore start-up

    for (int start = 0; start + block <= total; start += block)
    {
        const double t = start / fs;
        if (mode == 2) // fast log sweep 300 Hz <-> 6 kHz, 8 Hz triangle
        {
            const double ph = std::fmod (t * 8.0, 1.0);
            const double tri = ph < 0.5 ? ph * 2.0 : 2.0 - ph * 2.0;
            xo.setCrossoverFrequency (1, (float) (300.0 * std::pow (20.0, tri)));
        }
        else if (mode == 3) // instantaneous target jumps every 50 ms
        {
            xo.setCrossoverFrequency (1, ((int) (t / 0.05) % 2) == 0 ? 300.0f : 6000.0f);
        }

        for (int ch = 0; ch < chans; ++ch)
            blk.copyFrom (ch, 0, input, ch, start, block);
        xo.process (blk, bands.data(), block);

        for (int ch = 0; ch < chans; ++ch)
        {
            for (int i = 0; i < block; ++i)
            {
                float s = 0.0f;
                for (int b = 0; b < nb; ++b)
                {
                    const float v = bands[(size_t) b].getSample (ch, i);
                    r.finite = r.finite && std::isfinite (v);
                    if (start + i > skip)
                        r.maxJump[(size_t) b] = std::max (r.maxJump[(size_t) b], std::abs (v - prev[(size_t) b][(size_t) ch]));
                    prev[(size_t) b][(size_t) ch] = v;
                    s += v;
                }
                if (start + i > skip)
                    r.sumJump = std::max (r.sumJump, std::abs (s - prevSum[(size_t) ch]));
                prevSum[(size_t) ch] = s;
            }
        }
    }
    return r;
}

void testCrossoverSweep()
{
    std::printf ("\n[Crossover] fast crossover sweep with noise (max sample-to-sample jump vs static)\n");
    const double fs = 48000.0;
    const int total = (int) (fs * 1.0);
    juce::AudioBuffer<float> noise (2, total);
    juce::Random rng (1234);
    for (int ch = 0; ch < 2; ++ch)
    {
        float lp = 0.0f;
        for (int i = 0; i < total; ++i)
        {
            // gently low-passed noise (one-pole @ ~1 kHz) so discontinuities stand out
            lp += 0.12f * ((rng.nextFloat() * 2.0f - 1.0f) - lp);
            noise.setSample (ch, i, 0.5f * lp);
        }
    }
    float inJump = 0.0f;
    for (int i = 1; i < total; ++i)
        inJump = std::max (inJump, std::abs (noise.getSample (0, i) - noise.getSample (0, i - 1)));

    const int nb = 4;
    for (auto slope : { Crossover::Slope::db12, Crossover::Slope::db24, Crossover::Slope::db48 })
    {
        const auto sLo = runSweep (slope, 0, noise, fs, nb);
        const auto sHi = runSweep (slope, 1, noise, fs, nb);
        for (int mode : { 2, 3 })
        {
            const auto sw = runSweep (slope, mode, noise, fs, nb);
            check (sw.finite, fmt ("sweep finite %s mode %d", slopeName (slope), mode));
            std::string line;
            float worstRatio = 0.0f;
            for (int b = 0; b < nb; ++b)
            {
                const float ref = std::max (sLo.maxJump[(size_t) b], sHi.maxJump[(size_t) b]);
                const float ratio = sw.maxJump[(size_t) b] / std::max (ref, 1.0e-9f);
                worstRatio = std::max (worstRatio, ratio);
                line += fmt (" b%d %.3f/%.3f", b, sw.maxJump[(size_t) b], ref);
                check (ratio <= 1.5f, fmt ("sweep jump %s mode %d band %d ratio %.3f", slopeName (slope), mode, b, ratio));
            }
            const float sumRatio = sw.sumJump / std::max (sLo.sumJump, sHi.sumJump);
            check (sumRatio <= 1.25f, fmt ("sweep sum jump %s mode %d ratio %.3f", slopeName (slope), mode, sumRatio));
            std::printf ("  %s %-6s worst band ratio %.3f, sum ratio %.3f (input jump %.3f) |%s\n",
                         slopeName (slope), mode == 2 ? "sweep" : "jumps", worstRatio, sumRatio, inJump, line.c_str());
        }
    }

    // Band-count / slope changes mid-stream must stay finite and bounded.
    {
        Crossover xo;
        xo.prepare (fs, 256, 2);
        std::vector<juce::AudioBuffer<float>> bands (Crossover::kMaxBands);
        for (auto& b : bands)
            b.setSize (2, 256);
        juce::AudioBuffer<float> blk (2, 256);
        bool ok = true;
        float peak = 0.0f;
        for (int start = 0, iter = 0; start + 256 <= total; start += 256, ++iter)
        {
            xo.setNumBands (1 + (iter * 3) % 8);
            xo.setSlope ((Crossover::Slope) ((iter / 5) % 3));
            for (int ch = 0; ch < 2; ++ch)
                blk.copyFrom (ch, 0, noise, ch, start, 256);
            xo.process (blk, bands.data(), 256);
            for (int b = 0; b < xo.getNumBands(); ++b)
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 256; ++i)
                    {
                        const float v = bands[(size_t) b].getSample (ch, i);
                        ok = ok && std::isfinite (v);
                        peak = std::max (peak, std::abs (v));
                    }
        }
        check (ok && peak < 4.0f, fmt ("band-count/slope switching finite & bounded (peak %.3f)", peak));
        std::printf ("  band-count/slope switching: finite=%d peak=%.3f\n", (int) ok, peak);
    }
}

//==============================================================================
double measureCompressorGainDb (UpDownCompressor::Params p, float amplitude, double fs, float freq = 1000.0f)
{
    UpDownCompressor comp;
    comp.setParams (p);
    comp.prepare (fs, 512, 2);
    const int total = (int) (fs * 1.0), block = 512;
    juce::AudioBuffer<float> buf (2, block);
    double sumIn = 0.0, sumOut = 0.0;
    const int measureFrom = total - (int) (0.25 * fs);
    for (int start = 0; start < total; start += block)
    {
        for (int i = 0; i < block; ++i)
        {
            const float x = amplitude * (float) std::sin (kTwoPi * freq * (start + i) / fs);
            buf.setSample (0, i, x);
            buf.setSample (1, i, x);
        }
        juce::AudioBuffer<float> copy (buf);
        comp.process (buf, block);
        if (start >= measureFrom)
            for (int i = 0; i < block; ++i)
            {
                sumIn += (double) copy.getSample (0, i) * copy.getSample (0, i);
                sumOut += (double) buf.getSample (0, i) * buf.getSample (0, i);
            }
    }
    return 10.0 * std::log10 (sumOut / sumIn);
}

void testCompressor()
{
    std::printf ("\n[UpDownCompressor] static curve vs measured steady-state gain\n");
    const double fs = 48000.0;

    UpDownCompressor::Params p;
    p.downThresholdDb = -20.0f; p.downRatio = 4.0f;
    p.upThresholdDb = -40.0f;   p.upRatio = 3.0f;
    p.kneeDb = 6.0f; p.maxUpwardGainDb = 24.0f;
    p.attackMs = 5.0f; p.releaseMs = 50.0f;
    p.rmsBlend = 1.0f; p.rmsWindowMs = 10.0f;
    p.depth = 1.0f;

    struct Mode { const char* name; float blend; float attack, release; double tol; double detOffsetDb; };
    const Mode modes[] = { { "RMS ", 1.0f, 5.0f, 50.0f, 0.1, -3.0103 },
                           { "peak", 0.0f, 0.2f, 500.0f, 0.3, 0.0 } };

    for (const auto& m : modes)
    {
        p.rmsBlend = m.blend; p.attackMs = m.attack; p.releaseMs = m.release;
        double worst = 0.0;
        std::string line;
        for (float levelDb = -84.0f; levelDb <= 0.0f; levelDb += 6.0f)
        {
            const float amp = dbToGain (levelDb);
            const double measured = measureCompressorGainDb (p, amp, fs);
            const double expected = UpDownCompressor::computeStaticGainDb ((float) (levelDb + m.detOffsetDb), p);
            worst = std::max (worst, std::abs (measured - expected));
            check (std::abs (measured - expected) <= m.tol,
                   fmt ("comp %s level %.0f dBFS measured %.3f expected %.3f", m.name, levelDb, measured, expected));
            line += fmt (" %.0f:%+.2f/%+.2f", levelDb, measured, expected);
        }
        std::printf ("  %s worst |measured-static| = %.4f dB (tol %.2f)\n    level:meas/static%s\n", m.name, worst, m.tol, line.c_str());
    }

    // Depth mirror
    {
        p.rmsBlend = 1.0f; p.attackMs = 5.0f; p.releaseMs = 50.0f;
        double worst = 0.0, worstStatic = 0.0;
        for (float levelDb = -72.0f; levelDb <= 0.0f; levelDb += 12.0f)
        {
            auto pPos = p, pNeg = p;
            pPos.depth = 1.0f; pNeg.depth = -1.0f;
            const double gPos = measureCompressorGainDb (pPos, dbToGain (levelDb), fs);
            const double gNeg = measureCompressorGainDb (pNeg, dbToGain (levelDb), fs);
            worst = std::max (worst, std::abs (gPos + gNeg));
            for (float x = -100.0f; x <= 10.0f; x += 0.5f)
                worstStatic = std::max (worstStatic, (double) std::abs (UpDownCompressor::computeStaticGainDb (x, pPos)
                                                                        + UpDownCompressor::computeStaticGainDb (x, pNeg)));
        }
        check (worst <= 0.1, fmt ("depth -1 mirrors +1 (measured) worst %.4f dB", worst));
        check (worstStatic <= 1.0e-5, fmt ("depth -1 mirrors +1 (static) worst %.6f dB", worstStatic));
        std::printf ("  depth mirror: measured worst |g(+1)+g(-1)| = %.4f dB, static %.2e dB\n", worst, worstStatic);
    }

    // Upward floor: smooth fade, no gain on silence-level signals, cap honoured.
    {
        UpDownCompressor::Params q;
        q.upThresholdDb = -30.0f; q.upRatio = 100.0f; q.maxUpwardGainDb = 24.0f;
        float prev = UpDownCompressor::computeStaticGainDb (-120.0f, q);
        float maxStep = 0.0f, maxGain = 0.0f;
        for (float x = -120.0f; x <= 0.0f; x += 0.1f)
        {
            const float g = UpDownCompressor::computeStaticGainDb (x, q);
            maxStep = std::max (maxStep, std::abs (g - prev));
            maxGain = std::max (maxGain, g);
            prev = g;
        }
        check (UpDownCompressor::computeStaticGainDb (-85.0f, q) == 0.0f, "no upward gain below floor");
        check (maxGain <= 24.0f + 1e-4f, fmt ("upward cap honoured (max %.3f)", maxGain));
        check (maxStep < 0.6f, fmt ("upward floor fade smooth (max step %.3f dB per 0.1 dB)", maxStep));
        std::printf ("  upward floor/cap: max gain %.2f dB, max step %.3f dB per 0.1 dB input\n", maxGain, maxStep);
    }

    // Meters & automation smoothness
    {
        UpDownCompressor comp;
        comp.prepare (fs, 256, 2);
        juce::AudioBuffer<float> buf (2, 256);
        float maxJump = 0.0f, prev = 0.0f;
        for (int blk = 0; blk < 200; ++blk)
        {
            auto q = p;
            q.downThresholdDb = (blk / 20) % 2 == 1 ? -30.0f : -6.0f; // abrupt automation
            comp.setParams (q);
            for (int i = 0; i < 256; ++i)
            {
                const float x = 0.5f * (float) std::sin (kTwoPi * 100.0 * (blk * 256 + i) / fs);
                buf.setSample (0, i, x); buf.setSample (1, i, x);
            }
            comp.process (buf, 256);
            for (int i = 0; i < 256; ++i)
            {
                const float y = buf.getSample (0, i);
                if (blk > 4) maxJump = std::max (maxJump, std::abs (y - prev));
                prev = y;
            }
        }
        const float sineMaxStep = 0.5f * (float) (kTwoPi * 100.0 / fs);
        check (maxJump < sineMaxStep * 2.0f, fmt ("threshold automation zipper-free (max step %.5f vs sine %.5f)", maxJump, sineMaxStep));
        check (comp.getGainChangeDb() < 0.0f && comp.getDetectorLevelDb() > -20.0f, "meters updated");
        std::printf ("  automation: max step %.5f (sine slope %.5f); meters gain %.2f dB level %.2f dB\n",
                     maxJump, sineMaxStep, comp.getGainChangeDb(), comp.getDetectorLevelDb());
    }
}

//==============================================================================
void benchmark()
{
    std::printf ("\n[Benchmark] (informational)\n");
    const double fs = 768000.0;
    const int block = 512 * 16, chans = 2, total = (int) (fs * 0.25);
    juce::AudioBuffer<float> in (chans, block);
    juce::Random rng (7);
    for (int ch = 0; ch < chans; ++ch)
        for (int i = 0; i < block; ++i)
            in.setSample (ch, i, rng.nextFloat() - 0.5f);
    std::vector<juce::AudioBuffer<float>> bands (Crossover::kMaxBands);
    for (auto& b : bands)
        b.setSize (chans, block);

    for (auto slope : { Crossover::Slope::db24, Crossover::Slope::db48 })
    {
        Crossover xo;
        xo.setNumBands (8);
        xo.setSlope (slope);
        for (int i = 0; i < 7; ++i)
            xo.setCrossoverFrequency (i, 60.0f * std::pow (2.0f, 1.3f * (float) i));
        xo.prepare (fs, block, chans);
        const auto t0 = std::chrono::steady_clock::now();
        for (int done = 0; done < total; done += block)
        {
            xo.setCrossoverFrequency (3, 900.0f + (float) (done % 7));
            xo.process (in, bands.data(), block);
        }
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  Crossover 8 bands %s stereo @768 kHz: %.1f%% of real time (one core)\n", slopeName (slope), 100.0 * secs / 0.25);
    }

    {
        UpDownCompressor comp;
        comp.prepare (fs, block, chans);
        juce::AudioBuffer<float> buf (chans, block);
        const auto t0 = std::chrono::steady_clock::now();
        for (int done = 0; done < total; done += block)
        {
            buf.makeCopyOf (in, true);
            comp.process (buf, block);
        }
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  UpDownCompressor stereo @768 kHz: %.1f%% of real time per band\n", 100.0 * secs / 0.25);
    }
}

//==============================================================================
void testOversampler()
{
    std::printf ("\n[Oversampler] reported latency vs impulse response peak\n");
    Oversampler os;
    const int block = 256, chans = 2;
    os.prepare (48000.0, block, chans);

    for (int idx = 0; idx < Oversampler::kNumFactors; ++idx)
    {
        os.setFactorIndex (idx);
        os.reset();
        const int total = block * 8, impulseAt = 300;
        std::vector<float> out ((size_t) total, 0.0f);
        juce::AudioBuffer<float> buf (chans, block);
        bool finite = true;
        for (int start = 0; start < total; start += block)
        {
            buf.clear();
            if (impulseAt >= start && impulseAt < start + block)
                for (int ch = 0; ch < chans; ++ch)
                    buf.setSample (ch, impulseAt - start, 1.0f);
            juce::dsp::AudioBlock<float> blk (buf);
            auto up = os.processUp (blk);
            check ((int) up.getNumSamples() == block * os.getFactor(), "upsampled block length");
            os.processDown (blk);
            for (int i = 0; i < block; ++i)
            {
                out[(size_t) (start + i)] = buf.getSample (0, i);
                finite = finite && std::isfinite (buf.getSample (1, i));
            }
        }
        int peakIdx = 0;
        for (int i = 0; i < total; ++i)
            if (std::abs (out[(size_t) i]) > std::abs (out[(size_t) peakIdx]))
                peakIdx = i;
        const int measured = peakIdx - impulseAt;
        const int reported = os.getLatencySamples();
        check (finite && measured == reported && reported == os.getLatencySamples (idx),
               fmt ("oversampler %dx latency reported %d measured %d", os.getFactor(), reported, measured));
        std::printf ("  %2dx: reported %3d, measured %3d, peak %.3f\n", os.getFactor(), reported, measured, out[(size_t) peakIdx]);
    }
}

//==============================================================================
void testFiltersAndUtils()
{
    std::printf ("\n[Filters/Utils] sanity checks\n");
    const double fs = 48000.0;

    // Biquad + Svf measured vs analytic on a few designs (sine steady state).
    auto measure = [&] (auto&& processFn, double f)
    {
        double si = 0, so = 0;
        const int total = (int) fs / 2;
        for (int i = 0; i < total; ++i)
        {
            const float x = (float) std::sin (kTwoPi * f * i / fs);
            const float y = processFn (x);
            if (i > total / 2) { si += x * x; so += y * y; }
        }
        return 10.0 * std::log10 (so / si);
    };

    double worstBq = 0, worstSvf = 0;
    const BiquadType bqTypes[] = { BiquadType::lowPass, BiquadType::highPass, BiquadType::peak, BiquadType::lowShelf, BiquadType::highShelf, BiquadType::bandPass };
    const SvfMode svfModes[] = { SvfMode::lowPass, SvfMode::highPass, SvfMode::bell, SvfMode::lowShelf, SvfMode::highShelf, SvfMode::bandPass };
    for (int t = 0; t < 6; ++t)
        for (double f : { 100.0, 1000.0, 7000.0 })
        {
            Biquad bq; bq.prepare (1); bq.setParameters (bqTypes[t], fs, 1000.0, 0.9, 6.0);
            const double mb = measure ([&] (float x) { return bq.processSample (0, x); }, f);
            worstBq = std::max (worstBq, std::abs (mb - toDb (Biquad::getMagnitude (bqTypes[t], fs, 1000.0, 0.9, 6.0, f))));

            Svf sv; sv.prepare (fs, 1); sv.setParameters (svfModes[t], 1000.0, 0.9, 6.0);
            const double ms = measure ([&] (float x) { return sv.processSample (0, x); }, f);
            worstSvf = std::max (worstSvf, std::abs (ms - toDb (Svf::getMagnitude (svfModes[t], fs, 1000.0, 0.9, 6.0, f))));
        }
    check (worstBq < 0.05, fmt ("biquad analytic response (err %.4f dB)", worstBq));
    check (worstSvf < 0.05, fmt ("svf analytic response (err %.4f dB)", worstSvf));

    // Svf bell/shelf gains at their characteristic points
    check (std::abs (toDb (Svf::getMagnitude (SvfMode::bell, fs, 1000.0, 1.0, 6.0, 1000.0)) - 6.0) < 1e-6, "svf bell gain at centre");
    check (std::abs (toDb (Svf::getMagnitude (SvfMode::lowShelf, fs, 1000.0, 0.707, 6.0, 5.0)) - 6.0) < 0.01, "svf low shelf gain");

    // Tilt: 0 dB at pivot, +-9 dB at the extremes.
    const double atPivot = toDb (std::abs (TiltFilter::getResponse (fs, 1000.0, 1.0f, 9.0f, 1000.0)));
    const double lowEnd = toDb (std::abs (TiltFilter::getResponse (fs, 1000.0, 1.0f, 9.0f, 5.0)));
    const double highEnd = toDb (std::abs (TiltFilter::getResponse (fs, 1000.0, 1.0f, 9.0f, 23900.0)));
    check (std::abs (atPivot) < 1e-6 && std::abs (lowEnd + 9.0) < 0.05 && highEnd > 8.0,
           fmt ("tilt pivot %.4f low %.3f high %.3f dB", atPivot, lowEnd, highEnd));

    // Tilt measured + modulation zipper check
    {
        TiltFilter tilt; tilt.prepare (fs, 1); tilt.setTiltImmediate (-1.0f);
        juce::AudioBuffer<float> b (1, 64);
        float maxJump = 0, prev = 0;
        for (int blk = 0; blk < 750; ++blk)
        {
            tilt.setTilt ((blk / 50) % 2 == 0 ? -1.0f : 1.0f);
            for (int i = 0; i < 64; ++i)
                b.setSample (0, i, 0.5f * (float) std::sin (kTwoPi * 200.0 * (blk * 64 + i) / fs));
            tilt.process (b, 64);
            for (int i = 0; i < 64; ++i)
            {
                maxJump = std::max (maxJump, std::abs (b.getSample (0, i) - prev));
                prev = b.getSample (0, i);
            }
        }
        const float sineStep = 0.5f * (float) (kTwoPi * 200.0 / fs) * dbToGain (9.0f);
        check (maxJump <= sineStep * 1.2f, fmt ("tilt modulation zipper-free (max step %.5f vs %.5f)", maxJump, sineStep));
    }

    // DelayLine
    {
        DelayLine d; d.prepare (2, 1000); d.setDelay (37);
        juce::AudioBuffer<float> b (2, 128);
        int found = -1;
        for (int blk = 0; blk < 2; ++blk)
        {
            b.clear();
            if (blk == 0) { b.setSample (0, 5, 1.0f); b.setSample (1, 5, 1.0f); }
            d.process (b, 128);
            for (int i = 0; i < 128; ++i)
                if (b.getSample (0, i) == 1.0f && b.getSample (1, i) == 1.0f) found = blk * 128 + i;
        }
        check (found == 42, fmt ("delay line (found impulse at %d, expected 42)", found));
    }

    // Utils
    {
        juce::AudioBuffer<float> b (2, 16);
        b.clear();
        b.setSample (1, 3, std::numeric_limits<float>::quiet_NaN());
        b.setSample (0, 7, std::numeric_limits<float>::infinity());
        const bool wasFinite = isFiniteBuffer (b, 16);
        check (! wasFinite && isFiniteBuffer (static_cast<const juce::AudioBuffer<float>&> (b), 16), "isFiniteBuffer sanitises");

        double worst = 0;
        for (float db = -120.0f; db <= 24.0f; db += 0.37f)
        {
            worst = std::max (worst, (double) std::abs (fastGainToDb (fastDbToGain (db)) - db));
            worst = std::max (worst, (double) std::abs (fastDbToGain (db) / dbToGain (db) - 1.0f) * 8.7);
        }
        check (worst < 1e-3, fmt ("fast dB conversions (err %.2e dB)", worst));

        const auto [l, r] = equalPowerPan (0.0f);
        check (std::abs (l - r) < 1e-6f && std::abs (l * l + r * r - 1.0f) < 1e-6f, "equal power pan");

        float m, s, l2, r2;
        encodeMidSide (0.3f, -0.7f, m, s);
        decodeMidSide (m, s, l2, r2);
        check (std::abs (l2 - 0.3f) < 1e-7f && std::abs (r2 + 0.7f) < 1e-7f, "mid/side round trip");

        LinearSmoother sm; sm.prepare (1000.0, 10.0); sm.setCurrentAndTarget (0.0f); sm.setTarget (1.0f);
        float v = 0;
        for (int i = 0; i < 10; ++i) v = sm.getNext();
        check (v == 1.0f && ! sm.isSmoothing(), "linear smoother reaches target");

        EnvelopeFollower ef; ef.prepare (fs, 1); ef.setAttackMs (1.0f); ef.setReleaseMs (50.0f); ef.setRmsBlend (1.0f); ef.setRmsWindowMs (20.0f);
        float e = 0;
        for (int i = 0; i < (int) fs; ++i)
            e = ef.processSample (0, 0.5f * (float) std::sin (kTwoPi * 1000.0 * i / fs));
        check (std::abs (gainToDb (e) - gainToDb (0.5f / std::sqrt (2.0f))) < 0.2f, fmt ("envelope RMS (%.3f dB)", gainToDb (e)));
    }

    std::printf ("  biquad err %.4f dB, svf err %.4f dB, tilt pivot %.2e / low %.3f / high %.3f dB\n",
                 worstBq, worstSvf, atPivot, lowEnd, highEnd);
}

//==============================================================================

/** Cut filters must be neat: no wiggles beyond the one bump their Q asks for, the corner exactly where it is set,
    an accurate pass band, stable, and no jumps while the cutoff is dragged all the way to 30 kHz (raising a
    non-resonant cut's cutoff may only ever raise the curve). Regression: high cuts near / past Nyquist bulged,
    rippled and jumped. */
void testCutsNeat (st::dsp::eq::CutStyle style)
{
    using namespace st::dsp::eq;
    const bool analogStyle = style == CutStyle::analog;
    std::printf ("Cut filters (%s): neat at any cutoff (to 30 kHz)\n", analogStyle ? "analog" : "bilinear");
    int wiggly = 0, offCorner = 0, passBand = 0, unstable = 0, jumps = 0, cases = 0;
    double worstPass = 0.0, worstCorner = 0.0;
    std::string cornerWhere, passWhere;
    std::string firstBad;
    double worstBand = 0.0, worstTop = 0.0;
    std::string bandWhere;
    auto extrema = [] (const std::vector<double>& v)
    {
        int n = 0, lastSign = 0;
        for (size_t i = 1; i < v.size(); ++i)
        {
            const double d = v[i] - v[i - 1];
            if (std::abs (d) < 1.0e-7) continue;
            const int sign = d > 0 ? 1 : -1;
            if (lastSign != 0 && sign != lastSign) ++n;
            lastSign = sign;
        }
        return n;
    };
    for (auto shape : { EqShape::highCut, EqShape::lowCut })
        for (double fs : { 44100.0, 48000.0, 96000.0 })
            for (int order : { 1, 2, 3, 4, 6, 8, 12, 16, 20 })
                for (double q : { 0.3, 0.7071, 1.0, 2.0 })
                {
                    std::vector<double> prev;
                    for (double f = 20.0; f <= 30000.0; f *= 1.02)
                    {
                        ++cases;
                        EqBandSpec spec { shape, f, 0.0, q, order };
                        const auto a = designAnalog (spec);
                        const auto d = designDigital (a, fs, style);
                        for (int i = 0; i < d.numSections; ++i)
                        {
                            const auto& c = d.sections[(size_t) i];
                            if (! (std::abs (c.a2) < 1.0 && std::abs (c.a1) < 1.0 + c.a2 + 1.0e-9 && std::isfinite (c.b0 + c.b1 + c.b2))) ++unstable;
                        }
                        std::vector<double> dig, ana;
                        for (int k = 0; k < 400; ++k)
                        {
                            const double hz = 20.0 * std::pow (0.98 * 0.5 * fs / 20.0, k / 399.0);
                            dig.push_back (toDb (std::abs (d.response (hz, fs))));
                            ana.push_back (toDb (a.magnitude (hz)));
                        }
                        // wiggles: compare where the curve is visible (above -30 dB)
                        std::vector<double> dv, av;
                        for (size_t k = 0; k < dig.size(); ++k) if (ana[k] > -30.0 || dig[k] > -30.0) { dv.push_back (dig[k]); av.push_back (ana[k]); }
                        // allowed: the analog curve's own extrema, and the Q bump (it can sit near Nyquist when the
                        // corner is past it)
                        if (extrema (dv) > std::max (extrema (av), q > 0.7072 ? 1 : 0)) { ++wiggly; if (firstBad.empty()) firstBad = fmt ("wiggle: order %d q %g f %g fs %g", order, q, f, fs); }
                        // the corner exactly where it is set (while it is below 0.4 fs)
                        if (f < 0.4 * fs)
                        {
                            const double e = std::abs (toDb (std::abs (d.response (f, fs))) - toDb (a.magnitude (f)));
                            if (e > worstCorner) { worstCorner = e; cornerWhere = fmt ("order %d q %g f %g fs %g", order, q, f, fs); }
                            if (e > 0.02) ++offCorner;
                        }
                        // pass band (an octave inside the corner) accurate
                        const double pb = shape == EqShape::highCut ? f * 0.5 : f * 2.0;
                        // (resonant cuts near Nyquist have their skirt tightened by the warp; corners past 0.4 fs are eased)
                        if (pb > 20.0 && pb < 0.4 * fs && q >= 0.5 && q <= 1.0 && f < 0.4 * fs)
                        {
                            const double e = std::abs (toDb (std::abs (d.response (pb, fs))) - toDb (a.magnitude (pb)));
                            if (e > worstPass) { worstPass = e; passWhere = fmt ("order %d q %g f %g fs %g", order, q, f, fs); }
                            if (e > 0.8) ++passBand;
                        }
                        // sweeping: a non-resonant cut moved up only lets more through, everywhere (no jumps back)
                        if (q <= 0.7071 && ! prev.empty())
                            for (size_t k = 0; k < dig.size(); ++k)
                            {
                                const bool up = shape == EqShape::highCut;
                                const double change = dig[k] - prev[k];
                                if (dig[k] > -60.0 && (up ? change < -1.0e-3 : change > 1.0e-3)) { ++jumps; if (firstBad.empty()) firstBad = fmt ("jump: order %d f %g fs %g at %g dB", order, f, fs, change); break; }
                            }
                        // analog style: the analog curve all the way to 20 kHz (down to -24 dB), and exact there
                        // (the skirt of a low cut far up can't be held by a filter of its order: those up to 5 kHz)
                        if (analogStyle)
                        {
                            for (size_t k = 0; k < dig.size() && (shape == EqShape::highCut || f <= 5000.0); ++k)
                                if (20.0 * std::pow (0.98 * 0.5 * fs / 20.0, (double) k / 399.0) <= 20000.0 && ana[k] > -24.0)
                                    if (const double e = std::abs (dig[k] - ana[k]) / (order <= 2 ? 1.0 : order <= 4 ? 1.3 : 2.4); e > worstBand)
                                        { worstBand = e; bandWhere = fmt ("order %d q %g f %g fs %g", order, q, f, fs); }
                            if (f < 20000.0 && a.magnitude (20000.0) > 1.0e-5)
                                worstTop = std::max (worstTop, std::abs (toDb (std::abs (d.response (20000.0, fs))) - toDb (a.magnitude (20000.0))));
                        }
                        prev = dig;
                    }
                }
    std::printf ("  %d cut designs: wiggles %d, off-corner %d (worst %.3f dB: %s), pass band > 0.8 dB %d (worst %.2f dB: %s), unstable %d, sweep jumps %d %s\n",
                 cases, wiggly, offCorner, worstCorner, cornerWhere.c_str(), passBand, worstPass, passWhere.c_str(), unstable, jumps, firstBad.c_str());
    check (wiggly == 0, "cuts never wiggle (only the bump their Q asks for)");
    check (offCorner == 0, fmt ("cut corner exactly where it is set (worst %.3f dB)", worstCorner));
    check (passBand == 0, fmt ("cut pass band follows the analog curve (worst %.2f dB)", worstPass));
    check (unstable == 0, "cut sections stable");
    check (jumps == 0, "dragging a cut's cutoff up to 30 kHz never jumps");
    if (analogStyle)
    {
        std::printf ("  against the analog curve up to 20 kHz: %.2f of what is allowed (%s), at 20 kHz %.4f dB\n", worstBand, bandWhere.c_str(), worstTop);
        check (worstBand < 1.75, fmt ("analog cuts follow the analog curve up to 20 kHz (%.2f)", worstBand));
        check (worstTop < 0.02, fmt ("analog cuts are exact at 20 kHz (%.4f dB)", worstTop));
        // the example from st-eq issue 5: high cut at 16 kHz, 48 kHz, level at 20 kHz
        for (const auto& [order, want] : { std::pair { 2, -5.37 }, std::pair { 4, -8.43 } })
            check (std::abs (toDb (std::abs (designDigital (EqBandSpec { EqShape::highCut, 16000.0, 0.0, 0.70710678, order }, 48000.0, style).response (20000.0, 48000.0))) - want) < 0.02,
                   fmt ("high cut 16 kHz, order %d: the analog level at 20 kHz", order));
    }
}

void testEqDesign()
{
    std::printf ("EqDesign (analog-matched EQ bands)\n");
    using namespace st::dsp::eq;
    const EqShape shapes[] = { EqShape::bell, EqShape::lowShelf, EqShape::lowCut, EqShape::highShelf, EqShape::highCut,
                               EqShape::notch, EqShape::bandPass, EqShape::tiltShelf, EqShape::flatTilt, EqShape::allPass };
    const char* names[] = { "bell", "lowShelf", "lowCut", "highShelf", "highCut", "notch", "bandPass", "tiltShelf", "flatTilt", "allPass" };

    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        for (int si = 0; si < 10; ++si)
        {
            double worst = 0.0, worstF = 0, worstG = 0, worstQ = 0, worstHz = 0; int worstO = 0;
            bool stable = true, finite = true;
            for (double f : { 25.0, 120.0, 1000.0, 5000.0, 12000.0, 16000.0, 19000.0 })
                for (double g : { -18.0, -6.0, 6.0, 18.0 })
                    for (double q : { 0.3, 1.0, 4.0 })
                        for (int order : { 1, 2, 4, 8, 16 })
                        {
                            const bool practical = f < 0.25 * fs && order <= 8;
                            if (! practical) continue;
                            EqBandSpec spec { shapes[si], f, g, q, order };
                            const auto a = designAnalog (spec);
                            const auto d = designDigital (a, fs);
                            for (int i = 0; i < d.numSections; ++i)
                            {
                                const auto& c = d.sections[(size_t) i];
                                stable &= std::abs (c.a2) < 1.0 && std::abs (c.a1) < 1.0 + c.a2 + 1.0e-9;
                                finite &= std::isfinite (c.b0) && std::isfinite (c.b1) && std::isfinite (c.b2);
                            }
                            // compare where the analog response is above -40 dB (stop bands are irrelevant for matching)
                            for (int k = 0; k < 160; ++k)
                            {
                                const double hz = 20.0 * std::pow (std::min (20000.0, 0.45 * fs) / 20.0, k / 159.0);
                                const double ma = toDb (a.magnitude (hz)), md = toDb (std::abs (d.response (hz, fs)));
                                if (ma < -24.0) continue;
                                // cuts (bilinear): compared in the pass band and the knee; falling faster in the stop band
                                // near Nyquist is the intended digital cut
                                if ((shapes[si] == EqShape::highCut || shapes[si] == EqShape::lowCut) && ma < -6.0) continue;
                                // notches: skip the immediate null
                                if (shapes[si] == EqShape::notch && std::abs (std::log2 (hz / f)) < 0.25) continue;
                                if (std::abs (ma - md) > worst) { worst = std::abs (ma - md); worstF = f; worstG = g; worstQ = q; worstO = order; worstHz = hz; }
                            }
                        }
            check (stable, fmt ("%s stable @%g", names[si], fs));
            check (finite, fmt ("%s finite @%g", names[si], fs));
            const double tol = (shapes[si] == EqShape::highCut || shapes[si] == EqShape::lowCut) ? 3.5   // bilinear: a high-Q resonance's width is warped a little
                             : (shapes[si] == EqShape::bandPass || shapes[si] == EqShape::notch) ? 4.5
                             : (shapes[si] == EqShape::bell || shapes[si] == EqShape::flatTilt) ? 1.0 : 2.0;
            check (worst < tol, fmt ("%s matches analog within %.1f dB @%g (worst %.3f dB)", names[si], tol, fs, worst));
            if (fs == 48000.0 || worst > tol) std::printf ("  %-10s practical range (f < 0.25 fs, <= 48 dB/oct): worst |analog - digital| to 20 kHz: %.3f dB (f %g g %g q %g order %d at %g Hz, fs %g)\n", names[si], worst, worstF, worstG, worstQ, worstO, worstHz, fs);
        }
    }

    // Bell near Nyquist: the matched design keeps its shape where the RBJ/bilinear bell is badly cramped.
    {
        const double fs = 44100.0;
        EqBandSpec spec { EqShape::bell, 16000.0, 12.0, 0.7, 2 };
        const auto a = designAnalog (spec);
        const auto d = designDigital (a, fs);
        const auto rbj = BiquadCoeffs::design (BiquadType::peak, fs, 16000.0, 0.7, 12.0);
        const double hz = 20000.0;
        const double errMatched = std::abs (toDb (a.magnitude (hz)) - toDb (std::abs (d.response (hz, fs))));
        const double errRbj = std::abs (toDb (a.magnitude (hz)) - toDb (rbj.magnitude (hz, fs)));
        std::printf ("  bell 16k/+12/Q0.7 @20k: matched err %.2f dB, RBJ err %.2f dB\n", errMatched, errRbj);
        check (errMatched < 1.0 && errRbj > 3.0, "matched bell avoids cramping");
    }

    // Processing: EqCascade gain at the bell centre equals the design, glide stays finite
    {
        const double fs = 48000.0;
        EqCascade cascade;
        auto d = designDigital (EqBandSpec { EqShape::bell, 1000.0, 9.0, 1.0, 2 }, fs);
        cascade.setDesign (d, false);
        std::vector<float> x (48000);
        for (size_t i = 0; i < x.size(); ++i) x[i] = (float) std::sin (kTwoPi * 1000.0 * (double) i / fs);
        bool ok = true;
        for (int start = 0; start < 48000; start += 64)
        {
            if (start == 24000) cascade.setDesign (designDigital (EqBandSpec { EqShape::bell, 1000.0, -9.0, 1.0, 2 }, fs), true);
            cascade.process (0, x.data() + start, 64);
            cascade.advance();
        }
        double peakA = 0.0, peakB = 0.0;
        for (int i = 20000; i < 24000; ++i) peakA = std::max (peakA, (double) std::abs (x[(size_t) i]));
        for (int i = 44000; i < 48000; ++i) peakB = std::max (peakB, (double) std::abs (x[(size_t) i]));
        for (auto v : x) ok &= std::isfinite (v);
        check (ok, "EqCascade finite");
        check (std::abs (toDb (peakA) - 9.0) < 0.1 && std::abs (toDb (peakB) + 9.0) < 0.1,
               fmt ("EqCascade bell gain (%.2f / %.2f dB)", toDb (peakA), toDb (peakB)));
    }
}

/** Every band design is stable: each section's poles lie strictly inside the unit circle, for every shape, slope, Q,
    gain, frequency (10 Hz .. 30 kHz) and sample rate (cuts in both styles), and no pole close to the circle rings as a
    resonance the analog band doesn't have. Regression: a steep, very resonant shelf far below the sample rate (low shelf
    20 Hz, 48 dB/oct, Q 30, -24 dB at 48 kHz) had a pole at radius 1.0034 and its output blew up; very wide cut bells
    and shelves or bells near / past Nyquist had poles on the circle or needle-sharp ones (13702 of these designs were
    unstable). */
void testEqStability()
{
    std::printf ("EqDesign: every design is stable\n");
    using namespace st::dsp::eq;
    const EqShape shapes[] = { EqShape::bell, EqShape::lowShelf, EqShape::lowCut, EqShape::highShelf, EqShape::highCut,
                               EqShape::notch, EqShape::bandPass, EqShape::tiltShelf, EqShape::flatTilt, EqShape::allPass };
    const char* names[] = { "bell", "lowShelf", "lowCut", "highShelf", "highCut", "notch", "bandPass", "tiltShelf", "flatTilt", "allPass" };

    auto poleRadius = [] (const BiquadCoeffs& c)
    {
        const auto root = std::sqrt (std::complex<double> (c.a1 * c.a1 - 4.0 * c.a2));
        return std::max (std::abs (0.5 * (-c.a1 + root)), std::abs (0.5 * (-c.a1 - root)));
    };
    // the stability triangle, on the coefficients as they run (exact where the root formula loses digits)
    auto stable = [] (const BiquadCoeffs& c)
    {
        return std::isfinite (c.b0 + c.b1 + c.b2 + c.a1 + c.a2) && c.a2 < 1.0 && std::abs (c.a1) < 1.0 + c.a2;
    };
    // where a section's poles ring: the angle of its largest pole, in Hz
    auto poleHz = [] (const BiquadCoeffs& c, double fs)
    {
        const double disc = c.a1 * c.a1 - 4.0 * c.a2;
        if (disc < 0.0) return std::atan2 (std::sqrt (-disc), -c.a1) * fs / kTwoPi;
        return -c.a1 >= 0.0 ? 0.0 : 0.5 * fs;
    };

    const auto t0 = std::chrono::steady_clock::now();
    long designs = 0;
    int unstable = 0, spurious = 0;
    double largest = 0.0, loudest = 0.0;
    std::string where, firstBad, loudestWhere;
    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (int si = 0; si < 10; ++si)
        {
            const auto shape = shapes[si];
            const bool cut = shape == EqShape::lowCut || shape == EqShape::highCut;
            for (auto style : { CutStyle::bilinear, CutStyle::matched, CutStyle::analog })
            {
                if (style != CutStyle::bilinear && ! cut) continue;
                for (int order = 1; order <= kMaxOrder; ++order)
                {
                    if (order > 1 && ! hasSlope (shape)) break;
                    for (double q : { 0.7071, 0.025, 0.1, 0.4, 2.0, 5.0, 12.0, 30.0, 40.0 })
                    {
                        for (double g : { -60.0, -24.0, -12.0, -3.0, 3.0, 12.0, 24.0, 60.0 })
                        {
                            for (int fi = 0; fi < 25; ++fi)
                            {
                                const double f = 10.0 * std::pow (3000.0, fi / 24.0);   // 10 Hz .. 30 kHz
                                const auto a = designAnalog (EqBandSpec { shape, f, hasGain (shape) ? g : 0.0, q, order });
                                const auto d = designDigital (a, fs, style);
                                const auto at = [&] (double hz) { return fmt ("%s %g Hz, order %d, Q %g, %g dB, fs %g", names[si], f, order, q, g, fs) + (hz >= 0.0 ? fmt (", at %.1f Hz", hz) : std::string()); };
                                ++designs;
                                // the loudest the analog band gets: a grid up to Nyquist, and each section's own frequency
                                double analogMax = a.magnitude (f);
                                for (int k = 0; k < 24; ++k) analogMax = std::max (analogMax, a.magnitude (10.0 * std::pow (0.05 * fs, k / 23.0)));
                                for (int i = 0; i < a.numSections; ++i)
                                {
                                    const auto& as = a.sections[(size_t) i];
                                    analogMax = std::max (analogMax, a.magnitude ((as.firstOrder ? as.d0 : std::sqrt (as.d0)) / kTwoPi));
                                }
                                for (int i = 0; i < d.numSections; ++i)
                                {
                                    const auto& c = d.sections[(size_t) i];
                                    const double r = poleRadius (c);
                                    if (r > largest) { largest = r; where = at (-1.0); }
                                    if (! stable (c) || ! (r < 1.0))
                                    {
                                        if (unstable++ == 0) firstBad = at (-1.0) + fmt (": section %d radius %.7f", i, r);
                                        break;
                                    }
                                    // no needle-sharp resonance the analog band doesn't have: where a pole that close to the
                                    // circle rings, the band is no louder than the analog band ever gets (+12 dB). (Broader
                                    // errors near Nyquist are the matching tests' business.)
                                    if (r > 0.999 && ! (cut && style != CutStyle::matched))   // (bilinear and analog cuts: testCutsNeat)
                                    {
                                        const double hz = poleHz (c, fs);
                                        const double over = std::abs (d.response (hz, fs)) / std::max (1.0e-12, std::max (analogMax, a.magnitude (hz)));
                                        if (over > loudest) { loudest = over; loudestWhere = at (hz); }
                                        if (over > 4.0) ++spurious;
                                    }
                                }
                            }
                            if (! hasGain (shape)) break;
                        }
                        if (! hasQ (shape)) break;
                    }
                }
            }
        }
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("  %ld designs (%.1f s): largest pole radius %.9f (%s), unstable %d%s%s\n", designs, secs, largest, where.c_str(),
                 unstable, unstable > 0 ? ", first: " : "", firstBad.c_str());
    std::printf ("  loudest needle-sharp pole (radius > 0.999) against the analog band: %+.2f dB (%s), over +12 dB: %d\n", toDb (loudest), loudestWhere.c_str(), spurious);
    check (unstable == 0, fmt ("every design stable (%d unstable, first: %s)", unstable, firstBad.c_str()));
    check (largest < 1.0, fmt ("largest pole radius below 1 (%.9f)", largest));
    check (spurious == 0, fmt ("no needle-sharp pole rings louder than the analog band (%d sections, worst %+.1f dB: %s)", spurious, toDb (loudest), loudestWhere.c_str()));

    // The reported case, as audio: stable, finite, and still the analog curve (the fix must not flatten the resonance).
    {
        const double fs = 48000.0;
        const EqBandSpec spec { EqShape::lowShelf, 20.0, -24.0, 30.0, 8 };
        const auto a = designAnalog (spec);
        const auto d = designDigital (a, fs);
        double r = 0.0, worst = 0.0;
        for (int i = 0; i < d.numSections; ++i) r = std::max (r, poleRadius (d.sections[(size_t) i]));
        for (int k = 0; k < 200; ++k)
        {
            const double hz = 10.0 * std::pow (2000.0, k / 199.0);
            worst = std::max (worst, std::abs (toDb (a.magnitude (hz)) - toDb (std::abs (d.response (hz, fs)))));
        }
        EqCascade cascade;
        cascade.setDesign (d, false);
        std::vector<float> x ((size_t) (4.0 * fs), 0.0f);
        x[0] = 1.0f;
        for (size_t start = 0; start < x.size(); start += 512)
        {
            cascade.process (0, x.data() + start, (int) std::min<size_t> (512, x.size() - start));
            cascade.advance();
        }
        bool finite = true;
        double peak = 0.0, tail = 0.0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            finite &= std::isfinite (x[i]);
            peak = std::max (peak, (double) std::abs (x[i]));
            if (i >= x.size() - (size_t) fs) tail = std::max (tail, (double) std::abs (x[i]));
        }
        std::printf ("  low shelf 20 Hz, 48 dB/oct, Q 30, -24 dB @48k: pole radius %.9f, |analog - digital| %.3f dB to 20 kHz, impulse peak %.3g, last second %.3g\n",
                     r, worst, peak, tail);
        check (r < 1.0 && finite && peak < 10.0 && tail < 1.0e-3, "steep resonant low shelf at 20 Hz is stable as audio");
        check (worst < 0.5, fmt ("steep resonant low shelf at 20 Hz follows the analog curve (worst %.3f dB)", worst));
    }

    // Sections the inverted design can't make (its fit put a pole on the unit circle) are made the right way up, and
    // still keep DC: a cut bell as wide as it goes (pole at z = 1 before) and a resonant high shelf past Nyquist.
    for (const auto& [spec, fs] : { std::pair { EqBandSpec { EqShape::bell, 10.0, -60.0, 0.1, 2 }, 44100.0 },
                                    std::pair { EqBandSpec { EqShape::highShelf, 30000.0, 12.0, 40.0, 2 }, 44100.0 } })
    {
        const auto a = designAnalog (spec);
        const auto d = designDigital (a, fs);
        bool ok = true;
        for (int i = 0; i < d.numSections; ++i) ok &= stable (d.sections[(size_t) i]);
        const double dc = std::abs (toDb (std::abs (d.response (0.0, fs))) - toDb (a.magnitude (0.0)));
        double worst = 0.0;
        for (int k = 0; k < 100; ++k)
        {
            const double hz = 10.0 * std::pow (std::min (20000.0, 0.45 * fs) / 10.0, k / 99.0);
            worst = std::max (worst, std::abs (toDb (a.magnitude (hz)) - toDb (std::abs (d.response (hz, fs)))));
        }
        std::printf ("  %s %g Hz, Q %g, %+g dB @%g: DC off by %.3f dB, worst %.2f dB to 20 kHz\n", spec.shape == EqShape::bell ? "bell" : "high shelf",
                     spec.freq, spec.q, spec.gainDb, fs, dc, worst);
        check (ok && dc < 0.5, fmt ("%s at %g Hz, Q %g: stable and keeps DC (off by %.3f dB)", spec.shape == EqShape::bell ? "wide cut bell" : "resonant high shelf",
                                    spec.freq, spec.q, dc));
        if (spec.shape == EqShape::bell) check (worst < 0.5, fmt ("wide cut bell at 10 Hz follows the analog curve (worst %.3f dB)", worst));
    }
}

/** Bands near and past Nyquist follow the analog curve. Sections the standard matched design can only do roughly (a
    resonance at or past 0.95 Nyquist, resonant zeros past 0.9 Nyquist, a numerator fit that clamps a zero onto the unit
    circle, a level at DC that is off) get the best of a few other designs; a band takes them only if it then follows the
    analog curve better as a whole. Before: a notch at 21.5 kHz, 120 dB/oct, Q 30 at 44.1 kHz rang 100 dB loud at 13.9 kHz; resonant high shelves
    at 30 kHz were 14-20 dB off; bands from a quarter of the sample rate up were up to 43 (shelves) to 86 dB (band pass)
    off; +60 dB bells at 10-40 Hz, Q 0.1 or less had a zero at DC (80 dB off there). */
void testEqNearNyquist()
{
    std::printf ("EqDesign: bands near and past Nyquist\n");
    using namespace st::dsp::eq;

    // |analog - digital| in dB from 10 Hz to 20 kHz (or 0.45 fs), levels under -80 dB counting as -80 dB
    auto worstError = [] (const Analog& a, const Digital& d, double fs, double* where = nullptr)
    {
        double worst = 0.0;
        for (int k = 0; k < 160; ++k)
        {
            const double hz = 10.0 * std::pow (std::min (20000.0, 0.45 * fs) / 10.0, k / 159.0);
            const double e = std::abs (std::max (-80.0, toDb (a.magnitude (hz))) - std::max (-80.0, toDb (std::abs (d.response (hz, fs)))));
            if (e > worst) { worst = e; if (where != nullptr) *where = hz; }
        }
        return worst;
    };

    // The reported cases.
    {
        const double fs = 44100.0;
        const EqBandSpec spec { EqShape::notch, 21500.0, 0.0, 30.0, 20 };
        const auto a = designAnalog (spec);
        const auto d = designDigital (a, fs);
        double loudest = -300.0, loudestHz = 0.0, hz = 0.0;
        for (int k = 0; k < 2000; ++k)
        {
            const double f = 10.0 + (0.5 * fs - 10.0) * k / 1999.0;
            const double db = toDb (std::abs (d.response (f, fs)));
            if (db > loudest) { loudest = db; loudestHz = f; }
        }
        const double worst = worstError (a, d, fs, &hz);
        std::printf ("  notch 21.5 kHz, 120 dB/oct, Q 30 @44.1k: loudest %+.2f dB (at %.0f Hz), worst |analog - digital| %.2f dB (at %.0f Hz)\n",
                     loudest, loudestHz, worst, hz);
        check (loudest < 0.5, fmt ("notch at 21.5 kHz doesn't ring (loudest %+.2f dB at %.0f Hz)", loudest, loudestHz));
        check (worst < 1.0, fmt ("notch at 21.5 kHz follows the analog curve (worst %.2f dB)", worst));
    }
    for (int order : { 2, 8, 20 })
        for (double q : { 2.0, 12.0 })
        {
            const double fs = 44100.0;
            const auto a = designAnalog (EqBandSpec { EqShape::highShelf, 30000.0, 24.0, q, order });
            const auto d = designDigital (a, fs);
            double hz = 0.0;
            const double worst = worstError (a, d, fs, &hz);
            check (worst < 3.5, fmt ("resonant high shelf at 30 kHz, order %d, Q %g @44.1k follows the analog curve (worst %.2f dB at %.0f Hz)",
                                     order, q, worst, hz));
        }
    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (double q : { 0.025, 0.1 })
            for (double f : { 10.0, 20.0, 40.0 })
            {
                const auto a = designAnalog (EqBandSpec { EqShape::bell, f, 60.0, q, 2 });
                const auto d = designDigital (a, fs);
                const double dc = std::abs (toDb (std::abs (d.response (0.0, fs))) - toDb (a.magnitude (0.0)));
                const double worst = worstError (a, d, fs);
                check (dc < 1.5 && worst < 1.5, fmt ("+60 dB bell at %g Hz, Q %g @%g keeps DC (off by %.2f dB) and its curve (worst %.2f dB)",
                                                     f, q, fs, dc, worst));
            }

    // Deep cuts from 16 to 21 kHz (their analog poles sit almost at the centre of the unit circle): close to the analog
    // curve, and dragging one up there doesn't make the level jump.
    for (double fs : { 44100.0, 48000.0 })
    {
        double worstAudible = 0.0, worstTop = 0.0, worstJump = 0.0;
        std::string whereAudible, whereTop, whereJump;
        for (double q : { 0.7071, 1.0, 2.0, 3.0, 4.0, 8.0, 12.0 })
            for (double g : { -12.0, -18.0, -24.0, -30.0 })
            {
                std::array<double, 100> before {};
                for (int step = 0; step <= 100; ++step)
                {
                    const double f = 16000.0 + 50.0 * step;
                    const auto a = designAnalog (EqBandSpec { EqShape::bell, f, g, q, 2 });
                    const auto d = designDigital (a, fs);
                    for (int k = 0; k < 100; ++k)
                    {
                        const double hz = 200.0 * (k + 1);
                        const double e = toDb (std::abs (d.response (hz, fs))) - toDb (a.magnitude (hz));
                        auto& worst = hz <= 16000.0 ? worstAudible : worstTop;
                        if (std::abs (e) > worst)
                        {
                            worst = std::abs (e);
                            (hz <= 16000.0 ? whereAudible : whereTop) = fmt ("%.0f Hz, %g dB, Q %g: %+.2f dB at %.0f Hz", f, g, q, e, hz);
                        }
                        if (step > 0 && f <= 20000.0 && std::abs (e - before[(size_t) k]) > worstJump)
                        {
                            worstJump = std::abs (e - before[(size_t) k]);
                            whereJump = fmt ("%.0f Hz, %g dB, Q %g: %.2f dB at %.0f Hz", f, g, q, worstJump, hz);
                        }
                        before[(size_t) k] = e;
                    }
                }
            }
        std::printf ("  deep cuts 16 .. 21 kHz @%g: up to 16 kHz %s; above %s; largest jump %s\n", fs, whereAudible.c_str(), whereTop.c_str(), whereJump.c_str());
        check (worstAudible < 3.0, fmt ("deep cuts near 20 kHz @%g within 3 dB up to 16 kHz (worst %s)", fs, whereAudible.c_str()));
        check (worstTop < 6.5, fmt ("deep cuts near 20 kHz @%g within 6.5 dB from 16 to 20 kHz (worst %s)", fs, whereTop.c_str()));
        check (worstJump < 1.5, fmt ("dragging a deep cut up to 20 kHz @%g doesn't jump (largest %s)", fs, whereJump.c_str()));
    }

    // A sweep from a quarter of the sample rate to 30 kHz (orders up to 48 dB/oct, Q 0.1 .. 12, up to +-24 dB; cuts
    // analog-matched): the worst error per shape.
    {
        const EqShape shapes[] = { EqShape::bell, EqShape::lowShelf, EqShape::highShelf, EqShape::notch, EqShape::bandPass,
                                   EqShape::lowCut, EqShape::highCut };
        const char* names[] = { "bell", "lowShelf", "highShelf", "notch", "bandPass", "lowCut", "highCut" };
        const double limits[] = { 20.0, 6.0, 6.0, 20.0, 8.0, 13.0, 13.0 };   // before: 54, 43, 43, 72, 86, 54, 53 dB
        int designs = 0;
        for (int si = 0; si < 7; ++si)
        {
            const auto shape = shapes[si];
            double worst = 0.0;
            std::string where;
            for (double fs : { 44100.0, 48000.0 })
                for (double f : { 0.25 * fs, 0.3 * fs, 0.35 * fs, 0.4 * fs, 0.44 * fs, 0.48 * fs, 24000.0, 26000.0, 28000.0, 30000.0 })
                    for (int order : { 1, 2, 4, 8 })
                    {
                        if (order > 1 && ! hasSlope (shape)) break;
                        for (double q : { 0.1, 0.7071, 2.0, 12.0 })
                            for (double g : { -24.0, -6.0, 6.0, 24.0 })
                            {
                                const auto a = designAnalog (EqBandSpec { shape, f, hasGain (shape) ? g : 0.0, q, order });
                                const auto d = designDigital (a, fs, CutStyle::matched);
                                ++designs;
                                double hz = 0.0;
                                const double e = worstError (a, d, fs, &hz);
                                if (e > worst) { worst = e; where = fmt ("%.0f Hz, order %d, Q %g, %g dB, fs %g: %.2f dB at %.0f Hz", f, order, q, hasGain (shape) ? g : 0.0, fs, e, hz); }
                                if (! hasGain (shape)) break;
                            }
                    }
            std::printf ("  %-9s from fs/4 to 30 kHz: worst |analog - digital| %.2f dB (%s)\n", names[si], worst, where.c_str());
            check (worst < limits[si], fmt ("%s near Nyquist within %.0f dB (worst %s)", names[si], limits[si], where.c_str()));
        }
        std::printf ("  (%d designs)\n", designs);
    }
}

/** Flat-top bells (EqBandSpec::bellSlopes): 12 dB/oct is the classic bell to the last bit, nothing changes for callers that don't ask,
    and the steeper ones are flat on top, as wide at half their gain as the classic one, never overshoot, mirror boost and cut, and
    their digital designs follow them, stay stable and glide without clicks. */
void testBellSlopes()
{
    std::printf ("Bell slopes (flat-top bells)\n");
    using namespace st::dsp::eq;
    const auto bell = [] (double f, double g, double q, int order, bool slopes = true)
    {
        EqBandSpec s { EqShape::bell, f, g, q, order };
        s.bellSlopes = slopes;
        return s;
    };
    const int steep[] = { 4, 6, 8, 12, 16, 20 };

    // who gets what
    {
        bool same = true;
        const auto equal = [] (const Analog& a, const Analog& b)
        {
            const std::equal_to<double> eq;
            bool e = a.numSections == b.numSections && eq (a.gain, b.gain);
            for (int i = 0; e && i < a.numSections; ++i)
            {
                const auto& x = a.sections[(size_t) i];
                const auto& y = b.sections[(size_t) i];
                e = eq (x.n2, y.n2) && eq (x.n1, y.n1) && eq (x.n0, y.n0) && eq (x.d1, y.d1) && eq (x.d0, y.d0) && x.firstOrder == y.firstOrder;
            }
            return e;
        };
        for (double f : { 30.0, 1000.0, 15000.0 })
            for (double g : { -30.0, -3.0, 0.0, 12.0 })
                for (double q : { 0.1, 1.0, 20.0 })
                {
                    const auto classic = designAnalog (EqBandSpec { EqShape::bell, f, g, q, 2 });
                    for (int order : { 1, 2, 3 })       same &= equal (classic, designAnalog (bell (f, g, q, order)));
                    for (int order = 1; order <= 20; ++order) same &= equal (classic, designAnalog (EqBandSpec { EqShape::bell, f, g, q, order }));
                }
        check (same, "12 dB/oct is the classic bell, and so is every bell that doesn't ask for slopes");
        check (! hasSlope (EqShape::bell), "hasSlope: bells have none for those who don't ask");
    }

    // the analog shape
    double offCentre = 0.0, offEdge = 0.0, over = 0.0, mirror = 0.0, notSteeper = 0.0;
    for (double g : { -24.0, -6.0, 3.0, 12.0, 30.0 })
        for (double q : { 0.05, 0.3, 1.0, 5.0, 40.0 })
        {
            const double f = 1000.0, half = 0.5 / q, up = half + std::sqrt (half * half + 1.0);   // the edges: f / up, f * up
            std::array<double, 400> last {};
            for (int order : { 2, 4, 6, 8, 12, 16, 20 })
            {
                const auto a = designAnalog (bell (f, g, q, order)), inverse = designAnalog (bell (f, -g, q, order));
                check (a.numSections == order / 2, fmt ("bell order %d: %d biquads", order, a.numSections));
                offCentre = std::max (offCentre, std::abs (a.magnitudeDb (f) - g));
                for (double e : { f / up, f * up }) offEdge = std::max (offEdge, std::abs (a.magnitudeDb (e) - 0.5 * g));
                for (int k = 0; k < 400; ++k)
                {
                    const double hz = f * std::pow (2.0, (k - 199.5) / 25.0), db = a.magnitudeDb (hz) * (g < 0.0 ? -1.0 : 1.0);
                    over = std::max ({ over, db - std::abs (g), -db });
                    mirror = std::max (mirror, std::abs (a.magnitudeDb (hz) + inverse.magnitudeDb (hz)));
                    // steeper = nearer the full gain between the edges, nearer 0 dB outside
                    const bool inside = hz > f / up && hz < f * up;
                    if (order > 2) notSteeper = std::max (notSteeper, inside ? last[(size_t) k] - db : db - last[(size_t) k]);
                    last[(size_t) k] = db;
                }
            }
        }
    std::printf ("  analog: centre off by %.1e dB, half gain at the edges off by %.1e, over / under %.1e, boost + cut %.1e, less steep than the slope before %.1e\n",
                 offCentre, offEdge, over, mirror, notSteeper);
    check (offCentre < 1.0e-6 && offEdge < 1.0e-6, "steep bells: the gain at the centre, half of it (dB) at the classic bell's edges");
    check (over < 1.0e-6, "steep bells never overshoot, on top or beside it");
    check (mirror < 1.0e-6, "a steep cut mirrors the boost");
    check (notSteeper < 1.0e-6, "each slope is steeper than the one before, on both sides");
    // the whole curve is the Butterworth band shelf: |H|^2 = (X + g) / (X + 1/g), X = (Q (f / f0 - f0 / f))^order, whose sides fall by 6 dB per octave and order
    {
        double off = 0.0;
        for (int order : { 2, 4, 6, 8, 12, 16, 20 })
            for (double gain : { -18.0, 6.0, 30.0 })
                for (double q : { 0.1, 1.0, 12.0 })
                {
                    const auto a = designAnalog (bell (1000.0, gain, q, order));
                    const double g = std::pow (10.0, gain / 20.0);
                    for (double hz = 10.0; hz < 1.0e5; hz *= 1.07)
                    {
                        const double x = std::pow (std::abs (q * (hz / 1000.0 - 1000.0 / hz)), (double) order);
                        off = std::max (off, std::abs (a.magnitudeDb (hz) - 10.0 * std::log10 ((x + g) / (x + 1.0 / g))));
                    }
                }
        check (off < 1.0e-6, fmt ("steep bells are the Butterworth band shelf of their order (off by %.1e dB)", off));
    }

    // digital: the practical range, up to the top, and stability everywhere
    for (double fs : { 44100.0, 48000.0, 96000.0 })
        for (auto style : { CutStyle::bilinear, CutStyle::matched })
        {
            double worst[3] {}, ring = 0.0;
            std::string where[3], ringWhere;
            int unstable = 0, designs = 0;
            for (double f : { 10.0, 25.0, 120.0, 1000.0, 5000.0, 8000.0, 12000.0, 16000.0, 19000.0, 23000.0, 30000.0 })
                for (double g : { -30.0, -18.0, -6.0, 1.0, 6.0, 18.0, 30.0 })
                    for (double q : { 0.025, 0.1, 0.3, 1.0, 4.0, 12.0, 40.0 })
                        for (int order : steep)
                        {
                            const auto a = designAnalog (bell (f, g, q, order));
                            const auto d = designDigital (a, fs, style);
                            ++designs;
                            for (int i = 0; i < d.numSections; ++i)
                            {
                                const auto& c = d.sections[(size_t) i];
                                if (! (std::isfinite (c.b0 + c.b1 + c.b2) && std::abs (c.a2) < 1.0 && std::abs (c.a1) < 1.0 + c.a2)) ++unstable;
                            }
                            const int zone = f <= 5000.0 && q >= 0.3 && q <= 12.0 && std::abs (g) <= 18.0 ? 0 : f <= 12000.0 ? 1 : 2;
                            for (int k = 0; k < 200; ++k)
                            {
                                const double hz = 10.0 * std::pow (std::min (20000.0, 0.45 * fs) / 10.0, k / 199.0);
                                const double e = std::abs (toDb (std::abs (d.response (hz, fs))) - toDb (a.magnitude (hz)));
                                if (e > worst[zone]) { worst[zone] = e; where[zone] = fmt ("%g Hz, %g dB, Q %g, order %d: %.2f dB at %.0f Hz", f, g, q, order, e, hz); }
                            }
                            for (int k = 1; k < 200; ++k)   // nothing rings above the audio band
                                if (const double hz = 0.5 * fs * k / 200.0, e = toDb (std::abs (d.response (hz, fs))) - std::max (0.0, g); e > ring) { ring = e; ringWhere = fmt ("%g Hz, %g dB, Q %g, order %d: %.2f dB at %.0f Hz", f, g, q, order, e, hz); }
                        }
            std::printf ("  @%g%s: practical %s\n      to 12 kHz %s\n      above %s\n      over its gain: %s (%d designs, %d unstable)\n", fs, style == CutStyle::matched ? " matched" : "", where[0].c_str(), where[1].c_str(), where[2].c_str(), ringWhere.c_str(), designs, unstable);
            const auto name = fmt ("steep bells @%g%s: ", fs, style == CutStyle::matched ? " matched" : "");
            check (unstable == 0, name + "all stable");
            check (worst[0] < 2.5, name + "up to 5 kHz follow the analog curve to 20 kHz (worst " + where[0] + ")");
            check (worst[1] < 3.5, name + "up to 12 kHz, any gain and Q (worst " + where[1] + ")");
            check (worst[2] < 6.0, name + "above (worst " + where[2] + ")");
            check (ring < 13.0, name + "nothing rings past 20 kHz (worst " + ringWhere + ")");
        }

    // at 0 dB (a dynamic band at rest) nothing is left of them
    {
        double off = 0.0;
        for (double f : { 20.0, 1000.0, 9000.0, 21000.0 })
            for (int order : steep)
            {
                const auto d = designDigital (designAnalog (bell (f, 0.0, 2.0, order)), 48000.0);
                for (double hz = 10.0; hz < 24000.0; hz *= 1.1) off = std::max (off, std::abs (toDb (std::abs (d.response (hz, 48000.0)))));
            }
        check (off < 1.0e-6, fmt ("steep bells at 0 dB pass everything as it is (off by %.1e dB)", off));
    }

    // gliding: gain, frequency, Q and the slope itself (the number of biquads) move while a sine plays. Nothing clicks: what is
    // left once the sine and its slow changes are taken out (a steep high pass far above it) stays far down.
    for (int what : { 0, 1, 2, 3 })
    {
        const double fs = 48000.0;
        std::vector<float> x (96000);
        for (size_t i = 0; i < x.size(); ++i) x[i] = (float) (0.5 * std::sin (kTwoPi * 400.0 * (double) i / fs));
        EqCascade cascade, highPass;
        highPass.setDesign (designDigital (EqBandSpec { EqShape::lowCut, 5000.0, 0.0, 0.7071, 16 }, fs), false);
        bool ok = true;
        double click = 0.0;
        for (int start = 0, block = 0; start < 96000; start += 32, ++block)
        {
            const double t = start / 96000.0, u = 0.5 - 0.5 * std::cos (kTwoPi * 2.0 * t);
            const auto spec = what == 0 ? bell (400.0, -24.0 + 48.0 * u, 1.0, 16)
                            : what == 1 ? bell (100.0 * std::pow (20.0, u), 12.0, 1.0, 16)
                            : what == 2 ? bell (500.0, 12.0, 0.3 * std::pow (20.0, u), 16)
                                        : bell (400.0, 12.0, 1.0, steep[(block / 300) % 5]);
            cascade.setDesign (designDigital (spec, fs), block > 0);
            cascade.process (0, x.data() + start, 32);
            cascade.advance();
        }
        highPass.process (0, x.data(), (int) x.size());
        for (size_t i = 9600; i < x.size(); ++i) { ok &= std::isfinite (x[i]); click = std::max (click, (double) std::abs (x[i])); }
        const char* names[] = { "gain", "frequency", "Q", "slope" };
        std::printf ("  moving the %s of a 96 dB/oct bell: %.1f dB above 5 kHz\n", names[what], toDb (click));
        check (ok && toDb (click) < -100.0, fmt ("moving a steep bell's %s doesn't click (%.1f dB)", names[what], toDb (click)));
    }
}

/** Another slope while audio plays (cuts, shelves, bells; up and down): a short, clean change from the one sound to the other.
    Measured against two filters that have had either slope all along: on the way the output never gets louder than the louder of
    the two, sines leave nothing far above them, and after a moment it is the new filter's sound. Regression: the coefficients
    used to glide there within one block, sections that came or went to and from pass-through. That popped (a high cut at 400 Hz
    from 96 to 12 dB/oct under a sine of 400 Hz: +19 dB above 5 kHz, 31 dB louder than either filter), however slow the glide,
    and as much from 18 to 24 dB/oct, where a section changes its order. */
struct SlopeChange { double click = 0.0, over = 0.0, left = 0.0; };
SlopeChange changeSlope (const st::dsp::EqBandSpec& from, const st::dsp::EqBandSpec& to, std::initializer_list<double> tones, double fs, int block)
{
    using namespace st::dsp;
    using namespace st::dsp::eq;
    const int before = (int) (0.05 * fs), change = ((int) (0.5 * fs) / block) * block, total = change + (int) (0.9 * fs);
    std::vector<float> x ((size_t) total);
    for (double hz : tones)
        for (int i = 0; i < total; ++i) x[(size_t) i] += (float) (0.5 / (double) tones.size() * std::sin (kTwoPi * hz * i / fs));
    auto a = x, b = x, y = x;
    const auto da = designDigital (from, fs, CutStyle::analog), db = designDigital (to, fs, CutStyle::analog);
    EqCascade ca, cb, cy, high;
    ca.setDesign (da, false); cb.setDesign (db, false); cy.setDesign (da, false);
    ca.process (0, a.data(), total);
    cb.process (0, b.data(), total);
    for (int pos = 0; pos < total; pos += block)
    {
        if (pos == change) cy.setDesign (db, true);
        cy.process (0, y.data() + pos, std::min (block, total - pos));
        cy.advance();
    }
    auto peak = [] (const std::vector<float>& v, int start, int end)
    {
        double p = 0.0;
        for (int i = start; i < end; ++i) p = std::isfinite (v[(size_t) i]) ? std::max (p, (double) std::abs (v[(size_t) i])) : 1.0e9;
        return p;
    };
    SlopeChange r;
    const int end = change + (int) (0.5 * fs);
    r.over = toDb (peak (y, change - before, end)) - toDb (std::max ({ peak (a, change - before, end), peak (b, change - before, end), 1.0e-3 }));
    for (int i = end; i < total; ++i) r.left = std::max (r.left, (double) std::abs (y[(size_t) i] - b[(size_t) i]));
    r.left = cy.isGliding() ? 1.0e9 : toDb (r.left);
    high.setDesign (designDigital (EqBandSpec { EqShape::lowCut, 5000.0, 0.0, 0.7071, 16 }, fs), false);
    high.process (0, y.data(), total);
    r.click = toDb (peak (y, change - before, total));
    return r;
}

void testSlopeChanges()
{
    using namespace st::dsp;
    using namespace st::dsp::eq;
    std::printf ("\n[Slope changes]\n");
    struct Kind { const char* name; EqShape shape; double gain; };
    const Kind kinds[] = { { "low cut", EqShape::lowCut, 0.0 }, { "high cut", EqShape::highCut, 0.0 }, { "low shelf +12", EqShape::lowShelf, 12.0 }, { "low shelf -12", EqShape::lowShelf, -12.0 },
                           { "high shelf +12", EqShape::highShelf, 12.0 }, { "bell +12", EqShape::bell, 12.0 }, { "bell -12", EqShape::bell, -12.0 } };
    const int orders[] = { 1, 2, 3, 4, 6, 8, 12, 16 };
    auto band = [] (const Kind& k, double hz, double q, int order) { EqBandSpec s { k.shape, hz, k.gain, q, order }; s.bellSlopes = true; return s; };

    for (const auto& k : kinds)
    {
        SlopeChange worst { -300.0, -300.0, -300.0 };
        double swing = -300.0;   // a low, steep resonance (40 Hz, Q 3) swings for a second whatever is done: slowly, and not by much
        std::string where[3], swings;
        int count = 0;
        for (double hz : { 40.0, 400.0, 5000.0 })
            for (int from : orders)
                for (int to : orders)
                {
                    if (from == to) continue;
                    // in turn: a sine where the filter works (at most 400 Hz, to hear clicks above) or a chord, plain or resonant, ..
                    const bool chord = count % 2 != 0;
                    const double q = count % 3 == 2 ? 3.0 : 0.7071, fs = count % 5 == 4 ? 96000.0 : 48000.0;
                    const auto r = chord ? changeSlope (band (k, hz, q, from), band (k, hz, q, to), { 35.0, 110.0, 400.0, 1500.0 }, fs, count % 7 == 6 ? 512 : 32)
                                         : changeSlope (band (k, hz, q, from), band (k, hz, q, to), { std::min (hz, 400.0) }, fs, count % 7 == 6 ? 512 : 32);
                    ++count;
                    const auto what = fmt ("%.0f Hz, Q %.1f, %d to %d dB/oct%s", hz, q, 6 * from, 6 * to, chord ? ", chord" : "");
                    if (r.click > worst.click) { worst.click = r.click; where[0] = what; }
                    if (hz < 100.0 && q > 1.0)
                    {
                        if (r.over > swing) { swing = r.over; swings = what; }
                        continue;
                    }
                    if (r.over > worst.over)   { worst.over = r.over;   where[1] = what; }
                    if (r.left > worst.left)   { worst.left = r.left;   where[2] = what; }
                }
        std::printf ("  %-14s click %.1f dB (%s)\n                 over either slope %.2f dB (%s), a low resonance %.2f dB (%s)\n                 left after 0.5 s %.1f dB (%s)\n",
                     k.name, worst.click, where[0].c_str(), worst.over, where[1].c_str(), swing, swings.c_str(), worst.left, where[2].c_str());
        check (worst.click < -100.0, fmt ("%s: another slope doesn't pop (%.1f dB above 5 kHz, ", k.name, worst.click) + where[0] + ")");
        check (worst.over < 1.0, fmt ("%s: on the way to another slope never louder than either (%.2f dB, ", k.name, worst.over) + where[1] + ")");
        check (swing < 6.0, fmt ("%s: a low resonance swings in calmly (%.2f dB over either slope, ", k.name, swing) + swings + ")");
        check (worst.left < -60.0, fmt ("%s: soon it is the new slope's sound (%.1f dB, ", k.name, worst.left) + where[2] + ")");
    }

    // slopes in quick succession (a wheel, automation) while frequency and gain move as well; both channels as one by one
    const double fs = 48000.0;
    for (const auto& k : kinds)
    {
        const int total = 96000;
        std::vector<float> l ((size_t) total), r, m;
        for (int i = 0; i < total; ++i) l[(size_t) i] = (float) (0.5 * std::sin (kTwoPi * 300.0 * i / fs));
        m = r = l;
        auto x = l;   // the same moves without another slope
        EqCascade stereo, mono, plain, high, high2;
        Digital d;
        for (int pos = 0; pos < total; pos += 32)
        {
            if (pos < 72000)
            {
                const double u = 0.5 - 0.5 * std::cos (kTwoPi * pos / 24000.0);
                auto s = band (k, 200.0 * std::pow (4.0, u), 0.7071, orders[(pos / 32 / 9 * 5) % 8]);   // another one every 6 ms
                s.gainDb *= u;
                d = designDigital (s, fs, CutStyle::analog);
                stereo.setDesign (d, pos > 0);
                mono.setDesign (d, pos > 0);
                s.order = 4;
                plain.setDesign (designDigital (s, fs, CutStyle::analog), pos > 0);
            }
            plain.process (0, x.data() + pos, 32);
            plain.advance();
            stereo.process (l.data() + pos, r.data() + pos, 32);
            mono.process (0, m.data() + pos, 32);
            stereo.advance();
            mono.advance();
        }
        double apart = 0.0, click = 0.0, loud = 0.0;
        for (int i = 0; i < total; ++i)
        {
            apart = std::max ({ apart, (double) std::abs (l[(size_t) i] - m[(size_t) i]), (double) std::abs (r[(size_t) i] - m[(size_t) i]) });
            loud = std::max (loud, (double) std::abs (l[(size_t) i]));
        }
        high.setDesign (designDigital (EqBandSpec { EqShape::lowCut, 5000.0, 0.0, 0.7071, 16 }, fs), false);
        high.process (0, l.data(), total);
        high2.setDesign (high.getDesign(), false);
        high2.process (0, x.data(), total);
        double usual = 0.0;
        for (int i = 4800; i < total; ++i) usual = std::max (usual, (double) std::abs (x[(size_t) i]));
        for (int i = 4800; i < total; ++i) click = std::isfinite (l[(size_t) i]) ? std::max (click, (double) std::abs (l[(size_t) i])) : 1.0e9;
        check (toDb (click) < -100.0 && loud < 0.5 * dbToGain ((float) std::max (0.0, k.gain) + 3.0f), fmt ("%s: slope after slope, all moving: clean (%.1f dB above 5 kHz, %.1f with one slope, peak %.2f)", k.name, toDb (click), toDb (usual), loud));
        std::printf ("  %-14s slope after slope, all moving: %.1f dB above 5 kHz (one slope: %.1f)\n", k.name, toDb (click), toDb (usual));
        check (apart < 1.0e-6, fmt ("%s: both channels at once sound as one by one (%.1e)", k.name, apart));
        check (! stereo.isGliding() && stereo.getNumSections() == d.numSections && stereo.getDesign().matches (d), fmt ("%s: the last slope is the one that stays", k.name));
    }

    // a reset on the way ends it: the latest design, from silence
    {
        EqCascade c, fresh;
        auto design = [&] (int order) { return designDigital (EqBandSpec { EqShape::highCut, 400.0, 0.0, 0.7071, order }, fs); };
        std::vector<float> x (64, 0.5f), y (64, 0.5f);
        c.setDesign (design (16), false);
        c.setDesign (design (2), true);
        c.process (0, x.data(), 64);
        c.advance();
        c.setDesign (design (8), true);
        c.reset();
        fresh.setDesign (design (8), false);
        std::fill (x.begin(), x.end(), 0.5f);
        c.process (0, x.data(), 64);
        fresh.process (0, y.data(), 64);
        check (! c.isGliding() && x == y, "a reset during a slope change leaves the latest slope, settled");
    }

    // the same slope (automation, dynamic bands): every coefficient moves in a line across the block, as it always has
    for (const auto& k : kinds)
    {
        const int order = 3;
        auto at = [&] (int block) { auto s = band (k, 300.0 + 20.0 * block, 1.0, k.shape == EqShape::bell ? 8 : order); s.gainDb *= std::cos (0.1 * block); return designDigital (s, fs, CutStyle::analog); };
        std::vector<float> x (3200);
        for (size_t i = 0; i < x.size(); ++i) x[i] = (float) (0.5 * std::sin (kTwoPi * 440.0 * (double) i / fs));
        auto y = x;
        EqCascade c;
        auto was = at (0);
        c.setDesign (was, false);
        std::array<std::array<double, 2>, kMaxSections> z {};
        double off = 0.0;
        for (int block = 1; block <= 100; ++block)
        {
            const auto now = at (block);
            float* o = y.data() + (block - 1) * 32;
            float* e = x.data() + (block - 1) * 32;
            c.setDesign (now, true);
            c.process (0, o, 32);
            c.advance();
            for (int s = 0; s < now.numSections; ++s)
            {
                const auto& f = was.sections[(size_t) s];
                const auto& t = now.sections[(size_t) s];
                auto& st = z[(size_t) s];
                for (int i = 0; i < 32; ++i)
                {
                    const double u = (i + 1) / 32.0, in = e[i], out = (f.b0 + u * (t.b0 - f.b0)) * in + st[0];
                    st[0] = (f.b1 + u * (t.b1 - f.b1)) * in - (f.a1 + u * (t.a1 - f.a1)) * out + st[1];
                    st[1] = (f.b2 + u * (t.b2 - f.b2)) * in - (f.a2 + u * (t.a2 - f.a2)) * out;
                    e[i] = (float) out;
                }
            }
            for (int i = 0; i < 32; ++i) off = std::max (off, (double) std::abs (o[i] - e[i]));
            was = now;
        }
        check (off < 1.0e-6, fmt ("%s: the same slope glides from block to block (off by %.1e)", k.name, off));
    }
}

//==============================================================================
void testStft()
{
    std::printf ("StftProcessor\n");
    StftProcessor stft;
    stft.prepare (10, 2, 1);
    const int N = stft.getFftSize(), n = 6000;
    check (stft.getLatencySamples() == N, "latency = N");

    // Identity: output = input delayed by N.
    juce::Random rng (3);
    std::vector<float> l ((size_t) n), r ((size_t) n), inL ((size_t) n), inR ((size_t) n);
    for (int i = 0; i < n; ++i) { inL[(size_t) i] = l[(size_t) i] = rng.nextFloat() * 2.0f - 1.0f; inR[(size_t) i] = r[(size_t) i] = std::sin (0.01f * (float) i); }
    float* io[2] = { l.data(), r.data() };
    int frames = 0;
    for (int pos = 0; pos < n; pos += 100)
    {
        const int k = std::min (100, n - pos);
        float* sub[2] = { io[0] + pos, io[1] + pos };
        stft.process (sub, 2, nullptr, 0, k, [&frames] (StftProcessor&) { ++frames; });
    }
    double err = 0.0;
    for (int i = 2 * N; i < n; ++i)
        err = std::max ({ err, (double) std::abs (l[(size_t) i] - inL[(size_t) (i - N)]), (double) std::abs (r[(size_t) i] - inR[(size_t) (i - N)]) });
    check (err < 1.0e-4, fmt ("identity error %.2g", err));
    check (frames == n / (N / 4), fmt ("frames %d", frames));

    // Sine normalisation + side channel analysis: a bin-centred sine of amplitude 0.5 reads 0.5.
    stft.reset();
    constexpr int bin = 37;
    std::vector<float> s ((size_t) n), m ((size_t) n, 0.0f);
    for (int i = 0; i < n; ++i) s[(size_t) i] = 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi * (float) bin * (float) i / (float) N);
    float amp = 0.0f;
    float* mo[1] = { m.data() };
    const float* sd[1] = { s.data() };
    stft.process (mo, 1, sd, 1, n, [&amp] (StftProcessor& p) { amp = std::abs (p.getSideSpectrum (0)[bin]) * p.getSineNormalisation(); });
    check (std::abs (amp - 0.5f) < 0.01f, fmt ("sine amplitude %.3f", amp));

    // A per-bin gain of -inf removes that bin's sine.
    stft.reset();
    for (int i = 0; i < n; ++i) m[(size_t) i] = s[(size_t) i];
    stft.process (mo, 1, nullptr, 0, n, [] (StftProcessor& p) { for (int k = bin - 6; k <= bin + 6; ++k) p.getSpectrum (0)[k] = {}; });
    double rest = 0.0;
    for (int i = 2 * N; i < n; ++i) rest = std::max (rest, (double) std::abs (m[(size_t) i]));
    check (rest < 1.0e-3, fmt ("notched sine residual %.2g", rest));
}

/** Spectra a callback fills itself come back beside the main signal, and change nothing in it. */
void testStftExtras()
{
    std::printf ("StftProcessor, extra outputs\n");
    constexpr int n = 9000;
    juce::Random rng (11);
    std::vector<float> in[2], plain[2], with[2], out[3];
    for (auto& v : in) { v.resize (n); for (auto& x : v) x = rng.nextFloat() - 0.5f; }
    for (auto& v : out) v.assign (n, 9.0f);
    auto run = [&] (int extra, std::vector<float> (&io)[2])
    {
        StftProcessor stft;
        stft.prepare (9, 2, 0, extra);
        for (int c = 0; c < 2; ++c) io[c] = in[c];
        for (int pos = 0, k = 1; pos < n; pos += k, k = (k * 5 + 7) % 300 + 1)
        {
            k = std::min (k, n - pos);
            float* x[2] = { io[0].data() + pos, io[1].data() + pos };
            float* e[3] = { out[0].data() + pos, out[1].data() + pos, out[2].data() + pos };
            // 0: a copy of the left channel, before its level is changed. 1: now and then. 2: never
            int frame = pos;
            stft.processSplit (x, 2, nullptr, 0, k, false, [&] (StftProcessor& s)
            {
                const int half = s.getFftSize() / 2;
                for (int i = 0; i < 2 * half && extra > 0; ++i) { float *re, *im; s.getExtraSplit (0, re, im); re[i] = s.getSplitRe (0)[i]; }
                if (extra > 1 && frame < 2000) { float *re, *im; s.getExtraSplit (1, re, im); re[3] = 1.0f; }
                for (int i = 0; i < 2 * half; ++i) s.getSplitRe (0)[i] *= 0.5f;
            }, extra > 0 ? e : nullptr);
        }
    };
    run (0, plain);
    run (3, with);
    double apart = 0.0;
    for (int c = 0; c < 2; ++c) for (size_t i = 0; i < n; ++i) apart = std::max (apart, (double) std::abs (plain[c][i] - with[c][i]));
    check (apart < 3.0e-7, fmt ("the main channels don't notice extra outputs (%.2g)", apart));   // (the last bit of a Mac's FFT depends on where in memory it works)
    double copy = 0.0, late = 0.0, never = 0.0, early = 0.0;
    for (int i = 0; i < n; ++i)
    {
        if (i >= 1024) copy = std::max (copy, (double) std::abs (out[0][(size_t) i] - in[0][(size_t) (i - 512)]));
        (i < 2000 ? early : i >= 3000 ? late : never) += i < 2000 || i >= 3000 ? std::abs (out[1][(size_t) i]) : 0.0;
        never = std::max (never, (double) std::abs (out[2][(size_t) i]));
    }
    check (copy < 1.0e-5, fmt ("an extra output is as late as the main ones (%.2g)", copy));
    check (early > 0.0 && juce::exactlyEqual (late, 0.0) && juce::exactlyEqual (never, 0.0), "an extra output nobody fills is silent");
}

static void testTransientShaper()
{
    std::printf ("TransientShaper\n");
    constexpr double fs = 48000.0;
    auto run = [] (const std::vector<float>& x, float hz, float attack, float sustain, int block = 256, bool join = false)
    {
        TransientShaper t;
        t.prepare (fs);
        t.setFrequency (hz);
        if (join) t.join();
        std::vector<float> level (x.size()), g (x.size());
        for (size_t i = 0; i < x.size(); ++i) level[i] = std::abs (x[i]);
        for (size_t at = 0; at < x.size(); at += (size_t) block)
            t.process (level.data() + at, (int) std::min ((size_t) block, x.size() - at), attack, sustain, nullptr, g.data() + at);
        return g;
    };
    auto sine = [] (float hz, float level, int n = 48000)
    {
        std::vector<float> x ((size_t) n);
        for (int i = 0; i < n; ++i) x[(size_t) i] = level * std::sin (6.2831853f * hz * (float) i / (float) fs);
        return x;
    };
    for (float hz : { 30.0f, 50.0f, 120.0f, 1000.0f, 10000.0f })
    {
        const auto g = run (sine (hz, 0.3f), hz, 1.0f, 1.0f);
        float off = 0.0f;
        for (size_t i = g.size() / 2; i < g.size(); ++i) off = std::max (off, std::abs (gainToDb (g[i])));
        check (off < 0.1f, fmt ("a steady %.0f Hz stays as it is (%.3f dB)", hz, off));
        const auto joined = run (sine (hz, 0.3f), hz, 1.0f, 1.0f, 256, true);
        check (*std::max_element (joined.begin(), joined.end()) < dbToGain (0.5f), fmt ("joining a steady %.0f Hz is no attack (%.2f dB)", hz, gainToDb (*std::max_element (joined.begin(), joined.end()))));
    }
    // a struck tone every half second
    auto hits = [] (float hz, float level)
    {
        std::vector<float> x (96000);
        for (size_t i = 0; i < x.size(); ++i)
        {
            const float t = (float) (i % 24000) / (float) fs;
            x[i] = level * std::exp (-t / 0.12f) * std::sin (6.2831853f * hz * t);
        }
        return x;
    };
    for (float hz : { 60.0f, 1000.0f, 8000.0f })
    {
        const auto x = hits (hz, 0.5f), up = run (x, hz, 1.0f, 0.0f), tail = run (x, hz, 0.0f, 1.0f), down = run (x, hz, -1.0f, -1.0f), soft = run (hits (hz, 0.005f), hz, 1.0f, 1.0f), loud = run (x, hz, 1.0f, 1.0f);
        auto at = [] (const std::vector<float>& g, double ms) { return gainToDb (g[(size_t) (48000 + ms * 48.0)]); };
        const float most = gainToDb (*std::max_element (up.begin() + 48000, up.begin() + 48000 + 1440));
        check (most > 9.0f && most <= 12.01f && at (up, 250.0) < 0.5f, fmt ("%.0f Hz: a hit's attack comes up by %.1f dB, its tail by %.1f", hz, most, at (up, 250.0)));
        check (at (tail, 300.0) > 4.0f && at (tail, 10.0) < 1.0f, fmt ("%.0f Hz: its tail by %.1f dB, the attack by %.1f", hz, at (tail, 300.0), at (tail, 10.0)));
        check (gainToDb (*std::min_element (down.begin() + 48000, down.begin() + 48000 + 1440)) < -9.0f && at (down, 300.0) < -4.0f, fmt ("%.0f Hz: and down", hz));
        float apart = 0.0f;
        for (size_t i = 48000; i < 48000 + 14400; ++i) apart = std::max (apart, std::abs (gainToDb (soft[i]) - gainToDb (loud[i])));
        check (apart < 2.5f, fmt ("%.0f Hz: 40 dB quieter it does nearly the same (%.2f dB apart)", hz, apart));
        check (run (x, hz, 1.0f, 1.0f, 7) == loud, "any block size");
    }
}

void testConvolver()
{
    std::printf ("PartitionedConvolver\n");
    juce::Random rng (7);
    const int irLen = 3001, P = 256, n = 20000;

    for (auto routing : { PartitionedConvolver::Routing::mono, PartitionedConvolver::Routing::diagonal, PartitionedConvolver::Routing::matrix })
    {
        const int nIrs = routing == PartitionedConvolver::Routing::mono ? 1 : routing == PartitionedConvolver::Routing::diagonal ? 2 : 4;
        std::vector<std::vector<float>> irs ((size_t) nIrs, std::vector<float> ((size_t) irLen));
        for (auto& ir : irs) for (auto& v : ir) v = rng.nextFloat() * 2.0f - 1.0f;
        std::vector<const float*> ptrs;
        for (auto& ir : irs) ptrs.push_back (ir.data());

        std::vector<float> in0 ((size_t) n), in1 ((size_t) n);
        for (int i = 0; i < n; ++i) { in0[(size_t) i] = rng.nextFloat() - 0.5f; in1[(size_t) i] = rng.nextFloat() - 0.5f; }

        PartitionedConvolver conv;
        conv.prepare (P, 4096, 2, 4);
        conv.writeImpulseResponses (routing, ptrs.data(), irLen);

        std::vector<float> o0 = in0, o1 = in1;
        int pos = 0, blk = 1;
        while (pos < n)
        {
            const int k = std::min (blk, n - pos);
            float* ch[2] = { o0.data() + pos, o1.data() + pos };
            conv.process (ch, 2, k);
            pos += k;
            blk = (blk * 7 + 3) % 700 + 1;   // odd host block sizes
        }

        auto direct = [&] (int out, int i)
        {
            double y = 0.0;
            for (int j = 0; j < irLen && j <= i; ++j)
            {
                const double x0 = in0[(size_t) (i - j)], x1 = in1[(size_t) (i - j)];
                if (routing == PartitionedConvolver::Routing::mono) y += irs[0][(size_t) j] * (out == 0 ? x0 : x1);
                else if (routing == PartitionedConvolver::Routing::diagonal) y += irs[(size_t) out][(size_t) j] * (out == 0 ? x0 : x1);
                else y += irs[(size_t) (out * 2)][(size_t) j] * x0 + irs[(size_t) (out * 2 + 1)][(size_t) j] * x1;
            }
            return y;
        };

        double err = 0.0;
        for (int i = 4000; i < n; i += 37)
        {
            err = std::max (err, std::abs (direct (0, i - P) - o0[(size_t) i]));
            err = std::max (err, std::abs (direct (1, i - P) - o1[(size_t) i]));
        }
        check (err < 2.0e-3, fmt ("convolver routing %d matches direct convolution (err %.2e)", (int) routing, err));
    }

    // Pass-through before any IR, and an IR swap mid-stream stays finite and lands on the new IR
    {
        PartitionedConvolver conv;
        conv.prepare (128, 1024, 1, 1);
        std::vector<float> x (4096);
        for (size_t i = 0; i < x.size(); ++i) x[i] = (float) std::sin ((double) i * 0.01);
        auto y = x;
        float* ch[1] = { y.data() };
        conv.process (ch, 1, 2048);
        double err = 0.0;
        for (int i = 300; i < 2048; ++i) err = std::max (err, (double) std::abs (y[(size_t) i] - x[(size_t) i - 128]));
        check (err < 1.0e-4, fmt ("convolver pass-through (err %.2e)", err));

        std::vector<float> half (1, 0.5f);
        const float* p[1] = { half.data() };
        conv.writeImpulseResponses (PartitionedConvolver::Routing::mono, p, 1);
        float* ch2[1] = { y.data() + 2048 };
        conv.process (ch2, 1, 2048);
        err = 0.0;
        for (int i = 2048 + 512; i < 4096; ++i) err = std::max (err, (double) std::abs (y[(size_t) i] - 0.5f * x[(size_t) i - 128]));
        check (err < 1.0e-4, fmt ("convolver IR swap (err %.2e)", err));
    }
}

/** The fast forms next to the plain ones they replace. */
void testFastForms()
{
    std::printf ("== Fast forms ==\n");
    juce::Random r (77);
    auto noise = [&] (int n) { std::vector<float> x ((size_t) n); for (auto& v : x) v = r.nextFloat() * 2.0f - 1.0f; return x; };
    auto largest = [] (const std::vector<float>& a, const std::vector<float>& b)
    {
        double e = 0.0;
        for (size_t i = 0; i < a.size(); ++i) e = std::max (e, (double) std::abs (a[i] - b[i]));
        return e;
    };

    // ---- approximations over the range they are used in
    {
        double e1 = 0, e2 = 0, e3 = 0, e4 = 0, e5 = 0;
        for (int i = 0; i <= 200000; ++i)
        {
            const double t = i / 200000.0;
            const auto db = (float) (-120.0 + 160.0 * t);
            const double g = std::pow (10.0, (double) db / 20.0);
            e1 = std::max (e1, std::abs (quickDbToGain (db) / g - 1.0));
            e1 = std::max (e1, std::abs (lane (quickDbToGain (four (db)), i & 3) / g - 1.0));
            e2 = std::max (e2, std::abs (quickGainToDb ((float) g) - 20.0 * std::log10 ((double) (float) g)));
            e2 = std::max (e2, std::abs (lane (quickGainToDb (four ((float) g)), i & 3) - 20.0 * std::log10 ((double) (float) g)));
            e3 = std::max (e3, std::abs (quickSine (t * 3.0 - 1.0) - std::sin (juce::MathConstants<double>::twoPi * (t * 3.0 - 1.0))));
            e4 = std::max (e4, std::abs (quickExp2 (-60.0 * t) / std::exp2 (-60.0 * t) - 1.0));
            e5 = std::max (e5, (double) std::abs (quickTanh ((float) (t * 16.0 - 8.0)) - std::tanh ((float) (t * 16.0 - 8.0))));
        }
        check (e1 < 3.0e-6, fmt ("dB to gain (relative error %.1e)", e1));
        check (e2 < 5.0e-5, fmt ("gain to dB (error %.1e dB)", e2));
        check (e3 < 1.0e-12, fmt ("sine (error %.1e)", e3));
        check (e4 < 1.0e-10, fmt ("exp2 (relative error %.1e)", e4));
        check (e5 < 2.0e-6, fmt ("tanh (error %.1e)", e5));
    }

    // ---- filters: blocks of every size against one sample at a time
    for (int size : { 1, 2, 3, 4, 5, 7, 16, 33, 512 })
    {
        const int n = 4096;
        const auto inL = noise (n), inR = noise (n);
        auto compare = [&] (auto& blocks, auto& singles, const char* what)
        {
            auto l = inL, rr = inR, pl = inL, pr = inR;
            for (int i = 0; i < n; i += size)
            {
                const int m = std::min (size, n - i);
                blocks.process (l.data() + i, m, 0);
                blocks.process (rr.data() + i, m, 1);
            }
            for (int i = 0; i < n; ++i) { pl[(size_t) i] = singles.processSample (0, pl[(size_t) i]); pr[(size_t) i] = singles.processSample (1, pr[(size_t) i]); }
            double e = std::max (largest (l, pl), largest (rr, pr));
            check (e < 1.0e-6, fmt ("%s in blocks of %d (error %.1e)", what, size, e));

            blocks.reset();
            l = inL; rr = inR;
            for (int i = 0; i < n; i += size) blocks.process (l.data() + i, rr.data() + i, std::min (size, n - i));
            e = std::max (largest (l, pl), largest (rr, pr));
            check (e < 1.0e-6, fmt ("%s in stereo blocks of %d (error %.1e)", what, size, e));
        };
        Biquad b1, b2;
        for (auto* b : { &b1, &b2 }) { b->reset(); b->setParameters (BiquadType::peak, 48000.0, 60.0, 4.0, 9.0); }
        compare (b1, b2, "biquad");
        Svf v1, v2;
        for (auto* v : { &v1, &v2 }) { v->prepare (48000.0, 2); v->setParameters (SvfMode::lowShelf, 120.0, 0.7, 9.0); }
        compare (v1, v2, "state variable filter");
        OnePole o1, o2;
        for (auto* o : { &o1, &o2 }) { o->prepare (48000.0, 2); o->setType (OnePoleType::highPass); o->setCutoff (20.0); }
        compare (o1, o2, "one pole");
    }

    // ---- transform: against the straight sum, and there and back
    for (int order = 5; order <= 14; ++order)
    {
        const int n = 1 << order;
        RealFft fft (order);
        const auto x = noise (n);
        std::vector<float> bins ((size_t) n + 2), back ((size_t) n);
        fft.forwardPairs (x.data(), bins.data());
        double e = 0.0;
        for (int k : { 0, 1, 2, 5, n / 8 + 1, n / 4 - 1, n / 4, n / 4 + 1, n / 2 - 2, n / 2 - 1, n / 2 })
        {
            double re = 0.0, im = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double a = juce::MathConstants<double>::twoPi * (double) ((long long) k * i % n) / n;
                re += x[(size_t) i] * std::cos (a); im -= x[(size_t) i] * std::sin (a);
            }
            e = std::max ({ e, std::abs (re - bins[(size_t) (2 * k)]), std::abs (im - bins[(size_t) (2 * k + 1)]) });
        }
        check (e < 2.0e-4 * std::sqrt ((double) n), fmt ("transform of %d (error %.1e)", n, e));
        fft.inversePairs (bins.data(), back.data());
        check (largest (x, back) < 2.0e-6, fmt ("transform of %d and back (error %.1e)", n, largest (x, back)));

        // the other forms say the same: apart, unscaled, only the second half, even and odd samples in place
        const auto h = (size_t) n / 2;
        std::vector<float> re (h), im (h), re2 (h), im2 (h), whole ((size_t) n), late (h);
        auto off = [&] (const std::vector<float>& real, const std::vector<float>& imag, float by)
        {
            double most = std::max (std::abs (by * real[0] - bins[0]), std::abs (by * imag[0] - bins[(size_t) n]));
            for (size_t k = 1; k < h; ++k) most = std::max ({ most, (double) std::abs (by * real[k] - bins[2 * k]), (double) std::abs (by * imag[k] - bins[2 * k + 1]) });
            return most;
        };
        fft.forwardUnscaled (x.data(), re.data(), im.data());
        for (size_t i = 0; i < h; ++i) { re2[i] = x[2 * i]; im2[i] = x[2 * i + 1]; }
        fft.forwardSplitUnscaled (re2.data(), im2.data());
        e = std::max (off (re, im, fft.forwardScale()), off (re2, im2, fft.forwardScale()));
        check (e < 1.0e-6 * n, fmt ("transform of %d, unscaled and in place (error %.1e)", n, e));
        const float scale = fft.forwardScale() * fft.inverseScale();
        auto reA = re, imA = im, reB = re, imB = im;
        fft.inverseUnscaled (reA.data(), imA.data(), whole.data());
        fft.inverseSecondHalfUnscaled (reB.data(), imB.data(), late.data());
        fft.inverseSplitUnscaled (re2.data(), im2.data());
        e = 0.0;
        for (size_t i = 0; i < h; ++i)
            e = std::max ({ e, (double) std::abs (scale * whole[2 * i] - x[2 * i]), (double) std::abs (scale * whole[2 * i + 1] - x[2 * i + 1]), (double) std::abs (scale * late[i] - x[h + i]),
                            (double) std::abs (scale * re2[i] - x[2 * i]), (double) std::abs (scale * im2[i] - x[2 * i + 1]) });
        check (e < 2.0e-6, fmt ("transform of %d back, unscaled, second half and in place (error %.1e)", n, e));
    }

    // ---- convolver: no latency beyond the impulse response's own with Timing::immediate
    for (int partition : { 64, 256 })
        for (int length : { 1, 100, 1000 })
            for (int size : { 1, 37, 512 })
                for (auto timing : { PartitionedConvolver::Timing::onePartition, PartitionedConvolver::Timing::immediate })
                {
                    const int n = 3000;
                    PartitionedConvolver conv;
                    conv.prepare (partition, length, 2, 2, timing);
                    auto mid = noise (length), side = noise (length);
                    for (int i = 0; i < length; ++i) { mid[(size_t) i] *= 0.1f; side[(size_t) i] *= 0.1f; }
                    const float* irs[2] = { mid.data(), side.data() };
                    conv.writeImpulseResponses (PartitionedConvolver::Routing::midSide, irs, length);
                    // let the change of impulse response pass
                    std::vector<float> quietL (8192, 0.0f), quietR (8192, 0.0f);
                    float* quiet[2] = { quietL.data(), quietR.data() };
                    conv.process (quiet, 2, 8192);
                    const auto inL = noise (n), inR = noise (n);
                    auto l = inL, rr = inR;
                    for (int i = 0; i < n; i += size)
                    {
                        float* ch[2] = { l.data() + i, rr.data() + i };
                        conv.process (ch, 2, std::min (size, n - i));
                    }
                    const int late = conv.getLatencySamples();
                    check (late == (timing == PartitionedConvolver::Timing::immediate ? 0 : partition), "convolver latency");
                    double e = 0.0;
                    for (int i = late; i < n; i += 13)
                    {
                        double m = 0.0, s2 = 0.0;
                        for (int k = 0; k < length && k <= i - late; ++k)
                        {
                            const double a = inL[(size_t) (i - late - k)], b = inR[(size_t) (i - late - k)];
                            m += 0.5 * (a + b) * mid[(size_t) k]; s2 += 0.5 * (a - b) * side[(size_t) k];
                        }
                        e = std::max ({ e, std::abs (m + s2 - l[(size_t) i]), std::abs (m - s2 - rr[(size_t) i]) });
                    }
                    check (e < 1.0e-5, fmt ("convolver, partition %d, %d taps, blocks of %d, %d samples late (error %.1e)", partition, length, size, late, e));
                }

    // ---- oversampler: the same filters as JUCE's
    for (int index = 1; index <= 4; ++index)
        for (int size : { 1, 31, 256 })
        {
            const int n = 2048;
            Oversampler mine;
            mine.prepare (48000.0, 256, 2);
            mine.setFactorIndex (index);
            mine.reset();
            juce::dsp::Oversampling<float> theirs (2, (size_t) index, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
            theirs.initProcessing (256);
            auto l = noise (n), rr = noise (n), l2 = l, rr2 = rr;
            double e = 0.0;
            auto bend = [] (juce::dsp::AudioBlock<float> up)
            {
                for (size_t c = 0; c < up.getNumChannels(); ++c)
                    for (size_t i = 0; i < up.getNumSamples(); ++i) { auto& v = up.getChannelPointer (c)[i]; v = v - 0.2f * v * v * v; }
            };
            for (int i = 0; i < n; i += size)
            {
                const auto m = (size_t) std::min (size, n - i);
                float* a1[2] = { l.data() + i, rr.data() + i };
                float* a2[2] = { l2.data() + i, rr2.data() + i };
                juce::dsp::AudioBlock<float> b1 (a1, 2, m), b2 (a2, 2, m);
                bend (mine.processUp (b1)); mine.processDown (b1);
                bend (theirs.processSamplesUp (b2)); theirs.processSamplesDown (b2);
            }
            e = std::max (largest (l, l2), largest (rr, rr2));
            check (e < 2.0e-6, fmt ("oversampler %dx in blocks of %d (error %.1e)", 1 << index, size, e));
        }
}
} // namespace

//==============================================================================
namespace
{
/** Level of one frequency in the second half of x (whole periods), and what is neither it nor a harmonic below 20 kHz. */
double toneLevel (const std::vector<float>& x, double hz, double fs)
{
    double re = 0.0, im = 0.0;
    const size_t from = x.size() / 2;
    for (size_t i = from; i < x.size(); ++i)
    {
        const double w = 6.283185307179586 * hz * (double) i / fs;
        re += x[i] * std::cos (w);
        im += x[i] * std::sin (w);
    }
    return 2.0 * std::sqrt (re * re + im * im) / (double) (x.size() - from);
}
}

static void testAnalog()
{
    using namespace st::dsp::analog;
    using Kind = Colour::Kind;
    std::printf ("\n[analog parts]\n");
    const Kind kinds[] = { Kind::tube, Kind::tape, Kind::transformer, Kind::diode, Kind::soft, Kind::solid };
    const char* const names[] = { "tube", "tape", "transformer", "diode", "soft", "solid" };
    constexpr double fs = 96000.0;
    auto tone = [] (double hz, double level, int n = 19200)
    {
        std::vector<float> x ((size_t) n);
        for (int i = 0; i < n; ++i) x[(size_t) i] = (float) (level * std::sin (6.283185307179586 * hz * i / fs));
        return x;
    };
    auto run = [] (Kind k, std::vector<float> x, int block = 64)
    {
        Colour c;
        c.prepare (fs);
        c.reset (k);
        for (int at = 0; at < (int) x.size(); at += block) c.process (k, x.data() + at, std::min (block, (int) x.size() - at));
        return x;
    };

    for (const auto& c : { triode(), triode (0.3f, 0.5f), mellowTriode(), pentode(), pushPull(), silicon(), germanium(), diodes(), gentle(), soft (0.1f) })
        check (std::abs (c.at (0.0f)) < 1.0e-6f && std::abs ((c.at (1.0e-2f) - c.at (-1.0e-2f)) / 2.0e-2f - 1.0f) < 0.01f,
               fmt ("curve: 0 stays 0, slope 1 (%.5f)", (c.at (1.0e-2f) - c.at (-1.0e-2f)) / 2.0e-2f));

    for (int k = 0; k < 6; ++k)
    {
        const auto kind = kinds[k];
        // quiet: as if it was not there
        double worst = 0.0;
        for (double hz : { 40.0, 100.0, 1000.0, 5000.0, 10000.0, 15000.0 })
            worst = std::max (worst, std::abs (toDb (toneLevel (run (kind, tone (hz, 0.001)), hz, fs) / 0.001)));
        check (worst < (kind == Kind::tape ? 0.9 : 0.5), fmt ("%s: flat for small signals (%.2f dB)", names[k], worst));

        // it cleans up: 20 dB less level, far less distortion
        auto dirt = [&] (double level) { const auto y = run (kind, tone (200.0, level)); return std::hypot (toneLevel (y, 400.0, fs), toneLevel (y, 600.0, fs)) / toneLevel (y, 200.0, fs); };
        const double loud = dirt (0.7), quiet = dirt (0.07);
        check (loud > 0.01 && quiet < 0.25 * loud && dirt (0.007) < 0.005, fmt ("%s: cleans up (%.2f %% loud, %.3f %% quiet)", names[k], 100.0 * loud, 100.0 * quiet));

        // nothing folds back: 7 kHz driven hard, the first products that land below 20 kHz are at 2 and 5 kHz
        const auto hot = run (kind, tone (7000.0, 4.0));
        const double whole = toneLevel (hot, 7000.0, fs);
        double folded = 0.0;
        for (double hz : { 1000.0, 2000.0, 3000.0, 4000.0, 5000.0, 6000.0, 9000.0, 11000.0, 12000.0, 16000.0 }) folded = std::max (folded, toneLevel (hot, hz, fs) / whole);
        check (toDb (folded) < -40.0, fmt ("%s: folds back %.1f dB", names[k], toDb (folded)));

        // block sizes don't matter, silence is silence, nonsense does not blow up
        auto noise = tone (330.0, 1.5);
        std::minstd_rand random (7);
        for (auto& v : noise) v += (float) ((double) random() / 2147483647.0 - 0.5);
        const auto a = run (kind, noise, 64), b = run (kind, noise, 7), one = run (kind, noise, 1);
        double apart = 0.0, peak = 0.0;
        for (size_t i = 0; i < a.size(); ++i) { apart = std::max ({ apart, (double) std::abs (a[i] - b[i]), (double) std::abs (a[i] - one[i]) }); peak = std::max (peak, (double) std::abs (a[i])); }
        check (apart < 2.0e-3, fmt ("%s: the same in any block size (%.6f)", names[k], apart));
        check (peak < 3.0, fmt ("%s: bounded (%.2f)", names[k], peak));
        noise.resize (noise.size() + 96000, 0.0f);
        const auto after = run (kind, noise);
        check (std::abs (after.back()) < 1.0e-5f, fmt ("%s: comes to rest (%.8f)", names[k], after.back()));
        const auto silent = run (kind, std::vector<float> (4800, 0.0f));
        check (*std::max_element (silent.begin(), silent.end()) < 1.0e-7f && *std::min_element (silent.begin(), silent.end()) > -1.0e-7f, fmt ("%s: silence stays silent", names[k]));
    }

    // the quiet twin: nothing is left of a quiet signal at any rate, and with drive only what the drive adds
    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (int k = 0; k < 6; ++k)
        {
            double worst = 0.0;
            for (double hz : { 30.0, 100.0, 1000.0, 7000.0, 16000.0 })
            {
                std::vector<float> x ((size_t) (0.3 * rate));
                for (size_t i = 0; i < x.size(); ++i) x[i] = (float) (0.001 * std::sin (6.283185307179586 * hz * (double) i / rate));
                auto y = x;
                Colour c;
                QuietColour q;
                c.prepare (rate); c.reset (kinds[k]);
                q.prepare (rate);
                for (size_t at = 0; at < x.size(); at += 100)
                {
                    c.process (kinds[k], x.data() + at, (int) std::min<size_t> (100, x.size() - at));
                    q.process (kinds[k], y.data() + at, (int) std::min<size_t> (100, x.size() - at));
                }
                for (size_t i = 0; i < x.size(); ++i) worst = std::max (worst, (double) std::abs (x[i] - y[i]) / 0.001);
            }
            check (toDb (worst) < -55.0, fmt ("%s at %.0f Hz: a quiet signal and its twin differ by %.1f dB", names[k], rate, toDb (worst)));
        }

    // tape: loud highs give way, loud mids much less. Tube: the second harmonic grows into the note
    auto loss = [&] (double hz) { return toDb (toneLevel (run (Kind::tape, tone (hz, 0.7)), hz, fs) / 0.7); };
    check (loss (10000.0) < loss (1000.0) - 1.5, fmt ("tape: highs saturate first (10 kHz %.2f dB, 1 kHz %.2f dB)", loss (10000.0), loss (1000.0)));
    const auto note = run (Kind::tube, tone (200.0, 1.2, 48000));
    auto second = [&] (size_t from) { std::vector<float> part (note.begin() + (long) from, note.begin() + (long) from + 960); part.insert (part.end(), part.begin(), part.end()); return toneLevel (part, 400.0, fs) / toneLevel (part, 200.0, fs); };
    check (std::abs (toDb (second (0) / second (24000))) > 1.0, fmt ("tube: the second harmonic moves (%.1f dB at first, %.1f dB later)", toDb (second (0)), toDb (second (24000))));
}

//==============================================================================
/** Typed values, as a host's own text entry gives them to the parsers. */
static void testParsers()
{
    std::printf ("\n[Parsers] typed values\n");
    using namespace st::params;
    struct Case { const char* text; float expected; };
    auto all = [] (const char* name, auto&& parse, std::initializer_list<Case> cases)
    {
        for (const auto& c : cases)
        {
            const float v = parse (juce::String::fromUTF8 (c.text));
            check (std::abs (v - c.expected) <= std::max (0.001f, std::abs (c.expected) * 1.0e-4f), fmt ("%s, \"%s\": %g, expected %g", name, c.text, v, c.expected));
        }
    };
    // a comma before three digits groups in plain Hz and ms, but not after a 0, in kHz or in seconds
    all ("Hz", parseHz, { { "1,5 kHz", 1500.0f }, { "1,234 kHz", 1234.0f }, { "0,125 kHz", 125.0f }, { "1,200 Hz", 1200.0f }, { "12,500", 12500.0f }, { "0,125", 0.125f },
                          { "440,5 Hz", 440.5f }, { "1,250.5", 1250.5f }, { "1.250,5", 1250.5f }, { "1.5k", 1500.0f }, { "1.5 kHz", 1500.0f }, { "250", 250.0f }, { "2k", 2000.0f },
                          { "A4", 440.0f }, { "C#3+13", 139.636f }, { "Bb2-20", 115.202f }, { "A4+12,5", 443.188f } });
    all ("dB", parseDb, { { "-3,5", -3.5f }, { "3,5", 3.5f }, { "-3,5 dB", -3.5f }, { "\xe2\x88\x92" "7,5", -7.5f }, { "1,234", 1.234f }, { "0,5x", -6.0206f }, { "50,0%", -6.0206f },
                          { "-6", -6.0f }, { "+3.5 dB", 3.5f }, { "2x", 6.0206f }, { "50%", -6.0206f }, { "-inf", -100.0f }, { "-inf dB", -100.0f } });

    auto of = [] (const juce::AudioParameterFloatAttributes& a) { return a.getValueFromStringFunction(); };
    all ("percent", of (percentAttributes (true)), { { "12,5", 12.5f }, { "-12,5%", -12.5f }, { "+7.5 %", 7.5f }, { "50%", 50.0f } });
    all ("ms", of (msAttributes()), { { "12,5", 12.5f }, { "1,200 ms", 1200.0f }, { "0,125 ms", 0.125f }, { "1,5 s", 1500.0f }, { "1,250 s", 1250.0f }, { "1.5 s", 1500.0f }, { "20 ms", 20.0f } });
    all ("ratio", of (ratioAttributes()), { { "2,5:1", 2.5f }, { "2,5", 2.5f }, { "4.5:1", 4.5f }, { "8", 8.0f }, { "inf", 100.0f } });
}

/** The spectrum analyser against the plain way to write it down, with a level in dB for every bin. */
struct PlainSpectrum
{
    PlainSpectrum (st::SpectrumAnalyzerOptions options, double rate, const std::vector<float>& frequencies)
        : o (options), sr (rate), freqs (frequencies), fft (o.fftOrder), size (1 << o.fftOrder), window ((size_t) size), levels (freqs.size(), o.floorDb)
    {
        juce::dsp::WindowingFunction<float>::fillWindowingTables (window.data(), (size_t) size, juce::dsp::WindowingFunction<float>::blackmanHarris, false);
    }

    /** `newest`: the newest `size` samples. */
    void update (const float* newest, double seconds)
    {
        std::vector<float> data ((size_t) size * 2, 0.0f);
        for (int i = 0; i < size; ++i) data[(size_t) i] = newest[i] * window[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (data.data(), true);
        const int bins = size / 2 + 1, n = (int) freqs.size();
        std::vector<float> db ((size_t) bins), targets ((size_t) n);
        for (int b = 0; b < bins; ++b)
            db[(size_t) b] = juce::Decibels::gainToDecibels (data[(size_t) b] * 2.0f / ((float) size * 0.35875f), o.floorDb);
        const float binHz = (float) (sr / size);
        for (int i = 0; i < n; ++i)
        {
            const float f = freqs[(size_t) i];
            const float lo = (i > 0 ? std::sqrt (f * freqs[(size_t) i - 1]) : f) / binHz, hi = (i < n - 1 ? std::sqrt (f * freqs[(size_t) i + 1]) : f) / binHz;
            float v;
            if (hi - lo < 1.0f)
            {
                const float pos = juce::jlimit (0.0f, (float) (bins - 2), f / binHz);
                const int b = (int) pos;
                v = db[(size_t) b] + (db[(size_t) b + 1] - db[(size_t) b]) * (pos - (float) b);
            }
            else
            {
                const int b0 = juce::jlimit (0, bins - 1, (int) std::ceil (lo)), b1 = juce::jlimit (b0, bins - 1, (int) std::floor (hi));
                double power = 0.0;
                for (int b = b0; b <= b1; ++b) power += std::pow (10.0, db[(size_t) b] * 0.1);
                v = (float) (10.0 * std::log10 (juce::jmax (1.0e-14, power / (b1 - b0 + 1))));
            }
            if (f > sr * 0.5) v = o.floorDb;
            targets[(size_t) i] = v + o.slopeDbPerOct * std::log2 (f / 1000.0f);
        }
        for (int pass = 0; pass < o.smoothingPasses; ++pass)
        {
            float before = targets[0];
            for (int i = 1; i < n - 1; ++i)
            {
                const float now = targets[(size_t) i];
                targets[(size_t) i] = 0.25f * before + 0.5f * now + 0.25f * targets[(size_t) i + 1];
                before = now;
            }
        }
        const float fall = (float) (o.releaseDbPerSec * seconds);
        const float rise = 1.0f - std::pow (1.0f - o.attack, (float) juce::jmax (0.25, seconds * 60.0));
        for (int i = 0; i < n; ++i)
        {
            auto& l = levels[(size_t) i];
            l = targets[(size_t) i] > l ? l + (targets[(size_t) i] - l) * rise : juce::jmax (targets[(size_t) i], l - fall);
        }
    }

    st::SpectrumAnalyzerOptions o;
    double sr;
    std::vector<float> freqs;
    juce::dsp::FFT fft;
    int size;
    std::vector<float> window, levels;
};

static void testSpectrumAnalyzer()
{
    std::printf ("Spectrum analyser\n");

    for (int order : { 11, 12, 13, 14 })
        for (double sr : { 44100.0, 96000.0 })
            for (bool tap : { false, true })
            {
                st::AnalyzerSource source;
                source.prepare (sr);
                st::SpectrumAnalyzerOptions o;
                o.fftOrder = order;
                o.nonConsuming = tap;
                st::SpectrumAnalyzer analyzer (source, o);
                std::vector<float> freqs;
                for (int i = 0; i < analyzer.getNumPoints(); ++i) freqs.push_back (analyzer.getFrequencyForPoint (i));
                PlainSpectrum plain (o, sr, freqs);

                // noise and tones, a very quiet stretch, silence, and music again
                const int frames = 90, size = 1 << order;
                std::vector<float> all ((size_t) size, 0.0f);
                std::mt19937 rng (7);
                std::uniform_real_distribution<float> any (-1.0f, 1.0f);
                double e = 0.0, t = 0.0;
                for (int frame = 0; frame < frames; ++frame)
                {
                    const int n = 700 + (frame * 137) % 900;
                    const float gain = frame < 30 ? 0.3f : (frame < 45 ? 1.0e-5f : (frame < 70 ? 0.0f : 0.5f));
                    std::vector<float> block ((size_t) n);
                    for (auto& x : block)
                    {
                        x = gain * (0.2f * any (rng) + 0.5f * (float) std::sin (t * 60.0) + 0.2f * (float) std::sin (t * 9000.0));
                        t += 1.0 / sr * juce::MathConstants<double>::twoPi;
                    }
                    const float* channel[] = { block.data() };
                    source.push (channel, 1, n);
                    all.insert (all.end(), block.begin(), block.end());
                    analyzer.update (1.0 / 60.0);
                    plain.update (all.data() + all.size() - (size_t) size, 1.0 / 60.0);
                    for (size_t i = 0; i < freqs.size(); ++i) e = std::max (e, (double) std::abs (plain.levels[i] - analyzer.getLevelsDb()[i]));
                }
                check (e < 0.02, fmt ("levels as written down plainly (order %d, %.0f Hz, error %.4f dB)", order, sr, e));
            }

    // Says "nothing to draw" with silence, with a steady picture and with what lies below the display.
    st::AnalyzerSource source;
    source.prepare (48000.0);
    st::SpectrumAnalyzerOptions o;
    st::SpectrumAnalyzer analyzer (source, o);
    std::vector<float> block (800, 0.0f);
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> any (-1.0f, 1.0f);
    auto frame = [&] (float gain)
    {
        for (auto& x : block) x = gain * any (rng);
        const float* channel[] = { block.data() };
        source.push (channel, 1, (int) block.size());
        return analyzer.update (1.0 / 60.0);
    };
    int drawn = 0;
    for (int i = 0; i < 60; ++i) drawn += frame (0.1f) ? 1 : 0;
    check (drawn == 60, fmt ("noise is drawn in every frame (%d of 60)", drawn));
    for (int i = 0; i < 600; ++i) frame (0.0f);
    drawn = 0;
    for (int i = 0; i < 60; ++i) drawn += frame (0.0f) ? 1 : 0;
    check (drawn == 0, fmt ("silence is not drawn again and again (%d of 60)", drawn));
    check (frame (0.1f), "sound after silence is drawn at once");
    analyzer.setLowestShownDb (-60.0f);
    for (int i = 0; i < 600; ++i) frame (1.0e-5f);
    drawn = 0;
    for (int i = 0; i < 60; ++i) drawn += frame (1.0e-5f) ? 1 : 0;
    check (drawn == 0, fmt ("noise below the display is not drawn (%d of 60)", drawn));
    drawn = 0;
    for (int i = 0; i < 60; ++i) drawn += frame (0.5f) ? 1 : 0;   // (the window lets the first few frames in slowly)
    check (drawn > 50, fmt ("sound above the bottom of the display is (%d of 60)", drawn));

    // createOutline() runs along the line createPath() draws (heights between the two, every tenth of a pixel).
    const juce::Rectangle<float> area (10.0f, 20.0f, 1100.0f, 420.0f);
    std::vector<juce::Point<float>> outline, path;
    double apart = 0.0;
    size_t most = 0;
    for (int i = 0; i < 40; ++i)
    {
        frame (i % 7 == 0 ? 1.0e-4f : 0.5f);
        analyzer.createOutline (area, -90.0f, 0.0f, 10.0f, 30000.0f, outline);
        path.clear();
        const auto drawnPath = analyzer.createPath (area, -90.0f, 0.0f, 10.0f, 30000.0f, false);   // (the iterator only refers to it)
        for (juce::PathFlatteningIterator it (drawnPath, {}, 0.02f); it.next();)
        {
            if (path.empty()) path.push_back ({ it.x1, it.y1 });
            path.push_back ({ it.x2, it.y2 });
        }
        most = std::max (most, outline.size());
        auto heightAt = [] (const std::vector<juce::Point<float>>& line, float x)
        {
            const auto next = std::upper_bound (line.begin(), line.end(), x, [] (float v, juce::Point<float> p) { return v < p.x; });
            if (next == line.begin() || next == line.end()) return next == line.begin() ? line.front().y : line.back().y;
            const auto a = *(next - 1), b = *next;
            return a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
        };
        for (float x = area.getX() + 1.0f; x < area.getRight() - 1.0f; x += 0.1f) apart = std::max (apart, (double) std::abs (heightAt (outline, x) - heightAt (path, x)));
    }
    check (apart < 0.3, fmt ("the outline lies on the path (at most %.3f pixels apart, %d points)", apart, (int) most));

    std::vector<juce::Point<float>> line { { 0.0f, 5.0f }, { 1.0f, 5.05f }, { 2.0f, 4.95f }, { 3.0f, 9.0f }, { 4.0f, 13.0f }, { 5.0f, 17.1f } };
    st::SpectrumAnalyzer::thinOut (line, 0.2f);
    std::vector<juce::Point<float>> steep { { 0.0f, 0.0f }, { 0.0f, 900.0f }, { 0.0f, 0.0f }, { 0.0f, 900.0f } };
    st::SpectrumAnalyzer::thinOut (steep, 0.2f);
    check (steep.size() <= 4 && steep.back().y == 900.0f, "points right above each other are no problem");
    check (line.size() == 3 && line[0].x == 0.0f && line[1].x == 2.0f && line[2].x == 5.0f, fmt ("a line keeps its ends and corners (%d points)", (int) line.size()));
}

/** Measured make-up gain: finds a known gain, stays calm, sleeps through silence, and goes on from what it has learned. */
static void testLoudnessMatch()
{
    std::printf ("\n[LoudnessMatch]\n");
    constexpr int block = 64;
    struct Run
    {
        LoudnessMatch match;
        double fs = 48000.0;
        int clock = 0, channels = 2;
        std::mt19937 rng { 5 };
        explicit Run (double rate = 48000.0, int ch = 2) : fs (rate), channels (ch) { match.prepare (fs); }

        /** Plays `seconds` of in (time) -> sample and after (sample, time) -> processed; returns the lowest and highest gain. */
        std::pair<float, float> play (double seconds, const std::function<float (double)>& in, const std::function<float (float, double)>& after)
        {
            float lo = 1000.0f, hi = -1000.0f;
            std::vector<float> a[2], b[2];
            for (int c = 0; c < 2; ++c) { a[c].resize (block); b[c].resize (block); }
            const float* before[] { a[0].data(), a[1].data() };
            const float* wet[] { b[0].data(), b[1].data() };
            for (const int end = clock + (int) (seconds * fs); clock < end; clock += block)
            {
                for (int i = 0; i < block; ++i)
                {
                    const double t = (clock + i) / fs;
                    for (int c = 0; c < channels; ++c)
                    {
                        a[c][(size_t) i] = in (t);
                        b[c][(size_t) i] = after (a[c][(size_t) i], t);
                    }
                }
                match.measure (before, wet, channels, block);
                lo = std::min (lo, match.getGainDb());
                hi = std::max (hi, match.getGainDb());
            }
            return { lo, hi };
        }
        float noise() { return std::uniform_real_distribution<float> (-1.0f, 1.0f) (rng); }
    };

    for (double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        Run r (rate, 1);
        r.play (1.0, [] (double t) { return std::sin ((float) (std::fmod (t * 997.0, 1.0) * kTwoPi)); }, [] (float x, double) { return 0.5f * x; });
        check (std::abs (r.match.getLearned().levelDb + 3.01f) < 0.05f, fmt ("a full-scale 997 Hz sine has -3.01 LUFS at %.0f Hz (%.3f)", rate, r.match.getLearned().levelDb));
        check (std::abs (r.match.getGainDb() - 6.02f) < 0.01f, fmt ("half as high needs 6.02 dB (%.3f)", r.match.getGainDb()));
    }

    // drums: what is above -12 dBFS loses two thirds; the gain is right after three seconds and then stands still over the bars
    auto drums = [] (Run& r) { return [&r] (double t) { const double beat = std::fmod (t, 0.5); return (float) (std::exp (-beat * 14.0) * 0.8 * std::sin (kTwoPi * 90.0 * beat) + 0.3 * std::exp (-std::fmod (t, 0.25) * 30.0) * r.noise()); }; };
    auto squash = [] (float x, double) { const float a = std::abs (x); return a < 0.25f ? x : std::copysign (0.25f + (a - 0.25f) / 3.0f, x); };
    {
        Run r;
        r.play (3.0, drums (r), squash);
        const float early = r.match.getGainDb();
        r.play (17.0, drums (r), squash);
        const float late = r.match.getGainDb();
        const auto [lo, hi] = r.play (2.0, drums (r), squash);
        check (late > 2.0f && std::abs (early - late) < 0.3f, fmt ("drums: settled after 3 s (%.2f dB, later %.2f)", early, late));
        check (hi - lo < 0.1f, fmt ("drums: moves by %.3f dB within a bar", hi - lo));

        // silence and a noise floor change nothing
        r.play (20.0, [&r] (double) { return 0.0003f * r.noise(); }, [] (float x, double) { return x; });
        check (std::abs (r.match.getGainDb() - late) < 0.1f, "a long pause changes nothing");

        // a control moves: right at once, and trusted less than a measurement
        const float before = r.match.getGainDb();
        r.match.expect (-4.0f);
        check (std::abs (r.match.getGainDb() - before - 4.0f) < 0.001f && r.match.getLearned().seconds < 2.0f, "what is foreseen counts at once");
        r.play (3.0, drums (r), [] (float x, double) { return 0.4f * x; });
        check (std::abs (r.match.getGainDb() - 7.96f) < 0.4f, fmt ("and is mended by what is heard (%.2f dB, should be 7.96)", r.match.getGainDb()));
    }

    // a control that swings (automation) costs what it has learned once, not with every step; one that goes far costs all of it
    {
        Run r;
        r.play (10.0, drums (r), squash);
        const float knew = r.match.getLearned().seconds;
        for (int i = 0; i < 400; ++i) r.match.expect (i / 20 % 2 == 0 ? 0.05f : -0.05f);
        check (r.match.getLearned().seconds > 0.45f * knew, fmt ("1 dB to and fro ten times leaves %.1f of ", r.match.getLearned().seconds) + fmt ("%.1f s", knew));
        for (int i = 0; i < 200; ++i) r.match.expect (0.05f);
        check (r.match.getLearned().seconds < 0.6f, fmt ("10 dB in small steps leave %.1f s", r.match.getLearned().seconds));
    }

    // a loud part counts at once, a quiet one after a while
    {
        auto at = [] (Run& r, float level) { return [&r, level] (double) { return level * r.noise(); }; };
        auto loudIsHalved = [] (float x, double) { return std::abs (x) > 0.1f ? 0.5f * x : x; };
        Run r;
        r.play (8.0, at (r, 0.09f), loudIsHalved);
        check (std::abs (r.match.getGainDb()) < 0.05f, "a quiet part that nothing happens to needs nothing");
        r.play (2.0, at (r, 0.8f), loudIsHalved);
        check (r.match.getGainDb() > 5.0f, fmt ("the loud part after it has its gain within two seconds (%.2f dB)", r.match.getGainDb()));
        r.play (1.0, at (r, 0.09f), loudIsHalved);
        check (r.match.getGainDb() > 5.0f, fmt ("a short quiet moment leaves it (%.2f dB)", r.match.getGainDb()));
        r.play (25.0, at (r, 0.09f), loudIsHalved);
        check (r.match.getGainDb() < 1.0f, fmt ("a long quiet part comes into its own (%.2f dB)", r.match.getGainDb()));
    }

    // a bang of a third of a second, 40 dB over the music, leaves the music its level; after five seconds of it the gain is soon back
    for (const double length : { 0.3, 5.0 })
    {
        auto at = [] (Run& r, float level) { return [&r, level] (double) { return level * r.noise(); }; };
        auto limited = [] (float x, double) { return std::clamp (x, -0.25f, 0.25f); };
        Run r;
        r.play (10.0, at (r, 0.2f), limited);
        r.play (length, at (r, 20.0f), limited);
        const float after = r.play (length < 1.0 ? 10.0 : 7.0, at (r, 0.2f), limited).second, end = r.match.getGainDb();
        check (std::abs (end) < 1.0f && (length > 1.0 || after < 6.0f), fmt ("after %.1f s of a fault the gain is %.2f dB at the most", length, after) + fmt (" and %.2f dB in the end (0 is right)", end));
    }

    // what it has learned is where another one begins, and both of those do the same
    {
        Run first;
        first.play (6.0, drums (first), squash);
        const auto known = first.match.getLearned();
        Run a, b;
        a.match.start (known);
        b.play (1.0, drums (b), [] (float x, double) { return 3.0f * x; });
        b = Run();
        b.match.start (known);
        check (std::abs (a.match.getGainDb() - known.gainDb) < 0.001f, "begins with the gain it is given");
        bool same = true;
        float furthest = 0.0f;
        for (int i = 0; i < 40; ++i)
        {
            a.play (0.1, drums (a), squash);
            b.play (0.1, drums (b), squash);
            same = same && a.match.getGainDb() == b.match.getGainDb();
            furthest = std::max (furthest, std::abs (a.match.getGainDb() - known.gainDb));
        }
        check (same, "two renders from there are the same");
        check (furthest < 0.15f, fmt ("and stay there (%.3f dB away at most)", furthest));
    }

    // levels through a curve: everything at -10 dB, and spread around it
    {
        LevelSpread s;
        for (int i = 0; i < 2000; ++i) s.add (i % 2 == 0 ? -14.0f : -6.0f, 1.0f, 0.999f);
        check (std::abs (s.middle + 10.0f) < 0.1f && std::abs (std::sqrt (s.variance) - 4.0f) < 0.1f, fmt ("levels: middle %.2f, spread %.2f", s.middle, std::sqrt (s.variance)));
        check (std::abs (s.through ([] (float) { return -3.0f; }) + 3.0f) < 0.01f, "the same gain everywhere is that gain");
        const float half = s.through ([] (float db) { return std::min (0.0f, 0.5f * (-10.0f - db)); });
        check (half < -0.4f && half > -2.0f, fmt ("a curve from the middle on takes some (%.2f dB)", half));

        // a fault counts like loud music, and is forgotten like that
        {
            auto f = s;
            for (int i = 0; i < 200; ++i) f.add (590.0f, std::numeric_limits<float>::infinity(), 0.999f, -60.0f);
            for (int i = 0; i < 8000; ++i) f.add (-10.0f, 1.0f, 0.999f, -3.0f);
            check (std::abs (f.middle + 10.0f) < 0.2f && std::abs (f.reachAt (-12.0f, 0.5f) - 0.25f) < 0.01f, fmt ("a fault is forgotten (middle %.2f)", f.middle));
        }

        // how much of a curve is reached: a guess first, then what there was
        check (std::abs (s.reachAt (-12.0f, 0.6f) - 0.6f) < 0.001f, "nothing heard yet: the guess");
        for (int i = 0; i < 2000; ++i) s.add (-10.0f, 1.0f, 0.999f, -4.0f);
        check (std::abs (s.reachAt (-12.0f, 0.6f) - 0.333f) < 0.01f && std::abs (s.reachAt (0.0f, 0.6f) - 0.6f) < 0.001f, fmt ("a third of it (%.3f); a curve that asks for nothing says nothing", s.reachAt (-12.0f, 0.6f)));
        s.move (-6.0f, 0.333f, -2.0f, 0.5f);
        check (std::abs (s.middle + 16.0f) < 0.2f && std::abs (s.reachAt (-6.0f, 0.6f) - 0.333f) < 0.02f, "a control moves the levels, and the share stays");
        check (LevelSpread::reachFor (1.0f) > 0.85f && LevelSpread::reachFor (100.0f) < 0.45f, "a slow attack reaches less");
    }

    // the same from a detector's history: a steady level is followed all the way, hits only as far as the attack gets
    {
        auto squeeze = [] (float db) { return std::min (0.0f, -0.9f * (db + 40.0f)); };
        auto reach = [&] (bool hits, float attackMs, int silentFrames = 0, bool feedback = false)
        {
            auto history = std::make_unique<st::LevelHistory>();
            LevelSpread s;
            for (int i = 0; i < 1000; ++i)
            {
                const float level = hits ? -6.0f - 0.8f * (float) (i % 125) : -10.0f;
                history->push ({ level, level, 0.0f, level });
                s.add (level, dbToGain (2.0f * level), 0.9995f);
            }
            for (int i = 0; i < silentFrames; ++i) history->push ({});
            return s.reachIn (*history, 0, squeeze, attackMs, 100.0f, feedback);
        };
        const float steady = reach (false, 10.0f), quick = reach (true, 1.0f), slow = reach (true, 30.0f);
        check (steady > 0.85f && quick > 0.75f && slow < 0.6f && slow > 0.2f, fmt ("history: %.2f of it for a steady level, ", steady) + fmt ("%.2f and %.2f for hits with 1 and 30 ms", quick, slow));
        check (std::abs (reach (true, 30.0f, 2000) - slow) < 1.0e-6f, "a pause after it changes nothing");
        check (reach (true, 30.0f, 0, true) > slow, "one that hears itself gets further");
        st::LevelHistory history;
        LevelSpread s;
        check (juce::exactlyEqual (s.reachIn (history, 0, squeeze, 10.0f, 100.0f), 0.0f), "nothing heard: no answer");
        for (int i = 0; i < 1000; ++i) history.push ({ -10.0f, -10.0f, 0.0f, -10.0f });
        s.middle = -10.0f;
        check (juce::exactlyEqual (s.reachIn (history, history.getWritten() - 50, squeeze, 10.0f, 100.0f), 0.0f), "nor from too little");
        check (juce::exactlyEqual (s.reachIn (history, 0, [] (float) { return 0.0f; }, 10.0f, 100.0f), 0.0f), "nor for a curve that does nothing");
        s.middle = -50.0f;
        check (juce::exactlyEqual (s.reachIn (history, 0, squeeze, 10.0f, 100.0f), 0.0f), "levels that have moved are where they are now");
    }

    // what a large change lets through on its way counts for little
    {
        float gain[2] {};
        for (const bool waits : { false, true })
        {
            Run r;
            auto noise = [&r] (double) { return 0.3f * r.noise(); };
            r.play (8.0, noise, [] (float x, double) { return x; });
            r.match.expect (-20.0f, 0.0f, waits ? 0.4f : 0.0f);
            r.play (0.3, noise, [] (float x, double) { return x; });
            r.play (1.0, noise, [] (float x, double) { return 0.1f * x; });
            gain[waits ? 1 : 0] = r.match.getGainDb();
        }
        check (gain[0] < 12.0f && std::abs (gain[1] - 20.0f) < 1.0f, fmt ("20 dB that need 0.3 s: %.2f dB a second later, without waiting %.2f", gain[1], gain[0]));

        // but a control under automation never stops it from learning
        Run r;
        auto noise = [&r] (double) { return 0.3f * r.noise(); };
        r.play (5.0, noise, [] (float x, double) { return x; });
        for (int i = 0; i < 1000; ++i)
        {
            r.match.expect (i % 2 == 0 ? 0.01f : -0.01f, 0.01f, 0.6f);
            r.play (0.01, noise, [] (float x, double) { return 0.5f * x; });
        }
        check (std::abs (r.match.getGainDb() - 6.02f) < 0.5f, fmt ("half the level while something is automated: %.2f dB", r.match.getGainDb()));
    }
}

/** A sung note (harmonics of f) of `seconds` at a level in dB, appended to x. */
static void sing (std::vector<float>& x, double fs, double seconds, double levelDb, double f = 220.0)
{
    std::vector<double> note ((size_t) (seconds * fs));
    double power = 0.0;
    for (size_t i = 0; i < note.size(); ++i)
    {
        const double t = (double) i / fs;
        for (int k = 1; k <= 12; ++k) note[i] += std::sin (kTwoPi * f * k * t) / (k * k);
        power += note[i] * note[i];
    }
    const double scale = std::pow (10.0, levelDb / 20.0) * std::sqrt (0.5) / std::sqrt (power / (double) note.size());
    for (size_t i = 0; i < note.size(); ++i)
        x.push_back ((float) (note[i] * scale * std::min (1.0, std::min ((double) i, (double) (note.size() - i)) / (0.01 * fs))));
}

static void breathe (std::vector<float>& x, double fs, double seconds, double levelDb)
{
    std::mt19937 rng (3);
    std::normal_distribution<float> noise;
    Biquad hp;
    hp.prepare (1);
    hp.setParameters (BiquadType::highPass, fs, 2500.0, 0.7);
    std::vector<float> air ((size_t) (seconds * fs));
    double power = 0.0;
    for (auto& v : air) { v = hp.processSample (0, noise (rng)); power += v * v; }
    const float scale = (float) (std::pow (10.0, levelDb / 20.0) * std::sqrt (0.5) / std::sqrt (power / (double) air.size()));
    for (size_t i = 0; i < air.size(); ++i) x.push_back (air[i] * scale * (float) std::min (1.0, std::min ((double) i, (double) (air.size() - i)) / (0.03 * fs)));
}

static void testLevelRider()
{
    std::printf ("LevelRider\n");
    auto rest = [] (std::vector<float>& x, double fs, double seconds) { x.insert (x.end(), (size_t) (seconds * fs), 0.0f); };
    auto run = [] (const std::vector<float>& x, double fs, const LevelRiderSettings& s, int block = 64)
    {
        LevelRider r;
        r.prepare (fs);
        r.setSettings (s);
        std::vector<float> g (x.size());
        for (size_t i = 0; i < x.size(); i += (size_t) block) r.process (x.data() + i, nullptr, g.data() + i, (int) std::min ((size_t) block, x.size() - i));
        return g;
    };
    auto at = [] (const std::vector<float>& g, double fs, double t) { return toDb (g[std::min (g.size() - 1, (size_t) (t * fs))]); };

    for (double fs : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        LevelRiderSettings s;
        std::vector<float> x;
        for (double db : { -22.0, -13.0, -18.0, -35.0, -5.0 }) { sing (x, fs, 1.5, db); rest (x, fs, 0.5); }
        const auto g = run (x, fs, s);
        const double want[] = { 4.0, -5.0, 0.0, 6.0, -8.0 };
        for (int i = 0; i < 5; ++i) check (std::abs (at (g, fs, 2.0 * i + 1.3) - want[i]) < 0.35, fmt ("%g Hz: note %d is ridden by %+.2f dB (%+.1f)", fs, i, at (g, fs, 2.0 * i + 1.3), want[i]));
        check (std::abs (at (g, fs, 2.25) + 5.0) < 1.2, fmt ("%g Hz: a phrase is caught within a quarter of a second (%+.2f dB)", fs, at (g, fs, 2.25)));
        double lo = 0.0, hi = 0.0, jump = 0.0;
        for (size_t i = 0; i < g.size(); ++i) { lo = std::min (lo, toDb (g[i])); hi = std::max (hi, toDb (g[i])); if (i > 0) jump = std::max (jump, std::abs ((double) g[i] - g[i - 1])); }
        check (lo > -8.01 && hi < 6.01, fmt ("%g Hz: within its range (%.2f .. %.2f dB)", fs, lo, hi));
        check (jump < 0.002 * 48000.0 / fs, fmt ("%g Hz: no jumps (%.5f)", fs, jump));
    }

    const double fs = 48000.0;
    {
        // broken samples do no harm, and the next phrase is ridden as ever
        LevelRiderSettings s;
        std::vector<float> x;
        sing (x, fs, 1.5, -22.0);
        x[30000] = std::numeric_limits<float>::quiet_NaN();
        x[40000] = std::numeric_limits<float>::infinity();
        rest (x, fs, 0.5);
        sing (x, fs, 1.5, -13.0);
        const auto g = run (x, fs, s);
        bool finite = true;
        for (float v : g) finite = finite && std::isfinite (v);
        check (finite && std::abs (at (g, fs, 3.3) + 5.0) < 0.35, fmt ("after NaN and Inf it still rides (%+.2f dB)", at (g, fs, 3.3)));
    }
    LevelRiderSettings s;
    {
        std::vector<float> x;
        for (double db : { -24.0, -12.0 }) { sing (x, fs, 0.9, db); rest (x, fs, 0.4); }
        const auto a = run (x, fs, s, 64);
        bool same = true;
        for (int block : { 1, 7, 333, 2048 }) same &= run (x, fs, s, block) == a;
        check (same, "the block size makes no difference");
    }
    {
        // accents inside a phrase stay
        std::vector<float> x;
        for (int i = 0; i < 12; ++i) sing (x, fs, 0.12, i % 2 == 0 ? -16.0 : -21.0);
        const auto g = run (x, fs, s);
        double lo = 99.0, hi = -99.0;
        for (double t = 0.7; t < 1.4; t += 0.001) { lo = std::min (lo, at (g, fs, t)); hi = std::max (hi, at (g, fs, t)); }
        check (hi - lo < 1.0, fmt ("syllables 5 dB apart keep their accents (the ride moves by %.2f dB)", hi - lo));
    }
    {
        std::vector<float> x;
        sing (x, fs, 1.5, -24.0);
        rest (x, fs, 0.05);
        breathe (x, fs, 0.45, -38.0);
        rest (x, fs, 0.05);
        sing (x, fs, 1.5, -24.0);
        check (at (run (x, fs, s), fs, 1.9) < 0.5, fmt ("a breath is not lifted (%+.2f dB)", at (run (x, fs, s), fs, 1.9)));
        check (std::abs (at (run (x, fs, s), fs, 3.0) - 6.0) < 0.3, "what comes after it is");
        auto t = s;
        t.leaveBreaths = false;
        check (at (run (x, fs, t), fs, 1.9) > 5.0, fmt ("unless breaths are ridden, too (%+.2f dB)", at (run (x, fs, t), fs, 1.9)));
    }
    {
        // an s inside a phrase holds the fader
        std::vector<float> x;
        sing (x, fs, 1.5, -22.0);
        breathe (x, fs, 0.12, -20.0);
        sing (x, fs, 1.0, -22.0);
        const auto g = run (x, fs, s);
        check (std::abs (at (g, fs, 1.6) - at (g, fs, 1.45)) < 0.5, fmt ("an s leaves the ride alone (%+.2f, %+.2f dB)", at (g, fs, 1.45), at (g, fs, 1.6)));
    }
    {
        std::vector<float> x;
        sing (x, fs, 1.5, -24.0);
        rest (x, fs, 3.0);
        auto t = s;
        t.holdMs = 800.0f;
        const auto g = run (x, fs, t);
        check (at (g, fs, 2.2) > 5.7, fmt ("the hold holds (%+.2f dB)", at (g, fs, 2.2)));
        check (at (g, fs, 4.4) < 0.5, fmt ("and then lets go (%+.2f dB)", at (g, fs, 4.4)));
    }
    {
        // room noise is not ridden, at the highest sensitivity it is
        std::vector<float> x;
        sing (x, fs, 3.0, -52.0, 150.0);
        check (std::abs (at (run (x, fs, s), fs, 2.9)) < 0.01, "far below the target nothing moves");
        auto t = s;
        t.sensitivity = 1.0f;
        check (at (run (x, fs, t), fs, 2.9) > 5.5, "with more sensitivity it does");
    }
    {
        std::vector<float> x;
        sing (x, fs, 2.0, -24.0);
        auto slow = s, quick = s;
        slow.speedMs = 1500.0f;
        quick.speedMs = 40.0f;
        check (at (run (x, fs, quick), fs, 0.12) > 5.0 && at (run (x, fs, slow), fs, 0.12) < 2.5, "the speed makes it quick or slow");
        LevelRider r;
        r.prepare (fs);
        r.setTargetShiftDb (-3.0f);
        std::vector<float> g (x.size());
        r.process (x.data(), x.data(), g.data(), (int) x.size());
        check (std::abs (at (g, fs, 1.9) - 3.0) < 0.3, "the target can be moved");
    }
}

/** Without arguments all of it; with names (see below) only those parts, so that several runs can share the work. */
int main (int argc, char** argv)
{
    const auto t0 = std::chrono::steady_clock::now();
    juce::ScopedNoDenormals noDenormals;

    struct Part { const char* name; void (*run)(); };
    const Part parts[] = {
        { "filtersAndUtils", testFiltersAndUtils },
        { "crossoverImpulse", testCrossoverImpulse },
        { "crossoverSweep", testCrossoverSweep },
        { "compressor", testCompressor },
        { "levelRider", testLevelRider },
        { "oversampler", testOversampler },
        { "eqDesign", testEqDesign },
        { "eqStability", testEqStability },
        { "eqNearNyquist", testEqNearNyquist },
        { "bellSlopes", testBellSlopes },
        { "slopeChanges", testSlopeChanges },
        { "cutsNeat", [] { testCutsNeat (st::dsp::eq::CutStyle::bilinear); } },
        { "cutsAnalog", [] { testCutsNeat (st::dsp::eq::CutStyle::analog); } },
        { "convolver", testConvolver },
        { "stft", testStft },
        { "stftExtras", testStftExtras },
        { "transientShaper", testTransientShaper },
        { "fastForms", testFastForms },
        { "analog", testAnalog },
        { "loudnessMatch", testLoudnessMatch },
        { "spectrumAnalyzer", testSpectrumAnalyzer },
        { "parsers", testParsers },
        { "benchmark", benchmark }
    };
    const std::vector<std::string> wanted (argv + 1, argv + argc);
    for (const auto& name : wanted)
        if (std::none_of (std::begin (parts), std::end (parts), [&] (const Part& p) { return name == p.name; }))
        {
            std::printf ("no part \"%s\"; there are:", name.c_str());
            for (const auto& p : parts) std::printf (" %s", p.name);
            std::printf ("\n");
            return 2;
        }
    for (const auto& p : parts)
        if (wanted.empty() || std::find (wanted.begin(), wanted.end(), p.name) != wanted.end())
            p.run();

    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("\n%d checks, %d failures (%.1f s)\n", gChecks, gFailures, secs);
    return gFailures == 0 ? 0 : 1;
}
