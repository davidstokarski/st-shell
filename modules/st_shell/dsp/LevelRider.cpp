#include "LevelRider.h"

namespace st::dsp
{

namespace
{
    constexpr float sineDb = 3.0103f;            // RMS -> a full-scale sine is 0 dB
    constexpr float newPhraseAfterMs = 150.0f;   // a shorter gap is inside a phrase
    constexpr float pickUpMs = 25.0f;            // the first moment of a phrase is only listened to
    constexpr float quickMs = 300.0f;            // from there on it moves fast, less and less so for this long
    constexpr float quickest = 0.18f;            // part of the speed it starts with
    constexpr float airPart = 0.25f;             // less than this much of it below 1.5 kHz: no note
    constexpr float breathBelowDb = 8.0f;        // a breath is quieter than the phrase by this much
    constexpr float tailBelowDb = 12.0f;         // the same for the end of a note
    constexpr float tailMs = 350.0f;             // what stays that quiet for longer is a quiet phrase
}

void LevelRider::prepare (double sampleRate) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    stepLength = std::max (1, (int) std::lround (fs / 1500.0));
    stepMs = (float) (1000.0 * stepLength / fs);
    rumble.prepare (2);
    voice.prepare (2);
    rumble.setParameters (BiquadType::highPass, fs, 90.0, 0.7071);
    voice.setParameters (BiquadType::lowPass, fs, std::min (1500.0, 0.4 * fs), 0.7071);
    reset();
}

void LevelRider::reset() noexcept
{
    rumble.reset();
    voice.reset();
    for (int c = 0; c < 2; ++c) sumAll[c] = sumLow[c] = 0.0;
    stepPos = 0;
    fast = fastLow = 0.0f;
    levelDb = kMinusInfDb;
    phrase = 0.0;
    heardMs = phraseMs = quietMs = airMs = 0.0f;
    pauseMs = 1.0e6f;
    open = riding = false;
    gainDb = gainBy = 0.0f;
    gainNow = 1.0f;
}

void LevelRider::process (const float* left, const float* right, float* gain, int n) noexcept
{
    const float* in[2] = { left, right };
    const int channels = right != nullptr ? 2 : 1;
    for (int done = 0; done < n;)
    {
        const int now = std::min (n - done, stepLength - stepPos);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < now; ++i)
            {
                const float x = rumble.processSample (c, in[c][done + i]), low = voice.processSample (c, x);
                sumAll[c] += (double) x * x;
                sumLow[c] += (double) low * low;
            }
        for (int i = 0; i < now; ++i) gain[done + i] = gainNow += gainBy;
        done += now;
        if ((stepPos += now) >= stepLength) { stepPos = 0; step(); }
    }
}

void LevelRider::step() noexcept
{
    const auto& s = settings;
    if (! std::isfinite (sumAll[0] + sumAll[1] + sumLow[0] + sumLow[1]))
    {
        // a broken sample: it is not heard, the gain stays where it is
        rumble.reset();
        voice.reset();
        sumAll[0] = sumAll[1] = sumLow[0] = sumLow[1] = 0.0;
        gainBy = 0.0f;
        return;
    }
    const int loud = sumAll[1] > sumAll[0] ? 1 : 0;           // a voice on one side only is as loud as one on both
    const float power = (float) (sumAll[loud] / stepLength), low = (float) (sumLow[loud] / stepLength);
    sumAll[0] = sumAll[1] = sumLow[0] = sumLow[1] = 0.0;

    auto follow = [this] (float& v, float to, float upMs, float downMs) { v += (1.0f - std::exp (-stepMs / (to > v ? upMs : downMs))) * (to - v); };
    follow (fast, power, 12.0f, 30.0f);
    follow (fastLow, low, 12.0f, 30.0f);
    fast = flushDenormal (fast);
    fastLow = flushDenormal (fastLow);
    levelDb = powerToDb (fast) + (fast > 0.0f ? sineDb : 0.0f);

    const float gate = s.targetDb - (12.0f + 36.0f * std::clamp (s.sensitivity, 0.0f, 1.0f));
    open = levelDb > (open ? gate - 4.0f : gate);
    const float phraseDb = powerToDb ((float) phrase) + sineDb;
    const bool known = heardMs > pickUpMs;

    // air: a breath, or a consonant without pitch
    const bool air = s.leaveBreaths && open && fastLow < airPart * fast;
    airMs = air ? airMs + stepMs : 0.0f;
    const bool breath = air && airMs > 50.0f && (! known || levelDb < phraseDb - breathBelowDb);

    // the end of a note, unless it goes on: then that is how loud they sing now
    const bool tail = open && ! air && known && pauseMs <= 0.0f && levelDb < phraseDb - tailBelowDb;
    quietMs = tail ? quietMs + stepMs : 0.0f;
    if (quietMs > tailMs) { heardMs = 0.0f; phrase = 0.0; quietMs = phraseMs = 0.0f; }

    const bool note = open && ! breath && ! (air && airMs < 250.0f);
    if (note)
    {
        if (pauseMs > newPhraseAfterMs) { heardMs = 0.0f; phrase = 0.0; phraseMs = 0.0f; }
        pauseMs = 0.0f;
        phraseMs += stepMs;
        riding = true;
        if (! tail || quietMs <= 0.0f)
        {
            // the mean of all that was sung so far, and later of the last moments only
            heardMs += stepMs;
            const float window = std::clamp (1.25f * s.speedMs, 100.0f, 1500.0f);
            phrase += (double) std::max (stepMs / heardMs, 1.0f - std::exp (-stepMs / window)) * ((double) power - phrase);
            if (heardMs > pickUpMs)
            {
                const float to = std::clamp (s.targetDb + shiftDb - powerToDb ((float) phrase) - sineDb, -s.downDb, s.upDb);
                const float part = std::min (1.0f, phraseMs / quickMs);
                moveTo (to, std::max (std::min (s.speedMs, 12.0f), s.speedMs * (quickest + (1.0f - quickest) * part * part)));
            }
        }
    }
    else if (! (air && ! breath))          // (a consonant leaves everything as it is)
    {
        pauseMs += stepMs;
        riding = false;
        if (breath) { if (gainDb > 0.0f) moveTo (0.0f, 40.0f); }
        else if (pauseMs > s.holdMs) moveTo (0.0f, std::max (300.0f, 2.0f * s.speedMs));
    }
    gainDb = std::clamp (gainDb, -s.downDb, s.upDb);      // (a range that got smaller counts at once)
    if (std::abs (gainDb) < 1.0e-4f) gainDb = 0.0f;
    gainBy = (dbToGain (gainDb) - gainNow) / (float) stepLength;
}

} // namespace st::dsp
