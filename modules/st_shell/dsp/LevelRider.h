#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "Utils.h"
#include "Filters.h"

namespace st::dsp
{

/** What LevelRider is set to. */
struct LevelRiderSettings
{
    float targetDb = -18.0f;       // the level a voice is brought to (RMS, a full-scale sine is 0 dB)
    float upDb = 6.0f;             // the most it lifts
    float downDb = 8.0f;           // the most it lowers
    float speedMs = 240.0f;        // how long the ride takes to follow
    float holdMs = 120.0f;         // how long it waits in a pause before it lets go
    float sensitivity = 0.5f;      // 0..1: how far below the target something still counts as singing (12..48 dB)
    bool leaveBreaths = true;      // breaths are not lifted

    ST_EQUAL_IF_ALL_MEMBERS_ARE (LevelRiderSettings)
};

/** Rides the level of a voice like a hand on a fader: slowly, phrase by phrase, towards a target.

    It is no compressor. It listens to the loudness of the phrase (an average that starts afresh with each one, so it is known
    within some 25 ms), not to peaks, so the accents inside a phrase stay. At the start of a phrase it moves several times
    faster than in the middle: there is no latency to hide a late move in. Consonants without pitch (s, t, f) and the quiet end
    of a note hold the fader still; a pause lets go of it after the hold; breaths are not lifted.

    The gain is worked out every 2/3 ms and runs straight in between, whatever the block size. No latency, no allocation. */
class LevelRider
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept;
    void setSettings (const LevelRiderSettings& s) noexcept { settings = s; }
    const LevelRiderSettings& getSettings() const noexcept { return settings; }
    /** Moves the target by so many dB, for a voice that follows something else. */
    void setTargetShiftDb (float db) noexcept { shiftDb = db; }

    /** Listens to n samples (`right` may be null) and writes the linear gain for each of them. */
    void process (const float* left, const float* right, float* gain, int n) noexcept;

    /** How loud it is right now (about 30 ms, dB), and the gain (dB). */
    float getLevelDb() const noexcept { return levelDb; }
    float getGainDb() const noexcept { return gainDb; }
    /** True while it hears a voice to ride. */
    bool isRiding() const noexcept { return riding; }

private:
    LevelRiderSettings settings;
    float shiftDb = 0.0f;
    double fs = 48000.0;
    int stepLength = 32, stepPos = 0;
    float stepMs = 0.667f;
    Biquad rumble, voice;             // what it hears: without rumble, and of that the part a sung note lives in

    double sumAll[2] {}, sumLow[2] {};
    float fast = 0.0f, fastLow = 0.0f;       // powers over some 30 ms
    float levelDb = kMinusInfDb;
    double phrase = 0.0;                     // power of the phrase so far
    float heardMs = 0.0f;                    // how much of the phrase went into that
    float phraseMs = 0.0f, pauseMs = 1.0e6f, quietMs = 0.0f, airMs = 0.0f;
    bool open = false, riding = false;
    float gainDb = 0.0f, gainNow = 1.0f, gainBy = 0.0f;

    void step() noexcept;
    void moveTo (float db, float timeMs) noexcept { gainDb += (1.0f - std::exp (-stepMs / std::max (1.0f, timeMs))) * (db - gainDb); }
};

} // namespace st::dsp
