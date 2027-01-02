#pragma once

#include <algorithm>
#include <cmath>

#include "../core/Simd.h"

/*  Analog — the parts saturation is made of: tubes, transistors, diodes, tape and iron.

    A curve on its own sounds like a computer: what it adds folds back at the top of the spectrum, it is the same at every
    moment, and it does not care what came before. These parts are different in three ways:

      1. Nothing folds back that need not. Every curve here is a sum of four terms a * s (k x + b), s (u) = u / sqrt (1 + u^2).
         That form has an exact answer for "the average of the curve on the straight line between two samples":
         (u0 + u1) / (sqrt (1 + u0^2) + sqrt (1 + u1^2)). It never divides by a small number, so it needs no exceptions, and
         four terms are one Float4. The average alone would dull the highs and come half a sample late; the one-pole behind it
         (Bend) puts both back: flat within 0.2 dB to 0.25 x the sample rate, 0.13 samples late.
      2. They move. The grid of a tube stage charges its coupling cap when it is driven, the cathode follows the average
         current, the supply sags: the harmonics of a note change while it rings.
      3. They clean up. All of them are straight lines for small signals, tape and iron too: their memory is a smooth
         approach to the magnetisation curve that the bias keeps short, not a dead zone.

    The tube, transistor and diode curves were solved from the devices' equations with their load, then fitted (within 1.4 %
    of the swing, 3.3 % for the transistors). Every curve has slope 1 at rest and gives 0 for 0.

    Everything is per channel, by the sample or by the block (which is several times faster), real-time safe, and wants flush-to-zero around it (FastNoDenormals). */

namespace st::dsp::analog
{

//==============================================================================
/** Four soft bends added up. at() is the plain curve (pictures, level tables); Bend runs it on sound. */
struct Curve
{
    Float4 a {}, k {}, b {};
    float rest = 0.0f;                                  // what the sum is for 0

    /** `bias` moves the resting point along the curve, `size` makes the whole curve larger. Slope 1 at rest either way. */
    static Curve make (const float (&height)[4], const float (&steepness)[4], const float (&place)[4],
                       float bias = 0.0f, float size = 1.0f) noexcept
    {
        float a[4], k[4], b[4], slope = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            b[i] = place[i] + steepness[i] * bias;
            const float r = 1.0f + b[i] * b[i];
            slope += height[i] * steepness[i] / (r * std::sqrt (r));
        }
        for (int i = 0; i < 4; ++i)
        {
            a[i] = height[i] * size / slope;
            k[i] = steepness[i] / size;
        }
        Curve c;
        c.a = load4 (a);
        c.k = load4 (k);
        c.b = load4 (b);
        const Float4 r = squareRoot (four (1.0f) + c.b * c.b);
        c.rest = sum (c.a * ((c.b + c.b) / (r + r)));   // as Bend works it out, so silence is silence to the last bit
        return c;
    }

    float at (float x) const noexcept
    {
        const Float4 u = k * four (x) + b;
        return sum (a * (u / squareRoot (four (1.0f) + u * u))) - rest;
    }
};

