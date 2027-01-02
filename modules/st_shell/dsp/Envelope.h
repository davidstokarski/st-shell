#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace st::dsp
{

/** Attack/release envelope follower (linear domain), per channel, up to kMaxChannels.
    Detector d = lerp(|x|, sqrt(meanSquare), rmsBlend), where meanSquare is a one-pole
    average of x^2 over rmsWindowMs (default 10 ms); the envelope then follows d with
    branching attack / release (same semantics as the compressor's detector).
    All methods except prepare() are real-time safe. Denormals are flushed internally,
    so no ScopedNoDenormals is required at call sites. */
class EnvelopeFollower
{
public:
    static constexpr int kMaxChannels = 8;

    void prepare (double sampleRate, int numChannels) noexcept
    {
        fs = sampleRate > 0.0 ? sampleRate : 44100.0;
        numCh = std::clamp (numChannels, 1, kMaxChannels);
        updateCoeffs();
        reset();
    }

    void reset() noexcept
    {
        env.fill (0.0f);
        msEnv.fill (0.0f);
    }

    void setAttackMs (float ms) noexcept  { attackMs = std::max (0.0f, ms); updateCoeffs(); }
    void setReleaseMs (float ms) noexcept { releaseMs = std::max (0.0f, ms); updateCoeffs(); }
    /** 0 = peak, 1 = RMS, values in between blend the two envelopes. */
    void setRmsBlend (float blend) noexcept { rmsBlend = std::clamp (blend, 0.0f, 1.0f); }
    void setRmsWindowMs (float ms) noexcept { rmsWindowMs = std::max (0.1f, ms); updateCoeffs(); }

    /** Per-sample. Returns the envelope (linear). */
    float processSample (int channel, float x) noexcept
    {
        float& m = msEnv[(size_t) channel];
        m += rmsCoeff * (x * x - m);
        if (m < 1.0e-30f) m = 0.0f;

        const float a = std::abs (x);
        const float d = rmsBlend > 0.0f ? a + rmsBlend * (std::sqrt (m) - a) : a;

        float& e = env[(size_t) channel];
        e += (d > e ? attCoeff : relCoeff) * (d - e);
        if (e < 1.0e-15f) e = 0.0f;
        return e;
    }

    /** Per-block on one channel: runs every sample, returns the envelope at block end. */
    float processBlock (int channel, const float* samples, int numSamples) noexcept
    {
        if (rmsBlend <= 0.0f)
        {
            float e = env[(size_t) channel];
            const float att = attCoeff, rel = relCoeff;
            const float r1 = 1.0f - rel, r2 = r1 * r1, r3 = r2 * r1, r4 = r2 * r2;
            alignas (16) const float weights[4] = { r3 * rel, r2 * rel, r1 * rel, rel };   // (no vector brace-init: Windows)
            const Float4 w = load4 (weights);
            int i = 0;
            for (; i + 4 <= numSamples; i += 4)
            {
                const Float4 a = magnitude (load4 (samples + i));
                if (largest (a) <= e * r3)
                {
                    e = e * r4 + sum (a * w);
                }
                else
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        const float d = lane (a, k);
                        e += (d > e ? att : rel) * (d - e);
                    }
                }
            }
            for (; i < numSamples; ++i)
            {
                const float d = std::abs (samples[i]);
                e += (d > e ? att : rel) * (d - e);
            }
            env[(size_t) channel] = e < 1.0e-15f ? 0.0f : e;
            return env[(size_t) channel];
        }
        for (int i = 0; i < numSamples; ++i)
            processSample (channel, samples[i]);
        return getEnvelope (channel);
    }

    /** The same for channels 0 and 1 together. Returns the higher of their envelopes at block end. */
    float processBlock (const float* left, const float* right, int numSamples) noexcept
    {
        if (rmsBlend <= 0.0f)
        {
            float e0 = env[0], e1 = env[1];
            const float att = attCoeff, rel = relCoeff;
            const float r1 = 1.0f - rel, r2 = r1 * r1, r3 = r2 * r1, r4 = r2 * r2;
            alignas (16) const float weights[4] = { r3 * rel, r2 * rel, r1 * rel, rel };   // (no vector brace-init: Windows)
            const Float4 w = load4 (weights);
            int i = 0;
            for (; i + 4 <= numSamples; i += 4)
            {
                const Float4 a0 = magnitude (load4 (left + i));
                const Float4 a1 = magnitude (load4 (right + i));
                if (largest (a0) <= e0 * r3)
                    e0 = e0 * r4 + sum (a0 * w);
                else
                    for (int k = 0; k < 4; ++k) { const float d = lane (a0, k); e0 += (d > e0 ? att : rel) * (d - e0); }

                if (largest (a1) <= e1 * r3)
                    e1 = e1 * r4 + sum (a1 * w);
                else
                    for (int k = 0; k < 4; ++k) { const float d = lane (a1, k); e1 += (d > e1 ? att : rel) * (d - e1); }
            }
            for (; i < numSamples; ++i)
            {
                const float d0 = std::abs (left[i]), d1 = std::abs (right[i]);
                e0 += (d0 > e0 ? att : rel) * (d0 - e0);
                e1 += (d1 > e1 ? att : rel) * (d1 - e1);
            }
            env[0] = e0 < 1.0e-15f ? 0.0f : e0;
            env[1] = e1 < 1.0e-15f ? 0.0f : e1;
            return std::max (env[0], env[1]);
        }
        float m0 = msEnv[0], m1 = msEnv[1], e0 = env[0], e1 = env[1];
        const float att = attCoeff, rel = relCoeff, rms = rmsCoeff, blend = rmsBlend;
        auto step = [=] (float x, float& m, float& e)
        {
            m += rms * (x * x - m);
            m = m < 1.0e-30f ? 0.0f : m;
            const float a = std::abs (x);
            const float d = a + blend * (std::sqrt (m) - a);
            e += (d > e ? att : rel) * (d - e);
            e = e < 1.0e-15f ? 0.0f : e;
        };
        for (int i = 0; i < numSamples; ++i)
        {
            step (left[i], m0, e0);
            step (right[i], m1, e1);
        }
        msEnv[0] = m0; msEnv[1] = m1;
        env[0] = e0; env[1] = e1;
        return std::max (e0, e1);
    }

    /** Per-block, optionally writing the per-sample envelope into envOut (may be nullptr). */
    void processBlock (int channel, const float* samples, float* envOut, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float e = processSample (channel, samples[i]);
            if (envOut != nullptr)
                envOut[i] = e;
        }
    }

    /** All channels of a buffer; envelope values are read with getEnvelope(). */
    void process (const juce::AudioBuffer<float>& buffer, int numSamples) noexcept
    {
        const int chans = std::min (numCh, buffer.getNumChannels());
        for (int ch = 0; ch < chans; ++ch)
            processBlock (ch, buffer.getReadPointer (ch), numSamples);
    }

    float getEnvelope (int channel) const noexcept { return env[(size_t) channel]; }

    /** Max envelope over channels. */
    float getMaxEnvelope() const noexcept
    {
        float m = 0.0f;
        for (int ch = 0; ch < numCh; ++ch)
            m = std::max (m, getEnvelope (ch));
        return m;
    }

