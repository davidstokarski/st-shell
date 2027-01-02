#pragma once

#include "BlockFilter.h"
#include "Utils.h"
#include "../core/LevelHistory.h"

namespace st::dsp
{

/** Measured make-up gain: how many dB a processed signal needs to be as loud as it was before (K-weighted, the way loudness meters
    hear it).

    It compares the energy of both over what was loud lately, never the level of the moment, so it doesn't pump: from the first
    block on it goes by all it has heard, later by the last ten seconds or so. A louder part counts at once, a quieter one after a
    few seconds, silence and noise floors never. When a control moves, expect() says what that will do to the level: the gain is
    right at once and the measurement only mends the rest.

    What it has learned can be kept (getLearned, start), so that a render begins where playback was, and sounds the same each time.

    prepare() on the message thread; everything else on the audio thread, without allocation. */
class LoudnessMatch
{
public:
    static constexpr float mostDb = 36.0f, leastDb = -36.0f;
    static constexpr float gateDb = -60.0f;              // LUFS: what is quieter isn't programme

    /** What it knows: the gain, how loud the signal was that it comes from, and how many seconds of it count. */
    struct Learned { float gainDb = 0.0f, levelDb = -120.0f, seconds = 0.0f; };

    void prepare (double sampleRate) noexcept
    {
        fs = sampleRate > 0.0 ? sampleRate : 48000.0;
        // the two filters of ITU-R BS.1770 at any sample rate: the head's shelf and a low cut
        {
            const double k = std::tan (kPi * 1681.974450955533 / fs), q = 0.7071752369554196;
            const double vh = std::pow (10.0, 3.999843853973347 / 20.0), vb = std::pow (vh, 0.4996667741545416);
            const double a0 = 1.0 + k / q + k * k;
            shelf = BlockSectionPlan::fromBiquad ((vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
                                                  2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0);
        }
        {
            const double k = std::tan (kPi * 38.13547087602444 / fs), q = 0.5003270373238773;
            const double a0 = 1.0 + k / q + k * k;
            lowCut = BlockSectionPlan::fromBiquad (1.0, -2.0, 1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0);
        }
        blockLength = std::max (1, (int) std::lround (fs * blockSeconds));
        start (getLearned());
    }

    /** Begins anew with what was learned before (or nothing). */
    void start (const Learned& from) noexcept
    {
        for (auto& f : filters) f = {};
        sums[0] = sums[1] = lastPower = drift = furthest = waits = tooLoud = 0.0;
        inBlock = 0;
        seconds = std::clamp ((double) from.seconds, 0.0, memory);
        recent = powerOf (from.levelDb);
        reference = recent * seconds;
        const float gain = std::clamp (from.gainDb, leastDb, mostDb);
        processed = reference * std::pow (10.0, -0.1 * (double) gain);
        gainDb = seconds > 0.0 ? gain : 0.0f;
    }

    Learned getLearned() const noexcept { return { gainDb, (float) loudness (seconds > 0.0 ? reference / seconds : 0.0), (float) seconds }; }

    /** Both signals at the same moment (latency aligned), with a gain each still has to get. True when the gain may have moved:
        ten times a second. */
    bool measure (const float* const* before, const float* const* after, int numCh, int n, float gainBefore = 1.0f, float gainAfter = 1.0f) noexcept
    {
        numCh = std::min (numCh, 2);
        bool moved = false;
        for (int at = 0; at < n;)
        {
            const int len = std::min ({ piece, n - at, blockLength - inBlock });
            const double b = power (0, before, numCh, at, len) * gainBefore * gainBefore;
            sums[0] += b;
            sums[1] += power (1, after, numCh, at, len) * gainAfter * gainAfter;
            lastPower = b / len;
            inBlock += len;
            at += len;
            if (inBlock < blockLength) continue;
            learn (sums[0] / blockLength, sums[1] / blockLength);
            sums[0] = sums[1] = 0.0;
            inBlock = 0;
            moved = true;
        }
        return moved;
    }

    /** A control moves and will change the processed level by `db`: the gain follows at once, and what was heard before counts for
        less the more it is. `doubt`: for what nobody can foresee, 1 = the old measurement says nothing any more. `onItsWay`: seconds
        of sound that a large change needs to arrive (an attack, a release). Until then only too much is learned, and as 2 dB at most:
        what slips through meanwhile would count for a long time. */
    void expect (float db, float doubt = 0.0f, float onItsWay = 0.0f) noexcept
    {
        if (seconds <= 0.0) return;
        processed *= std::pow (10.0, 0.1 * (double) db);
        gainDb = std::clamp (gainDb - db, leastDb, mostDb);
        // (a control that swings to and fro takes away what its whole swing does, not every step of it)
        drift += db;
        const double further = std::max (0.0, std::abs (drift) - furthest);
        furthest += further;
        waits = std::max (waits, (double) onItsWay * std::min (1.0, std::max (further / 3.0, (double) doubt)));
        const double share = std::exp (-0.7 * further) * (1.0 - std::clamp ((double) doubt, 0.0, 1.0));
        const double now = std::max (seconds * share, std::min (seconds, 0.5)), scale = now / seconds;
        seconds = now;
        reference *= scale;
        processed *= scale;
    }

    float getGainDb() const noexcept { return gainDb; }
    /** Mean square of the last samples before the processing: for weighting other things the same way. 0 when that isn't programme. */
    double getLastPower() const noexcept { return lastPower > floor() ? lastPower : 0.0; }
    bool knowsAnything() const noexcept { return seconds > 0.0; }

    static constexpr double memory = 10.0;              // seconds

private:
    static constexpr double blockSeconds = 0.1;
    static constexpr int piece = 64;
    struct Filter { double z[2][2][2] {}; };             // stage, state, channel

    double fs = 48000.0;
    BlockSectionPlan shelf, lowCut;
    std::array<Filter, 2> filters;
    double sums[2] {}, lastPower = 0.0;
    int blockLength = 4800, inBlock = 0;
    double reference = 0.0, processed = 0.0, seconds = 0.0;     // energies over what counts, and how long that is
    double recent = 0.0;                                         // mean square of the last three seconds
    double tooLoud = 0.0;                                        // seconds
    double drift = 0.0, furthest = 0.0;                          // dB that were expected, not measured, since what it goes by
    double waits = 0.0;                                          // seconds until what was expected is there
    float gainDb = 0.0f;

    static double powerOf (float lufs) noexcept { return std::pow (10.0, 0.1 * ((double) lufs + 0.691)); }
    static double loudness (double power) noexcept { return 10.0 * std::log10 (std::max (power, 1.0e-15)) - 0.691; }
    static double floor() noexcept { static const double p = powerOf (gateDb); return p; }

    /** Energy of a piece after the filters. */
    double power (int which, const float* const* x, int numCh, int from, int n) noexcept
    {
        alignas (16) float l[piece], r[piece];
        auto& z = filters[(size_t) which].z;
        std::copy_n (x[0] + from, n, l);
        if (numCh > 1)
        {
            std::copy_n (x[1] + from, n, r);
            shelf.processStereo (z[0][0][0], z[0][1][0], z[0][0][1], z[0][1][1], l, r, n);
            lowCut.processStereo (z[1][0][0], z[1][1][0], z[1][0][1], z[1][1][1], l, r, n);
        }
        else
        {
            shelf.processMono (z[0][0][0], z[0][1][0], l, n);
            lowCut.processMono (z[1][0][0], z[1][1][0], l, n);
        }
        Float4 sum = four (0.0f);
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            sum += load4 (l + i) * load4 (l + i);
            if (numCh > 1) sum += load4 (r + i) * load4 (r + i);
        }
        float s = lane (sum, 0) + lane (sum, 1) + lane (sum, 2) + lane (sum, 3);
        for (; i < n; ++i) s += l[i] * l[i] + (numCh > 1 ? r[i] * r[i] : 0.0f);
        return (double) s;
    }