/** Half of a dual triode, 100k load, 300 V: 1 = one volt at the grid. Second harmonic first, round on both sides, never the same. */
inline Curve triode (float bias = 0.0f, float size = 1.0f) noexcept
{
    return Curve::make ({ 0.38431f, 0.16743f, 0.52439f, 0.73585f }, { 1.24016f, 0.34069f, 1.0443f, 1.13173f },
                        { 1.47528f, -1.66305f, 0.2002f, -0.80673f }, bias, size);
}
/** A low-gain triode driven through a smaller load: almost only second harmonic until it runs out of room. */
inline Curve mellowTriode (float bias = 0.0f, float size = 1.0f) noexcept
{
    return Curve::make ({ 0.25484f, 0.69063f, 0.45309f, 0.23275f }, { 1.8655f, 0.95875f, 0.92288f, 4.05843f },
                        { -0.63888f, 0.25031f, 1.37104f, -3.15039f }, bias, size);
}
/** A single power pentode on a transformer: straighter, then a firmer knee; third harmonic soon overtakes the second. */
inline Curve pentode (float bias = 0.0f, float size = 1.0f) noexcept
{
    return Curve::make ({ 0.21623f, 0.17941f, 0.25035f, 0.20661f }, { 2.3609f, 1.9132f, 2.61931f, 2.56462f },
                        { 0.66174f, 1.58191f, -1.22932f, -0.24201f }, bias, size);
}
/** Two power pentodes in push-pull (class AB): the even harmonics cancel. Ceiling about 1. */
inline Curve pushPull (float size = 1.0f) noexcept
{
    return Curve::make ({ 0.25545f, 0.25545f, 0.2529f, 0.2529f }, { 2.4376f, 2.4376f, 2.93265f, 2.93265f },
                        { -0.51493f, 0.51493f, -2.0535f, 2.0535f }, 0.0f, size);
}
/** A silicon transistor with a little emitter resistance: exponential at first, then the rail. Ceilings about +0.65 / -0.57. */
inline Curve silicon (float bias = 0.0f, float size = 1.0f) noexcept
{
    return Curve::make ({ 0.16223f, 0.14583f, 0.19509f, 0.11054f }, { 4.42967f, 4.31426f, 6.20576f, 4.01962f },
                        { -0.34814f, 0.84013f, -2.27661f, 2.16209f }, bias, size);
}
/** A germanium transistor resting near cutoff: very uneven, softer rail. Ceilings about +0.92 / -0.35. */
inline Curve germanium (float bias = 0.0f, float size = 1.0f) noexcept
{
    return Curve::make ({ 0.19315f, 0.20311f, 0.10287f, 0.13683f }, { 6.20329f, 10.53279f, 2.87607f, 4.34375f },
                        { -1.34678f, -4.39052f, 0.858f, -0.01648f }, bias, size);
}
/** One diode against two, behind a resistor: bends at about 1, follows the logarithm from there and is never quite flat. */
inline Curve diodes (float size = 1.0f) noexcept
{
    return Curve::make ({ 0.2579f, 1.18887f, 0.44514f, 0.23313f }, { 1.99131f, 0.75751f, 0.04073f, 1.41145f },
                        { -1.27339f, 0.63103f, 0.2157f, -0.15956f }, 0.0f, size);
}
/** Bends spread over four sizes: gives way from the start and keeps giving way for 40 dB. `lean` makes it uneven. */
inline Curve gentle (float lean = 0.2f, float size = 1.0f) noexcept
{
    return Curve::make ({ 0.25f, 0.5455f, 1.1364f, 2.1429f }, { 1.2f, 0.55f, 0.22f, 0.07f }, { lean, lean, 0.6f * lean, 0.2f * lean }, 0.0f, size);
}
/** One soft bend, as every saturating stage without a name: ceiling 1, uneven by `lean`. */
inline Curve soft (float lean = 0.0f, float size = 1.0f) noexcept
{
    return Curve::make ({ 0.6f, 0.4f, 0.0f, 0.0f }, { 1.15f, 0.8f, 1.0f, 1.0f }, { lean, 0.5f * lean, 0.0f, 0.0f }, 0.0f, size);
}

//==============================================================================
/** Puts back what averaging between two samples takes from the highs, and most of its half sample of delay. */
struct Restore
{
    static constexpr float pole = 0.6f;
    float held = 0.0f;
    float run (float y) noexcept { return held = (1.0f + pole) * y - pole * held; }
    /** Four samples, first to last. */
    Float4 run (Float4 y) noexcept
    {
        constexpr float p2 = pole * pole;
        Float4 t = y - four (pole) * oneBack (four (0.0f), y);
        t = t + four (p2) * firstPairs (four (0.0f), t);
        const float powers[4] = { -pole, p2, -pole * p2, p2 * p2 };
        t = four (1.0f + pole) * t + four (held) * load4 (powers);
        held = lane (t, 3);
        return t;
    }
};

/** Runs a Curve on sound. */
struct Bend
{
    Float4 u {}, r = four (1.0f);
    Restore restore;

