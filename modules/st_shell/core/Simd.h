#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#if defined (__clang__) || defined (__GNUC__)
 #if defined (__ARM_NEON) || defined (__aarch64__)
  #include <arm_neon.h>
 #elif defined (__SSE2__)
  #include <emmintrin.h>
 #endif
#else
 #if defined (_M_X64) || defined (_M_AMD64)
  #include <emmintrin.h>
  #define ST_SIMD_SSE2 1
 #endif
#endif
#include <cstdint>

/*  Simd — two small vector types for DSP inner loops: Double2 (a left / right pair of one filter, or two filters at once)
    and Float4 (four samples in a row).

    Write arithmetic with the plain operators (+ - * / and the compound forms): `y = b0 * x + z1` gives each lane exactly
    what the same line written with double / float gives, bit for bit, on every platform (with clang and GCC these ARE the
    compiler's own vector types, so even fused multiply-adds are formed in the same places). That is what makes it possible
    to speed up an existing loop without changing its sound.

    Scalars must be spread first: pair (0.5) * x, not 0.5 * x. roundToFloat() is the (float) cast of scalar double code. */

namespace st::dsp
{

/** Like juce::ScopedNoDenormals, but skips the serialising control-register write (msr fpcr / ldmxcsr) when
    flush-to-zero is already active — which is true on every nested filter/stage call inside processBlock(). */
struct FastNoDenormals
{
   #if defined (__aarch64__)
    std::uint64_t saved = 0;
    bool changed = false;
    FastNoDenormals() noexcept
    {
        std::uint64_t fpcr;
        __asm__ __volatile__ ("mrs %0, fpcr" : "=r" (fpcr));
        constexpr std::uint64_t fz = (1ull << 24);
        if ((fpcr & fz) == 0)
        {
            saved = fpcr;
            changed = true;
            __asm__ __volatile__ ("msr fpcr, %0" : : "r" (fpcr | fz));
        }
    }
    ~FastNoDenormals() noexcept
    {
        if (changed)
            __asm__ __volatile__ ("msr fpcr, %0" : : "r" (saved));
    }
   #elif defined (__SSE2__) || defined (ST_SIMD_SSE2)
    unsigned int saved = 0;
    bool changed = false;
    FastNoDenormals() noexcept
    {
        const unsigned int csr = _mm_getcsr();
        constexpr unsigned int fz = 0x8040u;
        if ((csr & fz) != fz)
        {
            saved = csr;
            changed = true;
            _mm_setcsr (csr | fz);
        }
    }
    ~FastNoDenormals() noexcept
    {
        if (changed)
            _mm_setcsr (saved);
    }
   #else
    FastNoDenormals() noexcept = default;
   #endif
};

#if defined (__clang__) || defined (__GNUC__)

typedef double Double2 __attribute__ ((vector_size (16)));
typedef float  Float4  __attribute__ ((vector_size (16)));

inline Double2 pair (double both) noexcept                { return Double2 { both, both }; }
inline Double2 pair (double first, double second) noexcept { return Double2 { first, second }; }
inline double first (Double2 x) noexcept                  { return x[0]; }
inline double second (Double2 x) noexcept                 { return x[1]; }

inline Float4 four (float all) noexcept                   { return Float4 { all, all, all, all }; }
inline Float4 load4 (const float* p) noexcept             { Float4 v; std::memcpy (&v, p, sizeof (v)); return v; }
inline void store4 (float* p, Float4 v) noexcept          { std::memcpy (p, &v, sizeof (v)); }
inline Float4 larger (Float4 a, Float4 b) noexcept
{
   #if defined (__clang__)
    return __builtin_elementwise_max (a, b);
   #else
    return a > b ? a : b;
   #endif
}
inline Float4 smaller (Float4 a, Float4 b) noexcept
{
   #if defined (__clang__)
    return __builtin_elementwise_min (a, b);
   #else
    return a < b ? a : b;
   #endif
}
inline Float4 magnitude (Float4 a) noexcept
{
   #if defined (__clang__)
    return __builtin_elementwise_abs (a);
   #else
    return a < four (0.0f) ? -a : a;
   #endif
}
inline float lane (Float4 v, int i) noexcept              { return v[i]; }
inline Double2 larger (Double2 a, Double2 b) noexcept
{
   #if defined (__clang__)
    return __builtin_elementwise_max (a, b);
   #else
    return a > b ? a : b;
   #endif
}
inline Double2 magnitude (Double2 a) noexcept
{
   #if defined (__clang__)
    return __builtin_elementwise_abs (a);
   #else
    return a < pair (0.0) ? -a : a;
   #endif
}
/** Per lane: a > b ? x : y. */
inline Float4 ifLarger (Float4 a, Float4 b, Float4 x, Float4 y) noexcept
{
    typedef int Int4 __attribute__ ((vector_size (16)));
    const Int4 mask = (Int4) (a > b);
    return (Float4) (((Int4) x & mask) | ((Int4) y & ~mask));
}
inline Float4 squareRoot (Float4 a) noexcept
{
   #if defined (__ARM_NEON) || defined (__aarch64__)
    return (Float4) vsqrtq_f32 ((float32x4_t) a);
   #elif defined (__SSE2__)
    return (Float4) _mm_sqrt_ps ((__m128) a);
   #else
    return Float4 { std::sqrt (a[0]), std::sqrt (a[1]), std::sqrt (a[2]), std::sqrt (a[3]) };
   #endif
}
/** { a1 a0 a3 a2 }: two stereo pairs with their sides swapped. */
inline Float4 swapPairs (Float4 a) noexcept               { return Float4 { a[1], a[0], a[3], a[2] }; }
/** { a2 a3 a0 a1 } */
inline Float4 swapHalves (Float4 a) noexcept              { return Float4 { a[2], a[3], a[0], a[1] }; }
/** The four values that end one before the end of `a, b`: the last of a, then the first three of b. */
inline Float4 oneBack (Float4 a, Float4 b) noexcept       { return Float4 { a[3], b[0], b[1], b[2] }; }
/** { a0 a1 b0 b1 }: the first pair of each. */
inline Float4 firstPairs (Float4 a, Float4 b) noexcept    { return Float4 { a[0], a[1], b[0], b[1] }; }
/** { a0 a1 b2 b3 } */
inline Float4 joinPairs (Float4 a, Float4 b) noexcept     { return Float4 { a[0], a[1], b[2], b[3] }; }
/** x = result * 2^exponent with the result in [sqrt 1/2, sqrt 2); for normal numbers > 0. */
inline Float4 splitExponent (Float4 x, Float4& exponent) noexcept
{
    typedef int Int4 __attribute__ ((vector_size (16)));
    typedef unsigned int UInt4 __attribute__ ((vector_size (16)));
    const Int4 bits = (Int4) x, k = (bits - 0x3f3504f3) >> 23;
    exponent = __builtin_convertvector (k, Float4);
    return (Float4) ((UInt4) bits - ((UInt4) k << 23));
}
/** 2^n, n (a whole number) given as n + 12582912.0f (= 1.5 * 2^23, which puts n into the lowest bits). */
inline Float4 powerOfTwo (Float4 shifted) noexcept
{
    typedef unsigned int UInt4 __attribute__ ((vector_size (16)));
    return (Float4) (((UInt4) shifted - 0x4b400000u + 127u) << 23);
}
/** Four floats as two pairs of doubles, and back (rounded). */
inline void widen (Float4 x, Double2& firstTwo, Double2& lastTwo) noexcept
{
   #if defined (__aarch64__)
    firstTwo = (Double2) vcvt_f64_f32 (vget_low_f32 ((float32x4_t) x));
    lastTwo = (Double2) vcvt_high_f64_f32 ((float32x4_t) x);
   #else
    typedef float Float2 __attribute__ ((vector_size (8)));
    Float2 a, b;
    std::memcpy (&a, &x, sizeof (a));
    std::memcpy (&b, reinterpret_cast<const char*> (&x) + sizeof (a), sizeof (b));
    firstTwo = __builtin_convertvector (a, Double2);
    lastTwo = __builtin_convertvector (b, Double2);
   #endif
}
inline Float4 narrow (Double2 firstTwo, Double2 lastTwo) noexcept
{
   #if defined (__aarch64__)
    return (Float4) vcvt_high_f32_f64 (vcvt_f32_f64 ((float64x2_t) firstTwo), (float64x2_t) lastTwo);
   #else
    typedef float Float2 __attribute__ ((vector_size (8)));
    const Float2 a = __builtin_convertvector (firstTwo, Float2), b = __builtin_convertvector (lastTwo, Float2);
    return Float4 { a[0], a[1], b[0], b[1] };
   #endif
}
inline Double2 zipLow (Double2 a, Double2 b) noexcept
{
   #if defined (__aarch64__)
    return (Double2) vzip1q_f64 ((float64x2_t) a, (float64x2_t) b);
   #elif defined (__clang__)
    return __builtin_shufflevector (a, b, 0, 2);
   #else
    return Double2 { a[0], b[0] };
   #endif
}
inline Double2 zipHigh (Double2 a, Double2 b) noexcept
{
   #if defined (__aarch64__)
    return (Double2) vzip2q_f64 ((float64x2_t) a, (float64x2_t) b);
   #elif defined (__clang__)
    return __builtin_shufflevector (a, b, 1, 3);
   #else
    return Double2 { a[1], b[1] };
   #endif
}
inline Double2 roundToFloat (Double2 a) noexcept
{
   #if defined (__aarch64__)
    return (Double2) vcvt_f64_f32 (vcvt_f32_f64 ((float64x2_t) a));
   #else
    typedef float Float2 __attribute__ ((vector_size (8)));
    return __builtin_convertvector (__builtin_convertvector (a, Float2), Double2);
   #endif
}

#elif defined (ST_SIMD_SSE2)

struct Double2
{
    __m128d v;
    Double2() noexcept = default;
    Double2 (__m128d x) noexcept : v (x) {}
    Double2 operator-() const noexcept { return _mm_xor_pd (v, _mm_set1_pd (-0.0)); }
    double operator[] (int i) const noexcept { return _mm_cvtsd_f64 (i == 0 ? v : _mm_unpackhi_pd (v, v)); }
};
inline Double2 operator+ (Double2 a, Double2 b) noexcept { return _mm_add_pd (a.v, b.v); }
inline Double2 operator- (Double2 a, Double2 b) noexcept { return _mm_sub_pd (a.v, b.v); }
inline Double2 operator* (Double2 a, Double2 b) noexcept { return _mm_mul_pd (a.v, b.v); }
inline Double2 operator/ (Double2 a, Double2 b) noexcept { return _mm_div_pd (a.v, b.v); }

struct Float4
{
    __m128 v;
    Float4() noexcept = default;
    Float4 (__m128 x) noexcept : v (x) {}
    Float4 operator-() const noexcept { return _mm_xor_ps (v, _mm_set1_ps (-0.0f)); }
};
inline Float4 operator+ (Float4 a, Float4 b) noexcept { return _mm_add_ps (a.v, b.v); }
inline Float4 operator- (Float4 a, Float4 b) noexcept { return _mm_sub_ps (a.v, b.v); }
inline Float4 operator* (Float4 a, Float4 b) noexcept { return _mm_mul_ps (a.v, b.v); }
inline Float4 operator/ (Float4 a, Float4 b) noexcept { return _mm_div_ps (a.v, b.v); }

inline Double2 pair (double both) noexcept                { return _mm_set1_pd (both); }
inline Double2 pair (double first, double second) noexcept { return _mm_set_pd (second, first); }
inline double first (Double2 x) noexcept                  { return _mm_cvtsd_f64 (x.v); }
inline double second (Double2 x) noexcept                 { return _mm_cvtsd_f64 (_mm_unpackhi_pd (x.v, x.v)); }

inline Float4 four (float all) noexcept                   { return _mm_set1_ps (all); }
inline Float4 load4 (const float* p) noexcept             { return _mm_loadu_ps (p); }
inline void store4 (float* p, Float4 x) noexcept          { _mm_storeu_ps (p, x.v); }
inline Float4 larger (Float4 a, Float4 b) noexcept        { return _mm_max_ps (a.v, b.v); }
inline Float4 smaller (Float4 a, Float4 b) noexcept       { return _mm_min_ps (a.v, b.v); }
inline Float4 magnitude (Float4 a) noexcept               { return _mm_andnot_ps (_mm_set1_ps (-0.0f), a.v); }
inline float lane (Float4 x, int i) noexcept              { alignas (16) float t[4]; _mm_store_ps (t, x.v); return t[i]; }
inline Double2 larger (Double2 a, Double2 b) noexcept     { return _mm_max_pd (a.v, b.v); }
inline Double2 magnitude (Double2 a) noexcept             { return _mm_andnot_pd (_mm_set1_pd (-0.0), a.v); }
inline Float4 ifLarger (Float4 a, Float4 b, Float4 x, Float4 y) noexcept
{
    const __m128 mask = _mm_cmpgt_ps (a.v, b.v);
    return _mm_or_ps (_mm_and_ps (mask, x.v), _mm_andnot_ps (mask, y.v));
}
inline Float4 squareRoot (Float4 a) noexcept              { return _mm_sqrt_ps (a.v); }
inline Float4 swapPairs (Float4 a) noexcept               { return _mm_shuffle_ps (a.v, a.v, _MM_SHUFFLE (2, 3, 0, 1)); }
inline Float4 swapHalves (Float4 a) noexcept              { return _mm_shuffle_ps (a.v, a.v, _MM_SHUFFLE (1, 0, 3, 2)); }
inline Float4 oneBack (Float4 a, Float4 b) noexcept       { return _mm_move_ss (_mm_shuffle_ps (b.v, b.v, _MM_SHUFFLE (2, 1, 0, 0)), _mm_shuffle_ps (a.v, a.v, _MM_SHUFFLE (3, 3, 3, 3))); }
inline Float4 firstPairs (Float4 a, Float4 b) noexcept    { return _mm_movelh_ps (a.v, b.v); }
inline Float4 joinPairs (Float4 a, Float4 b) noexcept     { return _mm_shuffle_ps (a.v, b.v, _MM_SHUFFLE (3, 2, 1, 0)); }
inline Float4 splitExponent (Float4 x, Float4& exponent) noexcept
{
    const __m128i bits = _mm_castps_si128 (x.v), k = _mm_srai_epi32 (_mm_sub_epi32 (bits, _mm_set1_epi32 (0x3f3504f3)), 23);
    exponent = _mm_cvtepi32_ps (k);
    return _mm_castsi128_ps (_mm_sub_epi32 (bits, _mm_slli_epi32 (k, 23)));
}
inline Float4 powerOfTwo (Float4 shifted) noexcept
{
    return _mm_castsi128_ps (_mm_slli_epi32 (_mm_add_epi32 (_mm_castps_si128 (shifted.v), _mm_set1_epi32 (127 - 0x4b400000)), 23));
}
inline void widen (Float4 x, Double2& firstTwo, Double2& lastTwo) noexcept
{
    firstTwo = _mm_cvtps_pd (x.v);
    lastTwo = _mm_cvtps_pd (_mm_movehl_ps (x.v, x.v));
}
inline Float4 narrow (Double2 a, Double2 b) noexcept      { return _mm_movelh_ps (_mm_cvtpd_ps (a.v), _mm_cvtpd_ps (b.v)); }
inline Double2 zipLow (Double2 a, Double2 b) noexcept     { return _mm_unpacklo_pd (a.v, b.v); }
inline Double2 zipHigh (Double2 a, Double2 b) noexcept    { return _mm_unpackhi_pd (a.v, b.v); }
inline Double2 roundToFloat (Double2 a) noexcept          { return _mm_cvtps_pd (_mm_cvtpd_ps (a.v)); }

#else   // any other processor with this compiler: the same thing in plain code

struct Double2
{
    double d[2];
    Double2 operator-() const noexcept { return { { -d[0], -d[1] } }; }
    double operator[] (int i) const noexcept { return d[i]; }
};
struct Float4
{
    float d[4];
    Float4 operator-() const noexcept { return { { -d[0], -d[1], -d[2], -d[3] } }; }
};

#define ST_SIMD_OP(op) \
inline Double2 operator op (Double2 a, Double2 b) noexcept { return { { a.d[0] op b.d[0], a.d[1] op b.d[1] } }; } \
inline Float4  operator op (Float4 a, Float4 b) noexcept   { return { { a.d[0] op b.d[0], a.d[1] op b.d[1], a.d[2] op b.d[2], a.d[3] op b.d[3] } }; }
ST_SIMD_OP (+) ST_SIMD_OP (-) ST_SIMD_OP (*) ST_SIMD_OP (/)
#undef ST_SIMD_OP

inline Double2 pair (double both) noexcept                { return { { both, both } }; }
inline Double2 pair (double first, double second) noexcept { return { { first, second } }; }
inline double first (Double2 x) noexcept                  { return x.d[0]; }
inline double second (Double2 x) noexcept                 { return x.d[1]; }

inline Float4 four (float a) noexcept                     { return { { a, a, a, a } }; }
inline Float4 load4 (const float* p) noexcept             { return { { p[0], p[1], p[2], p[3] } }; }
inline void store4 (float* p, Float4 x) noexcept          { std::copy (x.d, x.d + 4, p); }
inline Float4 larger (Float4 a, Float4 b) noexcept        { for (int i = 0; i < 4; ++i) a.d[i] = std::max (a.d[i], b.d[i]); return a; }
inline Float4 smaller (Float4 a, Float4 b) noexcept       { for (int i = 0; i < 4; ++i) a.d[i] = std::min (a.d[i], b.d[i]); return a; }
inline Float4 magnitude (Float4 a) noexcept               { for (auto& x : a.d) x = std::abs (x); return a; }
inline float lane (Float4 x, int i) noexcept              { return x.d[i]; }
inline Double2 larger (Double2 a, Double2 b) noexcept     { return { { std::max (a.d[0], b.d[0]), std::max (a.d[1], b.d[1]) } }; }
inline Double2 magnitude (Double2 a) noexcept             { return { { std::abs (a.d[0]), std::abs (a.d[1]) } }; }
inline Float4 ifLarger (Float4 a, Float4 b, Float4 x, Float4 y) noexcept { for (int i = 0; i < 4; ++i) if (! (a.d[i] > b.d[i])) x.d[i] = y.d[i]; return x; }
inline Float4 squareRoot (Float4 a) noexcept              { for (auto& x : a.d) x = std::sqrt (x); return a; }
inline Float4 swapPairs (Float4 a) noexcept               { return { { a.d[1], a.d[0], a.d[3], a.d[2] } }; }
inline Float4 swapHalves (Float4 a) noexcept              { return { { a.d[2], a.d[3], a.d[0], a.d[1] } }; }
inline Float4 oneBack (Float4 a, Float4 b) noexcept       { return { { a.d[3], b.d[0], b.d[1], b.d[2] } }; }
inline Float4 firstPairs (Float4 a, Float4 b) noexcept    { return { { a.d[0], a.d[1], b.d[0], b.d[1] } }; }
inline Float4 joinPairs (Float4 a, Float4 b) noexcept     { return { { a.d[0], a.d[1], b.d[2], b.d[3] } }; }
inline Float4 splitExponent (Float4 x, Float4& exponent) noexcept
{
    for (int i = 0; i < 4; ++i)
    {
        int e = 0;
        float m = std::frexp (x.d[i], &e);                                                // [1/2, 1)
        if (m < 0.70710677f) { m *= 2.0f; --e; }
        x.d[i] = m;
        exponent.d[i] = (float) e;
    }
    return x;
}
inline Float4 powerOfTwo (Float4 shifted) noexcept        { for (auto& x : shifted.d) x = std::ldexp (1.0f, (int) (x - 12582912.0f)); return shifted; }
inline void widen (Float4 x, Double2& a, Double2& b) noexcept { a = { { x.d[0], x.d[1] } }; b = { { x.d[2], x.d[3] } }; }
inline Float4 narrow (Double2 a, Double2 b) noexcept      { return { { (float) a.d[0], (float) a.d[1], (float) b.d[0], (float) b.d[1] } }; }
inline Double2 zipLow (Double2 a, Double2 b) noexcept     { return { { a.d[0], b.d[0] } }; }
inline Double2 zipHigh (Double2 a, Double2 b) noexcept    { return { { a.d[1], b.d[1] } }; }
inline Double2 roundToFloat (Double2 a) noexcept          { return { { (double) (float) a.d[0], (double) (float) a.d[1] } }; }

#endif

#if ! (defined (__clang__) || defined (__GNUC__))
inline Double2& operator+= (Double2& a, Double2 b) noexcept { return a = a + b; }
inline Double2& operator-= (Double2& a, Double2 b) noexcept { return a = a - b; }
inline Double2& operator*= (Double2& a, Double2 b) noexcept { return a = a * b; }
inline Float4& operator+= (Float4& a, Float4 b) noexcept    { return a = a + b; }
inline Float4& operator-= (Float4& a, Float4 b) noexcept    { return a = a - b; }
inline Float4& operator*= (Float4& a, Float4 b) noexcept    { return a = a * b; }
#endif

/** The four lanes added up. */
inline float sum (Float4 x) noexcept     { return (lane (x, 0) + lane (x, 1)) + (lane (x, 2) + lane (x, 3)); }
/** The largest of the four lanes. */
inline float largest (Float4 x) noexcept { return std::max (std::max (lane (x, 0), lane (x, 1)), std::max (lane (x, 2), lane (x, 3))); }

/** Four rows become four columns: a = { a0 b0 c0 d0 }, b = { a1 b1 c1 d1 } and so on. */
inline void transpose (Float4& a, Float4& b, Float4& c, Float4& d) noexcept
{
   #if defined (__clang__)
    const Float4 ab = __builtin_shufflevector (a, b, 0, 4, 1, 5), ab2 = __builtin_shufflevector (a, b, 2, 6, 3, 7);
    const Float4 cd = __builtin_shufflevector (c, d, 0, 4, 1, 5), cd2 = __builtin_shufflevector (c, d, 2, 6, 3, 7);
    a = __builtin_shufflevector (ab, cd, 0, 1, 4, 5);
    b = __builtin_shufflevector (ab, cd, 2, 3, 6, 7);
    c = __builtin_shufflevector (ab2, cd2, 0, 1, 4, 5);
    d = __builtin_shufflevector (ab2, cd2, 2, 3, 6, 7);
   #elif defined (ST_SIMD_SSE2)
    _MM_TRANSPOSE4_PS (a.v, b.v, c.v, d.v);
   #else
    float m[4][4];
    store4 (m[0], a); store4 (m[1], b); store4 (m[2], c); store4 (m[3], d);
    for (int i = 0; i < 4; ++i)
        for (int j = i + 1; j < 4; ++j) std::swap (m[i][j], m[j][i]);
    a = load4 (m[0]); b = load4 (m[1]); c = load4 (m[2]); d = load4 (m[3]);
   #endif
}

/** True if every value of a block equals the first one: something that could move is at rest (NaN is never at rest). */
inline bool allTheSame (const float* x, int numSamples) noexcept
{
    const float first = x[0];
    for (int i = 0; i < numSamples; i += 16)
    {
        int different = 0;
        for (int k = i, end = std::min (numSamples, i + 16); k < end; ++k) different |= (int) ! (x[k] >= first && x[k] <= first);
        if (different != 0) return false;
    }
    return true;
}

/** Loudest sample (absolute value) of a block. */
inline float peakOf (const float* x, int numSamples) noexcept
{
    int i = 0;
    float peak = 0.0f;
    if (numSamples >= 8)
    {
        Float4 a = four (0.0f), b = a;
        for (; i + 8 <= numSamples; i += 8)
        {
            a = larger (a, magnitude (load4 (x + i)));
            b = larger (b, magnitude (load4 (x + i + 4)));
        }
        peak = largest (larger (a, b));
    }
    for (; i < numSamples; ++i) peak = std::max (peak, std::abs (x[i]));
    return peak;
}

} // namespace st::dsp