private:
    void updateCoeffs() noexcept
    {
        attCoeff = attackMs  <= 0.0f ? 1.0f : (float) (1.0 - std::exp (-1.0 / (attackMs * 0.001 * fs)));
        relCoeff = releaseMs <= 0.0f ? 1.0f : (float) (1.0 - std::exp (-1.0 / (releaseMs * 0.001 * fs)));
        rmsCoeff = (float) (1.0 - std::exp (-1.0 / (rmsWindowMs * 0.001 * fs)));
    }

    double fs = 44100.0;
    int numCh = 2;
    float attackMs = 10.0f, releaseMs = 100.0f, rmsBlend = 0.0f, rmsWindowMs = 10.0f;
    float attCoeff = 1.0f, relCoeff = 1.0f, rmsCoeff = 1.0f;
    std::array<float, kMaxChannels> env {}, msEnv {};
};

//==============================================================================
/** The attack and the tail of a sound as two amounts, whatever its level: a gain from three followers of the level. One is
    there at once, one comes a window later (between them lies the attack), one lets go late (below it lies the tail). Steady
    sound keeps gain 1. For one band of a signal: setFrequency() makes the windows as long as its periods ask for, so a bass
    band follows its notes, not its waves. Give it the level of the loudest channel. All but prepare() is real-time safe. */
class TransientShaper
{
public:
    static constexpr float kAttackDb = 12.0f, kSustainDb = 9.0f;   // at +/-1

    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate > 0.0 ? sampleRate : 44100.0;
        quick = onePoleCoeff (0.4, fs);
        slowly = onePoleCoeff (350.0, fs);
        glide = onePoleCoeff (0.5, fs);
        setFrequency (1000.0f);
        reset();
    }
    void reset() noexcept { fast = slow = tail = now = 0.0f; settle = 0; }
    /** As reset(), for starting in the middle of a sound: what is there at first was there before, it is no attack. */
    void join() noexcept { reset(); settle = (int) (0.02 * fs); }
    /** Middle (or corner) of the band. */
    void setFrequency (float hz) noexcept
    {
        const double period = 1000.0 / std::max (1.0f, hz);
        late = onePoleCoeff (std::clamp (3.0 * period, 8.0, 40.0), fs);
        down = onePoleCoeff (std::clamp (4.0 * period, 35.0, 120.0), fs);
    }

    /** level: |x| per sample. attack, sustain: -1..1. amount: 0..1 per sample on both (nullptr: 1). */
    void process (const float* level, int n, float attack, float sustain, const float* amount, float* gains) noexcept
    {
        constexpr float floor = 1.0e-4f, ripple = 1.5f, whole = 1.0f / (18.0f - ripple);   // dB: what a steady wave does, and where the amount is reached
        for (int i = 0; i < n; ++i)
        {
            const float x = level[i];
            fast += (x - fast) * (x > fast ? quick : down);
            if (settle > 0) { --settle; slow = tail = fast; }
            slow += (fast - slow) * (fast > slow ? late : down);
            tail += (fast - tail) * (fast > tail ? quick : slowly);
            const float a = fastGainToDb (fast + floor),
                        start = std::clamp ((a - fastGainToDb (slow + floor) - ripple) * whole, 0.0f, 1.0f),
                        rest = std::clamp ((fastGainToDb (tail + floor) - a - ripple) * whole, 0.0f, 1.0f);
            const float goal = attack * kAttackDb * start + sustain * kSustainDb * rest;
            now += ((amount != nullptr ? amount[i] * goal : goal) - now) * glide;
            gains[i] = fastDbToGain (now);
        }
        fast = flushDenormal (fast); slow = flushDenormal (slow); tail = flushDenormal (tail); now = flushDenormal (now);
    }
    /** The gain of the last sample (dB), for displays. */
    float getGainDb() const noexcept { return now; }

private:
    double fs = 44100.0;
    float quick = 1.0f, late = 1.0f, down = 1.0f, slowly = 1.0f, glide = 1.0f;
    float fast = 0.0f, slow = 0.0f, tail = 0.0f, now = 0.0f;
    int settle = 0;
};

} // namespace st::dsp