    void reset (const Curve& c) noexcept
    {
        u = c.b;
        r = squareRoot (four (1.0f) + u * u);
        restore = {};
    }
    float run (const Curve& c, float x) noexcept
    {
        const Float4 u1 = c.k * four (x) + c.b, r1 = squareRoot (four (1.0f) + u1 * u1);
        const float y = sum (c.a * ((u1 + u) / (r1 + r))) - c.rest;
        u = u1;
        r = r1;
        return restore.run (y);
    }

    /** The same four samples at a time, for as long as one of these is around: a term per vector instead of a sample. */
    struct Fours
    {
        Bend& bend;
        Float4 a[4], k[4], b[4], u[4], r[4], rest;

        Fours (Bend& owner, const Curve& c) noexcept : bend (owner), rest (four (c.rest))
        {
            for (int i = 0; i < 4; ++i)
            {
                a[i] = four (lane (c.a, i));
                k[i] = four (lane (c.k, i));
                b[i] = four (lane (c.b, i));
                u[i] = four (lane (owner.u, i));
                r[i] = four (lane (owner.r, i));
            }
        }
        ~Fours() noexcept
        {
            float lastU[4], lastR[4];
            for (int i = 0; i < 4; ++i) { lastU[i] = lane (u[i], 3); lastR[i] = lane (r[i], 3); }
            bend.u = load4 (lastU);
            bend.r = load4 (lastR);
        }
        Fours (const Fours&) = delete;
        Fours& operator= (const Fours&) = delete;

        Float4 term (int i, Float4 x) noexcept
        {
            const Float4 u1 = k[i] * x + b[i], r1 = squareRoot (four (1.0f) + u1 * u1);
            const Float4 y = a[i] * ((u1 + oneBack (u[i], u1)) / (r1 + oneBack (r[i], r1)));
            u[i] = u1;
            r[i] = r1;
            return y;
        }
        Float4 run (Float4 x) noexcept { return bend.restore.run ((term (0, x) + term (1, x)) + (term (2, x) + term (3, x)) - rest); }
    };

    void run (const Curve& c, float* x, int n) noexcept
    {
        int i = 0;
        if (n >= 4)
        {
            Fours fours (*this, c);
            for (; i + 4 <= n; i += 4) store4 (x + i, fours.run (load4 (x + i)));
        }
        for (; i < n; ++i) x[i] = run (c, x[i]);
    }
};

/** Per-sample share of a first-order approach with this time constant / corner. */
inline float approach (double seconds, double fs) noexcept { return (float) (1.0 - std::exp (-1.0 / (std::max (seconds, 1.0e-7) * fs))); }
inline float approachHz (double hz, double fs) noexcept { return (float) (1.0 - std::exp (-6.283185307179586 * hz / fs)); }

/** What a stage put out, for the slow parts that listen to it (cathode, supply). They hear it 16 samples late, a fraction of
    a millisecond, which is nothing at their speed; in return no sample has to wait for the one before it. */
struct Echo
{
    float held[16] {};
    int at = 0;
    float heard() const noexcept { return held[at]; }
    /** Four at once; only while aligned(). */
    bool aligned() const noexcept { return (at & 3) == 0; }
    Float4 heard4() const noexcept { return load4 (held + at); }
    void put (float y) noexcept { held[at] = y; at = (at + 1) & 15; }
    void put4 (Float4 y) noexcept { store4 (held + at, y); at = (at + 4) & 15; }
};

/** What a slow value has moved by before each of four samples, given its four steps. */
inline Float4 before (Float4 steps) noexcept
{
    const Float4 none = four (0.0f), one = oneBack (none, steps), two = one + oneBack (none, one);
    return two + firstPairs (none, two);
}

//==============================================================================
/** A gain stage whose resting point is not nailed down. */
struct Stage
{
    struct Spec
    {
        Curve curve;
        float onset = 1.0f;                             // from here on the grid (or base) draws current...
        float push = 0.0f;                              // ...and pushes the resting point down by this share of what is above
        float limit = 3.0f;                             // but not further than this
        float charge = 0.0f, recover = 0.0f;
        float follow = 0.0f, followRate = 0.0f;         // the cathode follows the average current by this share

