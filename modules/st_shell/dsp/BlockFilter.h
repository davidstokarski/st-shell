#pragma once

#include "../core/Simd.h"

/*  BlockFilter — first and second order filters four samples per step.

    A recursive filter normally waits for its last output before it can go on, some ten cycles per sample however fast the
    processor is. While the coefficients stand still, the state four samples later and the four outputs in between can be
    written as one matrix product of the state now and the four inputs, and then the processor has plenty to do at once:
    two to four times as fast.

    The state is the filter's own (that of the ordinary form), so the two forms can take turns from block to block. The
    result is the same up to the rounding of double arithmetic, i.e. after the rounding to float nearly always the same
    bits. Biquad, Svf, OnePole, DcBlocker and EqCascade use it in process(). The matrices are worked out anew in every
    call, which costs about as much as two samples of the ordinary loop. */

namespace st::dsp
{

/** The shortest block that is quicker this way. (ST_BLOCK_FILTER_FROM=1000000 switches to the ordinary loops, to compare
    the two, see tools/bench.) */
#ifndef ST_BLOCK_FILTER_FROM
 #define ST_BLOCK_FILTER_FROM 4
#endif
inline constexpr int kBlockFrom = ST_BLOCK_FILTER_FROM;

/** s' = A s + B x,  y = C s + D x, two states. */
struct BlockSection
{
    double a11 = 0.0, a12 = 0.0, a21 = 0.0, a22 = 0.0, b1 = 0.0, b2 = 0.0, c1 = 0.0, c2 = 0.0, d = 1.0;

    /** Filters channels x[0..numChannels) in place; states[ch] points at that channel's two states. */
    template <int numChannels>
    void process (double* const* s1, double* const* s2, float* const* x, int n) const noexcept
    {
        // powers of A applied to B, and C applied to powers of A
        const double p1 = a11 * b1 + a12 * b2, p2 = a21 * b1 + a22 * b2;              // A B
        const double q1 = a11 * p1 + a12 * p2, q2 = a21 * p1 + a22 * p2;              // A^2 B
        const double r1 = a11 * q1 + a12 * q2, r2 = a21 * q1 + a22 * q2;              // A^3 B
        const double d1 = c1 * a11 + c2 * a21, d2 = c1 * a12 + c2 * a22;              // C A
        const double e1 = d1 * a11 + d2 * a21, e2 = d1 * a12 + d2 * a22;              // C A^2
        const double f1 = e1 * a11 + e2 * a21, f2 = e1 * a12 + e2 * a22;              // C A^3
        const double m11 = a11 * a11 + a12 * a21, m12 = a11 * a12 + a12 * a22, m21 = a21 * a11 + a22 * a21, m22 = a21 * a12 + a22 * a22;
        const double h1 = c1 * b1 + c2 * b2, h2 = d1 * b1 + d2 * b2, h3 = e1 * b1 + e2 * b2;

        const Double2 stateA = pair (m11 * m11 + m12 * m21, m21 * m11 + m22 * m21), stateB = pair (m11 * m12 + m12 * m22, m21 * m12 + m22 * m22);
        const Double2 in0 = pair (r1, r2), in1 = pair (q1, q2), in2 = pair (p1, p2), in3 = pair (b1, b2);
        const Double2 out01A = pair (c1, d1), out01B = pair (c2, d2), out23A = pair (e1, f1), out23B = pair (e2, f2);
        const Double2 t0 = pair (d, h1), t1 = pair (0.0, d), t2 = pair (h2, h3), t3 = pair (h1, h2);

        Double2 s[numChannels];
        for (int c = 0; c < numChannels; ++c) s[c] = pair (*s1[c], *s2[c]);
        int i = 0;
        for (; i + 4 <= n; i += 4)
            for (int c = 0; c < numChannels; ++c)
            {
                Double2 x01, x23;
                widen (load4 (x[c] + i), x01, x23);
                const Double2 x0 = pair (first (x01)), x1 = pair (second (x01)), x2 = pair (first (x23)), x3 = pair (second (x23));
                const Double2 sa = pair (first (s[c])), sb = pair (second (s[c]));
                const Double2 y01 = t0 * x0 + t1 * x1 + out01A * sa + out01B * sb;
                const Double2 y23 = t2 * x0 + t3 * x1 + t0 * x2 + t1 * x3 + out23A * sa + out23B * sb;
                s[c] = in0 * x0 + in1 * x1 + in2 * x2 + in3 * x3 + stateA * sa + stateB * sb;
                store4 (x[c] + i, narrow (y01, y23));
            }
        for (int c = 0; c < numChannels; ++c)
        {
            double sa = first (s[c]), sb = second (s[c]);
            for (int k = i; k < n; ++k)
            {
                const double v = x[c][k];
                x[c][k] = (float) (c1 * sa + c2 * sb + d * v);
                const double next = a11 * sa + a12 * sb + b1 * v;
                sb = a21 * sa + a22 * sb + b2 * v;
                sa = next;
            }
            *s1[c] = flushDenormal (sa);
            *s2[c] = flushDenormal (sb);
        }
    }

    void process (double& s1, double& s2, float* x, int n) const noexcept
    {
        double* const a[1] { &s1 };
        double* const b[1] { &s2 };
        float* const data[1] { x };
        process<1> (a, b, data, n);
    }
};

/** s' = a s + b x,  y = c s + d x, one state. */
struct BlockPole
{
    double a = 0.0, b = 0.0, c = 0.0, d = 1.0;

    template <int numChannels>
    void process (double* const* states, float* const* x, int n) const noexcept
    {
        const double a2 = a * a, h1 = c * b, h2 = h1 * a, h3 = h2 * a;
        const Double2 stateGain = pair (a2 * a2), in01 = pair (a2 * a * b, a2 * b), in23 = pair (a * b, b);
        const Double2 out01 = pair (c, c * a), out23 = pair (c * a2, c * a2 * a);
        const Double2 t0 = pair (d, h1), t1 = pair (0.0, d), t2 = pair (h2, h3), t3 = pair (h1, h2);

        Double2 s[numChannels];                        // the state in both lanes
        for (int k = 0; k < numChannels; ++k) s[k] = pair (*states[k]);
        int i = 0;
        for (; i + 4 <= n; i += 4)
            for (int k = 0; k < numChannels; ++k)
            {
                Double2 x01, x23;
                widen (load4 (x[k] + i), x01, x23);
                const Double2 x0 = pair (first (x01)), x1 = pair (second (x01)), x2 = pair (first (x23)), x3 = pair (second (x23));
                const Double2 y01 = t0 * x0 + t1 * x1 + out01 * s[k];
                const Double2 y23 = t2 * x0 + t3 * x1 + t0 * x2 + t1 * x3 + out23 * s[k];
                const Double2 in = in01 * x01 + in23 * x23;
                s[k] = pair (first (in) + second (in)) + stateGain * s[k];
                store4 (x[k] + i, narrow (y01, y23));
            }
        for (int k = 0; k < numChannels; ++k)
        {
            double state = first (s[k]);
            for (int j = i; j < n; ++j)
            {
                const double v = x[k][j];
                x[k][j] = (float) (c * state + d * v);
                state = a * state + b * v;
            }
            *states[k] = flushDenormal (state);
        }
    }

    void process (double& state, float* x, int n) const noexcept
    {
        double* const s[1] { &state };
        float* const data[1] { x };
        process<1> (s, data, n);
    }
};

} // namespace st::dsp