    void learn (double before, double after) noexcept
    {
        if (before <= floor() || ! std::isfinite (before + after)) return;
        if (std::exchange (waits, std::max (0.0, waits - blockSeconds)) > 0.5 * blockSeconds)      // (the steps of an automation are too small for it)
        {
            const double most = 1.6 * before * std::pow (10.0, -0.1 * (double) gainDb);
            if (after < most) return;
            after = most;
        }
        if (seconds > 0.0)
        {
            // a bang (a fault, feedback) is one moment like any other, however loud: what it needs, the music after it doesn't
            const double level = reference / seconds;
            if (const double most = 10.0 * level; before > most) { after *= most / before; before = most; }
            // how long it has been more than 6 dB louder than it was, with the gain of something that is over
            if (after * std::pow (10.0, 0.1 * (double) gainDb) <= 4.0 * before) tooLoud = 0.0;
            else if (before > 0.001 * std::min (level, powerOf (-10.0f)))       tooLoud += blockSeconds;
        }
        recent = seconds > 0.0 ? recent + (before - recent) * (blockSeconds / 3.0) : before;
        if (seconds > 0.0)
        {
            // it got quieter: what was loud fades, so that this part comes into its own after a few seconds. Far below, where it
            // is rather a pause with something in it, that takes long, and nothing is learned meanwhile
            const double level = reference / seconds;
            const bool over = tooLoud > 2.0, pause = recent < 0.016 * level && ! over;
            if (recent < level || over)
            {
                const double fade = std::max (over ? 0.0 : recent / level, std::pow (10.0, (over ? -0.8 : pause ? -0.03 : -0.2) * blockSeconds));
                reference *= fade;
                processed *= fade;
            }
            if (pause) return;
            if (recent > level)      // louder: what the quiet part needed says little about this one
            {
                const double fade = std::pow (level / recent, blockSeconds);
                reference *= fade;
                processed *= fade;
                seconds *= fade;
            }
        }
        // (half of what it has heard so far, so that the first attack, which no compressor has caught yet, is soon forgotten)
        const double keep = std::exp (-blockSeconds / std::min (memory, 1.5 + 2.0 * seconds));
        reference = reference * keep + before * blockSeconds;
        processed = processed * keep + after * blockSeconds;
        drift *= keep;
        furthest *= keep;
        seconds = seconds * keep + blockSeconds;
        const auto heard = (float) std::clamp (10.0 * std::log10 (reference / std::max (processed, 1.0e-15)), (double) leastDb, (double) mostDb);
        // (the more it goes by, the calmer)
        gainDb += (heard - gainDb) * (float) (1.0 - std::exp (-blockSeconds / std::clamp (0.25 * seconds, 0.1, 0.5)));
    }
};

/** Where the level of a signal is while it is loud: middle and spread in dB, for working out what a curve would do to its loudness
    before anything is heard (LoudnessMatch::expect). And how much of that really happens: a slow attack lets through half of what a
    curve would take from drums. Audio thread. */
struct LevelSpread
{
    float middle = -18.0f, variance = 25.0f, weight = 0.0f;
    float reach = 0.0f;                                  // the share of the curve's gain (in dB) that is reached; 0 = nobody knows yet
    float gained = 1.0f, gainedWeight = 0.0f;            // mean square of the gain that was really there