        static Spec make (double fs, const Curve& c, double gridOnset, double gridPush, double chargeMs, double recoverMs,
                          double cathodeShare = 0.0, double cathodeMs = 25.0) noexcept
        {
            Spec s;
            s.curve = c;
            s.onset = (float) gridOnset;
            s.push = (float) gridPush;
            s.charge = approach (0.001 * chargeMs, fs);
            s.recover = approach (0.001 * recoverMs, fs);
            s.follow = (float) cathodeShare;
            s.followRate = approach (0.001 * cathodeMs, fs);
            return s;
        }
    };

    Bend bend;
    Echo echo;
    float grid = 0.0f, cathode = 0.0f;

    void reset (const Spec& s) noexcept { bend.reset (s.curve); echo = {}; grid = cathode = 0.0f; }

    /** How far the resting point is off for this sample. */
    float shift (const Spec& s, float x, float heard) noexcept
    {
        const float off = grid + cathode, goal = std::min (s.push * std::max (0.0f, x - s.onset), s.limit);
        grid += (goal - grid) * (goal > grid ? s.charge : s.recover);
        cathode += (s.follow * heard - cathode) * s.followRate;
        return off;
    }
    float run (const Spec& s, float x) noexcept
    {
        const float y = bend.run (s.curve, x - shift (s, x, echo.heard()));
        echo.put (y);
        return y;
    }
    void run (const Spec& s, float* x, int n) noexcept
    {
        int i = 0;
        for (; i < n && ! echo.aligned(); ++i) x[i] = run (s, x[i]);
        if (n - i >= 4)
        {
            Bend::Fours fours (bend, s.curve);
            for (; i + 4 <= n; i += 4)
            {
                // both followers take four steps from where they stand: they move by less than 1 % of the way in a step
                const Float4 in = load4 (x + i), g = four (grid), c = four (cathode);
                const Float4 goal = smaller (four (s.push) * larger (four (0.0f), in - four (s.onset)), four (s.limit));
                const Float4 dg = (goal - g) * ifLarger (goal, g, four (s.charge), four (s.recover));
                const Float4 dc = (four (s.follow) * echo.heard4() - c) * four (s.followRate);
                grid += sum (dg);
                cathode += sum (dc);
                const Float4 y = fours.run (in - (g + c + before (dg + dc)));
                echo.put4 (y);
                store4 (x + i, y);
            }
        }
        for (; i < n; ++i) x[i] = run (s, x[i]);
    }
};

/** A power stage on a supply that gives way: the ceiling comes down while it is loaded and back up when the note is over. */
struct Power
{
    struct Spec
    {
        Curve curve;
        float sag = 0.0f, load = 0.0f, recover = 0.0f;
        static Spec make (double fs, const Curve& c, double amount, double loadMs, double recoverMs) noexcept
        {
            Spec s;
            s.curve = c;
            s.sag = (float) amount;
            s.load = approach (0.001 * loadMs, fs);
            s.recover = approach (0.001 * recoverMs, fs);
            return s;
        }
    };

    Bend bend;
    Echo echo;
    float used = 0.0f;

    void reset (const Spec& s) noexcept { bend.reset (s.curve); echo = {}; used = 0.0f; }

    float supply (const Spec& s, float heard) noexcept
    {
        const float d = 1.0f + s.sag * used, level = std::abs (heard);
        used += (level - used) * (level > used ? s.load : s.recover);
        return d;
    }
    float run (const Spec& s, float x) noexcept
    {
        const float d = supply (s, echo.heard()), y = bend.run (s.curve, x * d) / d;
        echo.put (y);
        return y;
    }
    void run (const Spec& s, float* x, int n) noexcept
    {
        int i = 0;
        for (; i < n && ! echo.aligned(); ++i) x[i] = run (s, x[i]);
        if (n - i >= 4)
        {
            Bend::Fours fours (bend, s.curve);
            for (; i + 4 <= n; i += 4)
            {
                const Float4 level = magnitude (echo.heard4()), now = four (used);
                const Float4 du = (level - now) * ifLarger (level, now, four (s.load), four (s.recover));
                const Float4 d = four (1.0f) + four (s.sag) * (now + before (du));
                used += sum (du);
                const Float4 y = fours.run (load4 (x + i) * d) / d;
                echo.put4 (y);
                store4 (x + i, y);
            }
        }
        for (; i < n; ++i) x[i] = run (s, x[i]);
    }
};

