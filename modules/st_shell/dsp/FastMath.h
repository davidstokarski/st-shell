#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#include "../core/Simd.h"

/*  FastMath — exp, log, tanh, sine and power curves for sample loops.

    Single-precision versions that are as good as the standard library's to the last bit or two (relative error below
    2.5e-7, about -132 dB; tests check it) but have no branches and no calls: written into a plain loop over a block, the
    compiler works on four samples at once. Use them per sample; std:: functions are fine for settings.

    Arguments: quickExp clamps to [-87, 88]. quickLog needs a normal number > 0 (guard with a floor). */

namespace st::dsp
{

inline float quickExp (float x) noexcept
{
    x = x < -87.0f ? -87.0f : x;
    x = x > 88.0f ? 88.0f : x;
    constexpr float shift = 12582912.0f;                   // 1.5 * 2^23: adding it rounds to a whole number
    const float t = x * 1.44269504088896341f + shift;
    const float n = t - shift;
    float r = x - n * 0.693359375f;
    r = r + n * 2.12194440e-4f;
    float p = 1.9875691500e-4f;
    p = p * r + 1.3981999507e-3f;
    p = p * r + 8.3334519073e-3f;
    p = p * r + 4.1665795894e-2f;
    p = p * r + 1.6666665459e-1f;
    p = p * r + 5.0000001201e-1f;
    const float y = 1.0f + (r + r * r * p);
    const std::int32_t e = (std::bit_cast<std::int32_t> (t) - std::bit_cast<std::int32_t> (shift) + 127) << 23;
    return y * std::bit_cast<float> (e);
}

inline float quickLog (float x) noexcept
{
    const std::int32_t ix = std::bit_cast<std::int32_t> (x);
    const std::int32_t k = (ix - 0x3f3504f3) >> 23;        // power of two, so that the rest is in [sqrt 1/2, sqrt 2)
    const float f = std::bit_cast<float> (ix - k * (1 << 23)) - 1.0f;
    const float e = (float) k;
    const float z = f * f;
    float p = 7.0376836292e-2f;
    p = p * f - 1.1514610310e-1f;
    p = p * f + 1.1676998740e-1f;
    p = p * f - 1.2420140846e-1f;
    p = p * f + 1.4249322787e-1f;
    p = p * f - 1.6668057665e-1f;
    p = p * f + 2.0000714765e-1f;
    p = p * f - 2.4999993993e-1f;
    p = p * f + 3.3333331174e-1f;
    float y = f * z * p;
    y = y - e * 2.12194440e-4f;
    y = y - 0.5f * z;
    return (f + y) + e * 0.693359375f;
}

inline float quickTanh (float x) noexcept
{
    const float a = std::abs (x), z = x * x;
    float p = -5.70498872745e-3f;
    p = p * z + 2.06390887954e-2f;
    p = p * z - 5.37397155531e-2f;
    p = p * z + 1.33314422036e-1f;
    p = p * z - 3.33332819422e-1f;
    const float close = x + x * z * p;
    const float big = 1.0f - 2.0f / (quickExp (a + a) + 1.0f);
    const float wide = x < 0.0f ? -big : big;
    return a < 0.625f ? close : wide;
}

/** sin (2 pi turns), for oscillators that keep their phase as a double (|turns| < 1e9): within 1e-11. */
inline double quickSine (double turns) noexcept
{
    constexpr double shift = 6755399441055744.0;            // 1.5 * 2^52: adding it rounds to a whole number
    const double nearest = (turns + shift) - shift;
    const double x = turns - nearest, a = std::abs (x);     // -0.5 .. 0.5
    const double y = a > 0.25 ? 0.5 - a : a, z = y * y;
    double p = 0.10422916220813978;
    p = p * z - 0.7181223017785006;
    p = p * z + 3.8199525848482803;
    p = p * z - 15.094642576822984;
    p = p * z + 42.058693944897634;
    p = p * z - 76.70585975306136;
    p = p * z + 81.60524927607504;
    p = p * z - 41.341702240399755;
    p = p * z + 6.283185307179586;
    const double s = y * p;
    return x < 0.0 ? -s : s;
}

/** 2^x in double precision, within 1e-11 (|x| < 1000): where the last bit of a float counts, as in a modulated delay time. */
inline double quickExp2 (double x) noexcept
{
    constexpr double shift = 6755399441055744.0;
    const double t = x + shift, n = t - shift;
    const double r = (x - n) * 0.6931471805599453;          // -0.35 .. 0.35
    double p = 2.755731922398589e-6;
    p = p * r + 2.48015873015873e-5;
    p = p * r + 1.984126984126984e-4;
    p = p * r + 1.388888888888889e-3;
    p = p * r + 8.333333333333333e-3;
    p = p * r + 4.1666666666666664e-2;
    p = p * r + 1.6666666666666666e-1;
    p = p * r + 0.5;
    p = p * r + 1.0;
    p = p * r + 1.0;
    const std::int64_t e = (std::bit_cast<std::int64_t> (t) - std::bit_cast<std::int64_t> (shift) + 1023) * (std::int64_t { 1 } << 52);
    return p * std::bit_cast<double> (e);
}

//==============================================================================
/*  Gain and dB, four values per call. Their polynomials are worked out side by side instead of term after term, and they
    work in dB all the way, which takes half as long until the result is there: made for loops where the next sample waits
    for it, like a detector that hears its own output. As accurate as the others. */

/** Gain (a normal number > 0) -> dB, without a floor. */
inline Float4 quickGainToDb (Float4 gain) noexcept
{
    Float4 e;
    const Float4 f = splitExponent (gain, e) - four (1.0f);
    const Float4 f2 = f * f, f4 = f2 * f2;
    const Float4 a = four (8.68588964f) + f * four (-4.34294482f), b = four (2.89529636f) + f * four (-2.17147189f);
    const Float4 c = four (1.73724001f) + f * four (-1.44776909f), d = four (1.23768045f) + f * four (-1.07879973f);
    const Float4 g = four (1.01425122f) + f * four (-1.00014634f);
    const Float4 low = (a + f2 * b) + f4 * (c + f2 * d), high = g + f2 * four (0.611285433f);
    return e * four (6.02059991f) + f * (low + (f4 * f4) * high);
}

/** dB -> gain, for |db| < 700. */
inline Float4 quickDbToGain (Float4 db) noexcept
{
    const Float4 shift = four (12582912.0f);
    const Float4 x = db * four (0.16609640474436813f), t = x + shift, f = x - (t - shift), f2 = f * f;
    const Float4 a = four (1.0f) + f * four (0.6931471805599453f), b = four (0.2402265069591007f) + f * four (0.05550410866482158f);
    const Float4 c = four (0.009618129107628477f) + f * four (0.0013333558146428443f), d = four (0.00015403530393381608f) + f * four (0.000015252733804059841f);
    return ((a + f2 * b) + (f2 * f2) * (c + f2 * d)) * powerOfTwo (t);
}

/** exp(x) for four floats, clamped to [-87, 88]. */
inline Float4 quickExp (Float4 x) noexcept
{
    x = larger (smaller (x, four (88.0f)), four (-87.0f));
    const Float4 shift = four (12582912.0f);
    const Float4 t = x * four (1.44269504088896341f) + shift;
    const Float4 n = t - shift;
    Float4 r = x - n * four (0.693359375f);
    r = r + n * four (2.12194440e-4f);
    const Float4 r2 = r * r;
    const Float4 a = four (1.0f) + r;
    const Float4 b = four (5.0000001201e-1f) + r * four (1.6666665459e-1f);
    const Float4 c = four (4.1665795894e-2f) + r * four (8.3334519073e-3f);
    const Float4 d = four (1.3981999507e-3f) + r * four (1.9875691500e-4f);
    return (a + r2 * (b + r2 * (c + r2 * d))) * powerOfTwo (t);
}

/** tanh(x) for four floats (exact to ~1e-6). */
inline Float4 quickTanh (Float4 x) noexcept
{
    const Float4 a = magnitude (x), z = x * x, z2 = z * z;
    const Float4 c0 = four (-3.33332819422e-1f) + z * four (1.33314422036e-1f);
    const Float4 c1 = four (-5.37397155531e-2f) + z * four (2.06390887954e-2f);
    const Float4 p = c0 + z2 * (c1 + z2 * four (-5.70498872745e-3f));
    const Float4 close = x + (x * z) * p;
    const Float4 big = four (1.0f) - four (2.0f) / (quickExp (a + a) + four (1.0f));
    const Float4 wide = ifLarger (four (0.0f), x, -big, big);
    return ifLarger (four (0.625f), a, close, wide);
}

/** ln(x) for four positive normal floats. */
inline Float4 quickLog (Float4 x) noexcept
{
    return quickGainToDb (x) * four (0.11512925464970228f);
}

/** base^exponent for base >= 0 (0 gives 0). */
inline float quickPow (float base, float exponent) noexcept
{
    const float b = base > 1.0e-30f ? base : 1.0e-30f;
    const float y = quickExp (exponent * quickLog (b));
    return base > 1.0e-30f ? y : 0.0f;
}

/** dB -> gain: dbToGain() for sample loops. */
inline float quickDbToGain (float db) noexcept { return quickExp (db * 0.11512925464970228f); }

/** Gain -> dB, not below floorDb: gainToDb() for sample loops. */
inline float quickGainToDb (float gain, float floorDb = -120.0f) noexcept
{
    const float g = gain > 1.0e-30f ? gain : 1.0e-30f;
    const float db = 8.685889638065035f * quickLog (g);
    return db > floorDb ? db : floorDb;
}

//==============================================================================
/** out[i] = quickDbToGain (db[i]); out may be db. */
inline void dbToGain (const float* db, float* out, int numSamples) noexcept
{
    const Float4 lo = four (-755.0f), hi = four (764.0f);
    int i = 0;
    for (; i + 8 <= numSamples; i += 8)
    {
        const Float4 a = larger (smaller (load4 (db + i), hi), lo);
        const Float4 b = larger (smaller (load4 (db + i + 4), hi), lo);
        store4 (out + i, quickDbToGain (a));
        store4 (out + i + 4, quickDbToGain (b));
    }
    for (; i + 4 <= numSamples; i += 4)
        store4 (out + i, quickDbToGain (larger (smaller (load4 (db + i), hi), lo)));
    for (; i < numSamples; ++i)
        out[i] = quickDbToGain (db[i]);
}

/** out[i] = quickGainToDb (gain[i]); out may be gain. */
inline void gainToDb (const float* gain, float* out, int numSamples, float floorDb = -120.0f) noexcept
{
    const Float4 tiny = four (1.0e-30f), floor = four (floorDb);
    int i = 0;
    for (; i + 8 <= numSamples; i += 8)
    {
        const Float4 a = larger (load4 (gain + i), tiny);
        const Float4 b = larger (load4 (gain + i + 4), tiny);
        store4 (out + i, larger (quickGainToDb (a), floor));
        store4 (out + i + 4, larger (quickGainToDb (b), floor));
    }
    for (; i + 4 <= numSamples; i += 4)
        store4 (out + i, larger (quickGainToDb (larger (load4 (gain + i), tiny)), floor));
    for (; i < numSamples; ++i)
        out[i] = quickGainToDb (gain[i], floorDb);
}

/** data[i] *= gain of db[i] (a gain computer's result applied to audio). */
inline void applyGainDb (float* data, const float* db, int numSamples) noexcept
{
    const Float4 lo = four (-755.0f), hi = four (764.0f);
    int i = 0;
    for (; i + 8 <= numSamples; i += 8)
    {
        const Float4 ga = quickDbToGain (larger (smaller (load4 (db + i), hi), lo));
        const Float4 gb = quickDbToGain (larger (smaller (load4 (db + i + 4), hi), lo));
        store4 (data + i, load4 (data + i) * ga);
        store4 (data + i + 4, load4 (data + i + 4) * gb);
    }
    for (; i + 4 <= numSamples; i += 4)
        store4 (data + i, load4 (data + i) * quickDbToGain (larger (smaller (load4 (db + i), hi), lo)));
    for (; i < numSamples; ++i)
        data[i] *= quickDbToGain (db[i]);
}

} // namespace st::dsp