    /** `power`: how much this moment counts; `keep`: what stays of everything before. (What is far over full scale is a fault and
        counts no more than the loudest music: otherwise nothing after it would count any more.) */
    void add (float levelDb, float power, float keep) noexcept
    {
        if (! (power > 0.0f)) return;
        power = std::min (power, mostPower);
        levelDb = std::min (levelDb, 12.0f);
        if (weight <= 0.0f) { middle = levelDb; variance = 9.0f; }
        weight = weight * keep + power;
        const float share = power / weight, d = levelDb - middle;
        middle += share * d;
        variance += share * (d * (levelDb - middle) - variance);
    }
    /** The same with the gain of that moment. */
    void add (float levelDb, float power, float keep, float gainDb) noexcept
    {
        if (! (power > 0.0f)) return;
        add (levelDb, power, keep);
        power = std::min (power, mostPower);
        gainedWeight = gainedWeight * keep + power;
        gained += power / gainedWeight * (dbToGain (2.0f * gainDb) - gained);
    }

    /** What `reach` is likely to be, for a compressor that hasn't done anything yet (between drums and a dense mix). */
    static float reachFor (float attackMs) noexcept { return 1.0f / (1.0f + std::pow (std::max (0.0f, attackMs) / 50.0f, 0.6f)); }
    /** The same from what its detector has heard (the last three seconds of its history, from frame `since` on, around these levels): an
        attack and a release following the curve over it. Rather a little less, so that a make-up gain that goes by it isn't too loud.
        0 = too little was heard, or the curve asks for next to nothing. `feedback`: it hears what it does itself, and gets there
        sooner by that. */
    template <typename Gain>
    float reachIn (const LevelHistory& history, std::uint32_t since, Gain&& gainDb, float attackMs, float releaseMs, bool feedback = false) const noexcept
    {
        constexpr int most = 400, points = 12;
        constexpr float quiet = -60.0f, step = 4.0f;
        const double rate = history.getFrameRate() * 0.5;                                // (two frames are one here)
        std::uint32_t end = history.getWritten();
        for (const auto first = end - std::min (end - since, (std::uint32_t) LevelHistory::kSize - 2 * most); end != first && history.read (end - 1).detDb <= quiet;) --end;
        const int pairs = std::min ({ most, (int) (3.0 * rate), (int) ((end - since) / 2) });
        std::array<float, most> heard, power;
        float loudest = quiet, sum = 0.0f, mean = 0.0f;
        int loud = 0;
        for (int i = 0; i < pairs; ++i)
        {
            const std::uint32_t at = end - 2 * (std::uint32_t) (pairs - i);
            const float level = std::min (std::max (history.read (at).detDb, history.read (at + 1).detDb), 12.0f);
            heard[(size_t) i] = level;
            power[(size_t) i] = level > quiet ? fastDbToGain (2.0f * level) : 0.0f;
            loudest = std::max (loudest, level);
            sum += power[(size_t) i];
            mean += power[(size_t) i] * level;
            loud += level > quiet ? 1 : 0;
        }
        if ((double) loud < 0.5 * rate) return 0.0f;

        // the curve over the 44 dB that count. In a pair of frames the level is at its peak for a part of the time only, and far below
        // it for the rest
        constexpr float atPeak = 0.4f, below = 9.0f;
        const float lowest = loudest - step * (float) (points - 1), moved = middle - mean / sum, ms = (float) (1000.0 / rate);
        std::array<float, points> curve;
        for (int i = 0; i < points; ++i) curve[(size_t) i] = gainDb (lowest + step * (float) i + moved);
        struct Share { float attack, release; };
        std::array<std::array<Share, points>, 2> shares;
        for (size_t i = 0; i < points; ++i)
        {
            const float slope = (curve[std::min (i + 1, (size_t) points - 1)] - curve[i == 0 ? 0 : i - 1]) / (2.0f * step);
            const float time = -ms * (feedback ? 1.0f / std::clamp (1.0f + slope, 0.2f, 1.0f) : 1.0f);
            for (size_t part = 0; part < 2; ++part)
                shares[part][i] = { 1.0f - std::exp (time * (part == 0 ? atPeak : 1.0f - atPeak) / std::max (0.01f, attackMs)),
                                    1.0f - std::exp (time * (part == 0 ? atPeak : 1.0f - atPeak) / std::max (0.01f, releaseMs)) };
        }
        float gain = 0.0f, asked = 0.0f, reached = 0.0f;
        auto follow = [&] (float level, size_t part)
        {
            const float at = std::max (0.0f, (level - lowest) * (0.9999f / step));
            const auto i = std::min ((size_t) at, (size_t) points - 2);
            const float target = curve[i] + (at - (float) i) * (curve[i + 1] - curve[i]);
            const auto& share = shares[part][i];
            gain += (std::abs (target) > std::abs (gain) ? share.attack : share.release) * (target - gain);
            return target;
        };
        for (int i = 0; i < pairs; ++i)
        {
            const float before = gain, wanted = follow (heard[(size_t) i], 0), there = gain;
            follow (heard[(size_t) i] - below, 1);
            asked += power[(size_t) i] * fastDbToGain (2.0f * wanted);
            reached += power[(size_t) i] * fastDbToGain (0.5f * (before + there) + gain);
        }
        if (std::abs (powerToDb (asked / sum)) < 0.5f) return 0.0f;
        return std::clamp (0.97f * powerToDb (reached / sum) / powerToDb (asked / sum), 0.05f, 1.1f);
    }
    /** What it is, where the curve asks for `askedDb`; `guess` as long as the curve has asked for nothing. `elsewhere`: for another
        place on the curve, about which a few dB of gain say little. */
    float reachAt (float askedDb, float guess, bool elsewhere = false) const noexcept
    {
        const float known = reach > 0.0f ? reach : guess, trust = elsewhere ? 50.0f : 1.0f;
        if (gainedWeight <= 0.0f) return known;
        return std::clamp ((powerToDb (gained) * askedDb + trust * known) / (askedDb * askedDb + trust), 0.05f, 1.2f);
    }
    /** A control has moved: the levels are `shiftDb` higher, and the gain is going to be `gainDb`. `trust`: what the measurement of
        it still counts, 0..1. */
    void move (float shiftDb, float newReach, float gainDb, float trust) noexcept
    {
        middle += shiftDb;
        reach = newReach;
        gained = dbToGain (2.0f * gainDb);
        gainedWeight *= trust;
    }

    /** The change of loudness (dB) by a gain in dB that depends on the level. */
    template <typename Gain>
    float through (Gain&& gainDb) const noexcept
    {
        const float away = 1.7320508f * std::sqrt (std::max (0.0f, variance));
        return powerToDb ((dbToGain (2.0f * gainDb (middle - away)) + 4.0f * dbToGain (2.0f * gainDb (middle)) + dbToGain (2.0f * gainDb (middle + away))) / 6.0f);
    }

private:
    static constexpr float mostPower = 4.0f;
};

} // namespace st::dsp