//==============================================================================
/** Magnetic material in four layers. On tape they are depths of the coating: the surface gets the strongest field, so it
    saturates first, and it is the only one that holds short wavelengths, so highs give way before lows do, as they should. In
    a transformer they are grains of different hardness.

    Each layer follows the magnetisation curve at once for the most part; the rest (`memory`) has to be moved there, by the
    signal's own travel and by the bias. Small signals ride on the bias and stay clean, loud ones leave their loop. */
struct Magnetic
{
    struct Spec
    {
        Float4 field {}, weight {}, lean {}, tone = four (1.0f);
        Float4 rest {};
        float memory = 0.0f, bias = 0.0f, grip = 1.0f;

        /** share: of the small-signal level per layer (adds up to 1); toneHz: how high each layer plays back (0: no limit);
            biasHz: up to where the bias keeps the memory out of small signals. */
        static Spec make (double fs, const float (&fields)[4], const float (&share)[4], const double (&toneHz)[4],
                          double memoryShare, double biasHz, double uneven = 0.0, double coercivity = 0.5) noexcept
        {
            Spec s;
            float f[4], w[4], t[4], l[4], total = 0.0f;
            for (float v : share) total += v;
            for (int i = 0; i < 4; ++i)
            {
                l[i] = (float) uneven;
                const float r = 1.0f + l[i] * l[i];
                f[i] = fields[i];
                w[i] = share[i] / total / fields[i] * r * std::sqrt (r);
                t[i] = toneHz[i] > 0.0 ? approachHz (toneHz[i], fs) : 1.0f;
            }
            s.field = load4 (f);
            s.weight = load4 (w);
            s.tone = load4 (t);
            s.lean = load4 (l);
            s.memory = (float) memoryShare;
            s.grip = (float) (1.0 / coercivity);
            s.bias = (float) (6.283185307179586 * biasHz / fs * coercivity);
            const Float4 r = squareRoot (four (1.0f) + s.lean * s.lean);
            s.rest = (s.lean + s.lean) / (r + r);
            return s;
        }
        /** The curve of slow signals (pictures, level tables). */
        float at (float x) const noexcept
        {
            const Float4 v = field * four (x) + lean;
            return sum (weight * (v / squareRoot (four (1.0f) + v * v) - rest));
        }
    };

    Float4 u {}, r = four (1.0f), held {}, played {};
    Restore restore;

    void reset (const Spec& s) noexcept
    {
        u = s.lean;
        r = squareRoot (four (1.0f) + u * u);
        held = played = four (0.0f);
        restore = {};
    }
    float run (const Spec& s, float x) noexcept
    {
        const Float4 u1 = s.field * four (x) + s.lean, r1 = squareRoot (four (1.0f) + u1 * u1);
        const Float4 goal = (u1 + u) / (r1 + r) - s.rest;
        const Float4 travel = (magnitude (u1 - u) + four (s.bias)) * four (s.grip);
        held += (goal - held) * (travel / (four (1.0f) + travel));
        played += (goal + four (s.memory) * (held - goal) - played) * s.tone;
        u = u1;
        r = r1;
        return restore.run (sum (s.weight * played));
    }
    void run (const Spec& s, float* x, int n) noexcept { for (int i = 0; i < n; ++i) x[i] = run (s, x[i]); }
};

/** Iron around a signal: what magnetises a core is the integral of the voltage, so only the lows saturate it. */
struct Iron
{
    struct Spec
    {
        Magnetic::Spec core;
        float flux = 0.0f;
        /** `drive`: how early the core saturates; hz: below it the core carries the signal. */
        static Spec make (double fs, double drive, double hz, double memoryShare = 0.3, double uneven = 0.05) noexcept
        {
            const auto d = (float) drive;
            Spec s;
            s.core = Magnetic::Spec::make (fs, { 1.5f * d, 1.1f * d, 0.8f * d, 0.5f * d }, { 0.25f, 0.3f, 0.3f, 0.15f },
                                           { 0.0, 0.0, 0.0, 0.0 }, memoryShare, 700.0, uneven, 0.35);
            s.flux = approachHz (hz, fs);
            return s;
        }
    };

    Magnetic core;
    float flux = 0.0f;

    void reset (const Spec& s) noexcept { core.reset (s.core); flux = 0.0f; }
    float run (const Spec& s, float x) noexcept
    {
        flux += (x - flux) * s.flux;
        return x - flux + core.run (s.core, flux);
    }
    void run (const Spec& s, float* x, int n) noexcept { for (int i = 0; i < n; ++i) x[i] = run (s, x[i]); }
};

//==============================================================================
/** The parts above, put together as one knob's worth of colour for a plug-in that has its own levels around it: drive the
    signal in, take the level back out. Slope 1 and flat for small signals, bends at about 1, one channel each.

      tube         triode with moving grid and cathode: uneven, its second harmonic grows into a held note
      tape         record EQ, four layers of coating, playback EQ: flat when quiet, loud highs give way first
      transformer  a core that only the lows magnetise, then its soft limit
      diode        logarithmic, uneven, never quite flat
      soft         one even bend without a past, for places that only want a clean (not folding) soft clip
      solid        a silicon transistor: straight for long, then the rail, a little sooner on one side

    prepare() and reset() with the kind to be used; process() is real-time safe. */
class Colour
{
public:
    enum class Kind { tube, tape, transformer, diode, soft, solid };

    void prepare (double sampleRate) noexcept
    {
        tubeSpec = tubeStage (sampleRate);
        tapeSpec = coating (sampleRate);
        ironSpec = core (sampleRate);
        for (int i = 0; i < 3; ++i) shelfRate[i] = approachHz (shelfHz[i], sampleRate);
        for (auto kind : { Kind::solid, Kind::soft, Kind::diode, Kind::tube, Kind::tape, Kind::transformer }) reset (kind);   // (works out their curves here, not when they are first heard)
    }
    void reset (Kind kind) noexcept
    {
        stage.reset (tubeSpec);
        magnetic.reset (tapeSpec);
        iron.reset (ironSpec);
        bend.reset (kind == Kind::diode ? diodeCurve() : kind == Kind::transformer ? windingCurve() : kind == Kind::solid ? solidCurve() : softCurve());
        shelf[0] = shelf[1] = shelf[2] = 0.0f;
    }
    /** `kind` as given to the last reset(). */
    void process (Kind kind, float* x, int n) noexcept
    {
        switch (kind)
        {
            case Kind::tube:        stage.run (tubeSpec, x, n); break;
            case Kind::tape:
                // the record EQ makes up for what the deep layers don't hold; the playback EQ was fitted to the rest: flat
                // within 0.6 dB to 16 kHz from 88.2 kHz on
                for (int i = 0; i < n; ++i)
                {
                    const float in = x[i] + 1.8f * high (0, x[i]), y = magnetic.run (tapeSpec, in);
                    const float z = y - 0.550f * high (1, y);
                    x[i] = z + 1.128f * high (2, z);
                }
                break;
            case Kind::transformer: iron.run (ironSpec, x, n); bend.run (windingCurve(), x, n); break;
            case Kind::diode:       bend.run (diodeCurve(), x, n); break;
            case Kind::solid:       bend.run (solidCurve(), x, n); break;
            case Kind::soft:
            default:                bend.run (softCurve(), x, n); break;
        }
    }
    /** The curve at rest (pictures, level tables). */
    static float shape (Kind kind, float x) noexcept
    {
        switch (kind)
        {
            case Kind::tube:        return tubeCurve().at (x);
            case Kind::tape:        { static const auto s = coating (96000.0); return s.at (x); }
            case Kind::transformer: return windingCurve().at (x);
            case Kind::diode:       return diodeCurve().at (x);
            case Kind::solid:       return solidCurve().at (x);
            case Kind::soft:
            default:                return softCurve().at (x);
        }
    }

    /** The gain after a drive of `gain` in front: a -6 dBFS peak keeps its level by the curve (the middle of both sides), with a
        trim for what the moving parts do to it, measured with drums, bass and voice so that more drive is denser, not quieter. */
    static float levelAfter (Kind kind, float gain) noexcept
    {
        constexpr float ref = 0.5f;
        const float byCurve = 2.0f * ref / std::max (1.0e-3f, shape (kind, gain * ref) - shape (kind, -gain * ref));
        const float drive = std::clamp (gainToDb (gain) / 24.0f, 0.0f, 1.0f);
        float trim = 0.0f;      // dB
        if (kind == Kind::tube)       trim = 1.6f * std::min (1.0f, 6.0f * drive) + 1.5f * drive * drive;
        else if (kind == Kind::diode) trim = -1.8f * std::clamp (2.0f * drive - 0.4f, 0.0f, 1.0f);
        else if (kind == Kind::tape)  trim = 0.8f * drive * drive;
        return byCurve * dbToGain (trim);
    }

private:
    friend class QuietColour;
    static const Curve& tubeCurve() noexcept    { static const Curve c = triode (0.1f, 0.58f); return c; }
    static const Curve& windingCurve() noexcept { static const Curve c = soft (0.06f); return c; }
    static const Curve& diodeCurve() noexcept   { static const Curve c = diodes (0.6f); return c; }
    static const Curve& softCurve() noexcept    { static const Curve c = soft(); return c; }
    static const Curve& solidCurve() noexcept   { static const Curve c = silicon (0.0f, 1.7f); return c; }
    static Magnetic::Spec coating (double fs) noexcept
    {
        return Magnetic::Spec::make (fs, { 1.8f, 1.2f, 0.8f, 0.5f }, { 0.4f, 0.27f, 0.2f, 0.13f }, { 0.0, 13000.0, 6500.0, 3200.0 }, 0.35, 11000.0, 0.08);
    }
    static Stage::Spec tubeStage (double fs) noexcept
    {
        auto s = Stage::Spec::make (fs, tubeCurve(), 0.55, 0.35, 8.0, 45.0, 0.5, 30.0);
        s.limit = 0.3f;                                 // never far from shape(), however hard it is driven
        return s;
    }
    static Iron::Spec core (double fs) noexcept { return Iron::Spec::make (fs, 1.5, 120.0, 0.4, 0.06); }
    static constexpr double shelfHz[3] = { 4500.0, 1615.0, 13606.0 };
    float high (int i, float x) noexcept { shelf[i] += (x - shelf[i]) * shelfRate[i]; return x - shelf[i]; }

    Stage::Spec tubeSpec;
    Magnetic::Spec tapeSpec;
    Iron::Spec ironSpec;
    Stage stage;
    Magnetic magnetic;
    Iron iron;
    Bend bend;
    float shelf[3] {}, shelfRate[3] {};
};

/** What a Colour does to a signal that is too quiet to bend: the eighth of a sample it comes late, the last tenths of a dB
    in the highs, a tube's cathode in the lows. Colour (g x) / g - QuietColour (x) is what the drive adds and nothing else, for a
    plug-in that leaves its signal alone and adds only that. One channel, prepare() / reset() / process() as Colour. */
class QuietColour
{
public:
    void prepare (double sampleRate) noexcept
    {
        const auto tube = Colour::tubeStage (sampleRate);
        follow = tube.follow;
        followRate = tube.followRate;
        tape.take (Colour::coating (sampleRate));
        const auto iron = Colour::core (sampleRate);
        core.take (iron.core);
        fluxRate = iron.flux;
        for (int i = 0; i < 3; ++i) shelfRate[i] = approachHz (Colour::shelfHz[i], sampleRate);
        reset();
    }
    void reset() noexcept
    {
        mean = {};
        tape.reset();
        core.reset();
        echo = {};
        cathode = flux = shelf[0] = shelf[1] = shelf[2] = 0.0f;
    }
    void process (Colour::Kind kind, float* x, int n) noexcept
    {
        switch (kind)
        {
            case Colour::Kind::tube:
                runTube (x, n);
                break;
            case Colour::Kind::tape:
                for (int i = 0; i < n; ++i)
                {
                    const float y = tape.run (x[i] + 1.8f * high (0, x[i])), z = y - 0.550f * high (1, y);
                    x[i] = z + 1.128f * high (2, z);
                }
                break;
            case Colour::Kind::transformer:
                for (int i = 0; i < n; ++i)
                {
                    flux += (x[i] - flux) * fluxRate;
                    x[i] += core.run (flux) - flux;
                }
                mean.run (x, n);
                break;
            case Colour::Kind::diode:
            case Colour::Kind::solid:
            case Colour::Kind::soft:
            default: mean.run (x, n); break;
        }
    }

private:
    /** A Bend that doesn't bend. */
    struct Mean
    {
        float last = 0.0f;
        Restore restore;
        float run (float x) noexcept { const float y = restore.run (0.5f * (x + last)); last = x; return y; }
        Float4 run (Float4 x) noexcept
        {
            const Float4 y = restore.run (four (0.5f) * (x + oneBack (four (last), x)));
            last = lane (x, 3);
            return y;
        }
        void run (float* x, int n) noexcept
        {
            int i = 0;
            for (; i + 4 <= n; i += 4) store4 (x + i, run (load4 (x + i)));
            for (; i < n; ++i) x[i] = run (x[i]);
        }
    };
    /** The Magnetic below its knee: every layer a straight line, the memory moved by the bias alone. */
    struct Layers
    {
        Float4 share {}, tone {}, played {};
        float move = 0.0f, memory = 0.0f, held = 0.0f, last = 0.0f;
        Restore restore;

        void take (const Magnetic::Spec& s) noexcept
        {
            const Float4 r = four (1.0f) + s.lean * s.lean;
            share = s.weight * s.field / (r * squareRoot (r));
            tone = s.tone;
            memory = s.memory;
            move = s.bias * s.grip / (1.0f + s.bias * s.grip);
        }
        void reset() noexcept { played = four (0.0f); held = last = 0.0f; restore = {}; }
        float run (float x) noexcept
        {
            const float goal = 0.5f * (x + last);
            last = x;
            held += (goal - held) * move;
            played += (four (goal + memory * (held - goal)) - played) * tone;
            return restore.run (sum (share * played));
        }
    };
    float high (int i, float x) noexcept { shelf[i] += (x - shelf[i]) * shelfRate[i]; return x - shelf[i]; }
    /** Stage::run without its grid. */
    void runTube (float* x, int n) noexcept
    {
        auto one = [&] (float& v)
        {
            const float y = mean.run (v - cathode);
            cathode += (follow * echo.heard() - cathode) * followRate;
            echo.put (y);
            v = y;
        };
        int i = 0;
        for (; i < n && ! echo.aligned(); ++i) one (x[i]);
        for (; i + 4 <= n; i += 4)
        {
            const Float4 c = four (cathode), dc = (four (follow) * echo.heard4() - c) * four (followRate);
            cathode += sum (dc);
            const Float4 y = mean.run (load4 (x + i) - (c + before (dc)));
            echo.put4 (y);
            store4 (x + i, y);
        }
        for (; i < n; ++i) one (x[i]);
    }

    Mean mean;
    Layers tape, core;
    Echo echo;
    float follow = 0.0f, followRate = 0.0f, cathode = 0.0f, flux = 0.0f, fluxRate = 0.0f;
    float shelf[3] {}, shelfRate[3] {};
};

} // namespace st::dsp::analog
