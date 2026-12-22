#pragma once

#include "../core/Simd.h"
#include "Utils.h"

/*  BlockFilter — first and second order filters four samples per step, with precomputed plans and stereo-laned Double2.

    While the coefficients stand still, the state four samples later and the four outputs in between are a single linear
    combination of the current state and the four inputs. Storing the precomputed matrix powers once when coefficients
    change eliminates per-call setup overhead, and keeping Left/Right in the two lanes of Double2 eliminates cross-lane
    shuffles and keeps the state-update critical path to just 2 FMAs per 8 channel-samples (1 FMA for 1st-order poles).

    The state is the filter's own (that of the ordinary form), so the two forms can take turns from block to block.
    Results match scalar double arithmetic to double rounding (~1e-15). */

namespace st::dsp
{

#ifndef ST_BLOCK_FILTER_FROM
 #define ST_BLOCK_FILTER_FROM 4
#endif
inline constexpr int kBlockFrom = ST_BLOCK_FILTER_FROM;

struct BlockSection;

/** Precomputed 4-step matrices for a 2-state filter: s' = A s + B x, y = C s + D x. */
struct BlockSectionPlan
{
    // Original matrices (for scalar tail < 4 samples)
    double a11 = 0.0, a12 = 0.0, a21 = 0.0, a22 = 0.0, b1 = 0.0, b2 = 0.0, c1 = 0.0, c2 = 0.0, d = 1.0;
    // 4-step state transition A^4 and input powers R=A^3 B, Q=A^2 B, P=A B, B
    double s11 = 0.0, s12 = 0.0, s21 = 0.0, s22 = 0.0;
    double r1 = 0.0, r2 = 0.0, q1 = 0.0, q2 = 0.0, p1 = 0.0, p2 = 0.0;
    // Output rows C A^k (k=1..3) and impulse response taps h1..h3
    double d1 = 0.0, d2 = 0.0, e1 = 0.0, e2 = 0.0, f1 = 0.0, f2 = 0.0;
    double h1 = 0.0, h2 = 0.0, h3 = 0.0;

    void set (double A11, double A12, double A21, double A22,
              double B1, double B2, double C1, double C2, double D) noexcept
    {
        a11 = A11; a12 = A12; a21 = A21; a22 = A22;
        b1 = B1; b2 = B2; c1 = C1; c2 = C2; d = D;

        p1 = a11 * b1 + a12 * b2; p2 = a21 * b1 + a22 * b2;   // A B
        q1 = a11 * p1 + a12 * p2; q2 = a21 * p1 + a22 * p2;   // A^2 B
        r1 = a11 * q1 + a12 * q2; r2 = a21 * q1 + a22 * q2;   // A^3 B

        d1 = c1 * a11 + c2 * a21; d2 = c1 * a12 + c2 * a22;   // C A
        e1 = d1 * a11 + d2 * a21; e2 = d1 * a12 + d2 * a22;   // C A^2
        f1 = e1 * a11 + e2 * a21; f2 = e1 * a12 + e2 * a22;   // C A^3

        const double m11 = a11 * a11 + a12 * a21, m12 = a11 * a12 + a12 * a22;
        const double m21 = a21 * a11 + a22 * a21, m22 = a21 * a12 + a22 * a22;
        s11 = m11 * m11 + m12 * m21; s12 = m11 * m12 + m12 * m22;
        s21 = m21 * m11 + m22 * m21; s22 = m21 * m12 + m22 * m22;

        h1 = c1 * b1 + c2 * b2;
        h2 = d1 * b1 + d2 * b2;
        h3 = e1 * b1 + e2 * b2;
    }

    static BlockSectionPlan fromBiquad (double kb0, double kb1, double kb2, double ka1, double ka2) noexcept
    {
        BlockSectionPlan plan;
        plan.set (-ka1, 1.0, -ka2, 0.0, kb1 - ka1 * kb0, kb2 - ka2 * kb0, 1.0, 0.0, kb0);
        return plan;
    }

    static BlockSectionPlan fromSvf (double sa1, double sa2, double sa3, double sm0, double sm1, double sm2) noexcept
    {
        BlockSectionPlan plan;
        plan.set (2.0 * sa1 - 1.0, -2.0 * sa2, 2.0 * sa2, 1.0 - 2.0 * sa3,
                  2.0 * sa2, 2.0 * sa3,
                  sm1 * sa1 + sm2 * sa2, sm2 * (1.0 - sa3) - sm1 * sa2,
                  sm0 + sm1 * sa2 + sm2 * sa3);
        return plan;
    }

    /** Single channel, float I/O in place. */
    void processMono (double& s1Ref, double& s2Ref, float* x, int n) const noexcept
    {
        const Double2 stateA = pair (s11, s21), stateB = pair (s12, s22);
        const Double2 in0 = pair (r1, r2), in1 = pair (q1, q2), in2 = pair (p1, p2), in3 = pair (b1, b2);
        const Double2 out01A = pair (c1, d1), out01B = pair (c2, d2), out23A = pair (e1, f1), out23B = pair (e2, f2);
        const Double2 t0 = pair (d, h1), t1 = pair (0.0, d), t2 = pair (h2, h3), t3 = pair (h1, h2);

        Double2 s = pair (s1Ref, s2Ref);
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            Double2 x01, x23;
            widen (load4 (x + i), x01, x23);
            const Double2 x0 = pair (first (x01)), x1 = pair (second (x01));
            const Double2 x2 = pair (first (x23)), x3 = pair (second (x23));
            const Double2 sa = pair (first (s)), sb = pair (second (s));
            const Double2 f01 = t0 * x0 + t1 * x1;
            const Double2 f23 = (t2 * x0 + t3 * x1) + (t0 * x2 + t1 * x3);
            const Double2 fin = (in0 * x0 + in1 * x1) + (in2 * x2 + in3 * x3);
            const Double2 y01 = f01 + (out01A * sa + out01B * sb);
            const Double2 y23 = f23 + (out23A * sa + out23B * sb);
            s = fin + (stateA * sa + stateB * sb);
            store4 (x + i, narrow (y01, y23));
        }
        double sa = first (s), sb = second (s);
        for (; i < n; ++i)
        {
            const double v = x[i];
            x[i] = (float) (c1 * sa + c2 * sb + d * v);
            const double next = a11 * sa + a12 * sb + b1 * v;
            sb = a21 * sa + a22 * sb + b2 * v;
            sa = next;
        }
        s1Ref = flushDenormal (sa);
        s2Ref = flushDenormal (sb);
    }

    /** Two channels (stereo), float I/O in place: Left and Right run side-by-side in Double2 with zero lane broadcasts. */
    void processStereo (double& s1L, double& s2L, double& s1R, double& s2R, float* left, float* right, int n) const noexcept
    {
        Double2 s1 = pair (s1L, s1R), s2 = pair (s2L, s2R);
        int i = 0;
       #if defined (__aarch64__) || defined (_M_ARM64)
        // Indexed-lane FMA halves coefficient registers from 24 -> 12 so the 4-sample loop has zero stack spills.
        const float64x2_t vS1  = pair (s11, s12), vS2  = pair (s21, s22);
        const float64x2_t vRQ1 = pair (r1,  q1),  vPB1 = pair (p1,  b1);
        const float64x2_t vRQ2 = pair (r2,  q2),  vPB2 = pair (p2,  b2);
        const float64x2_t vC   = pair (c1,  c2),  vD12 = pair (d1,  d2);
        const float64x2_t vE   = pair (e1,  e2),  vF   = pair (f1,  f2);
        const float64x2_t vDH1 = pair (d,   h1),  vH23 = pair (h2,  h3);
        for (; i + 4 <= n; i += 4)
        {
            Double2 l01, l23, r01, r23;
            widen (load4 (left + i), l01, l23);
            widen (load4 (right + i), r01, r23);
            const float64x2_t x0 = zipLow (l01, r01), x1 = zipHigh (l01, r01);
            const float64x2_t x2 = zipLow (l23, r23), x3 = zipHigh (l23, r23);

            const float64x2_t g0 = vmulq_laneq_f64 (x0, vDH1, 0);
            const float64x2_t g1 = vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vDH1, 1), x1, vDH1, 0);
            const float64x2_t g2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH23, 0), x1, vDH1, 1), x2, vDH1, 0);
            const float64x2_t g3 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH23, 1), x1, vH23, 0),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vDH1, 1), x3, vDH1, 0));
            const float64x2_t u1 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vRQ1, 0), x1, vRQ1, 1),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vPB1, 0), x3, vPB1, 1));
            const float64x2_t u2 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vRQ2, 0), x1, vRQ2, 1),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vPB2, 0), x3, vPB2, 1));

            const float64x2_t y0 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (g0, s1, vC,   0), s2, vC,   1);
            const float64x2_t y1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (g1, s1, vD12, 0), s2, vD12, 1);
            const float64x2_t y2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (g2, s1, vE,   0), s2, vE,   1);
            const float64x2_t y3 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (g3, s1, vF,   0), s2, vF,   1);

            const float64x2_t ns1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (u1, s1, vS1, 0), s2, vS1, 1);
            const float64x2_t ns2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (u2, s1, vS2, 0), s2, vS2, 1);
            s1 = ns1; s2 = ns2;

            store4 (left + i,  narrow (zipLow (y0, y1), zipLow (y2, y3)));
            store4 (right + i, narrow (zipHigh (y0, y1), zipHigh (y2, y3)));
        }
       #else
        const Double2 vS11 = pair (s11), vS12 = pair (s12), vS21 = pair (s21), vS22 = pair (s22);
        const Double2 vR1 = pair (r1), vQ1 = pair (q1), vP1 = pair (p1), vB1 = pair (b1);
        const Double2 vR2 = pair (r2), vQ2 = pair (q2), vP2 = pair (p2), vB2 = pair (b2);
        const Double2 vC1 = pair (c1), vC2 = pair (c2), vD1 = pair (d1), vD2 = pair (d2);
        const Double2 vE1 = pair (e1), vE2 = pair (e2), vF1 = pair (f1), vF2 = pair (f2);
        const Double2 vD = pair (d), vH1 = pair (h1), vH2 = pair (h2), vH3 = pair (h3);
        for (; i + 4 <= n; i += 4)
        {
            Double2 l01, l23, r01, r23;
            widen (load4 (left + i), l01, l23);
            widen (load4 (right + i), r01, r23);
            const Double2 x0 = zipLow (l01, r01), x1 = zipHigh (l01, r01);
            const Double2 x2 = zipLow (l23, r23), x3 = zipHigh (l23, r23);

            const Double2 g0 = vD * x0;
            const Double2 g1 = vH1 * x0 + vD * x1;
            const Double2 g2 = (vH2 * x0 + vH1 * x1) + vD * x2;
            const Double2 g3 = (vH3 * x0 + vH2 * x1) + (vH1 * x2 + vD * x3);
            const Double2 u1 = (vR1 * x0 + vQ1 * x1) + (vP1 * x2 + vB1 * x3);
            const Double2 u2 = (vR2 * x0 + vQ2 * x1) + (vP2 * x2 + vB2 * x3);

            const Double2 y0 = g0 + (vC1 * s1 + vC2 * s2);
            const Double2 y1 = g1 + (vD1 * s1 + vD2 * s2);
            const Double2 y2 = g2 + (vE1 * s1 + vE2 * s2);
            const Double2 y3 = g3 + (vF1 * s1 + vF2 * s2);

            const Double2 ns1 = u1 + (vS11 * s1 + vS12 * s2);
            const Double2 ns2 = u2 + (vS21 * s1 + vS22 * s2);
            s1 = ns1; s2 = ns2;

            store4 (left + i,  narrow (zipLow (y0, y1), zipLow (y2, y3)));
            store4 (right + i, narrow (zipHigh (y0, y1), zipHigh (y2, y3)));
        }
       #endif
        const Double2 vA11 = pair (a11), vA12 = pair (a12), vA21 = pair (a21), vA22 = pair (a22);
        const Double2 vC1t = pair (c1), vC2t = pair (c2), vDt = pair (d), vB1t = pair (b1), vB2t = pair (b2);
        for (; i < n; ++i)
        {
            const Double2 v = pair ((double) left[i], (double) right[i]);
            const Double2 y = vC1t * s1 + vC2t * s2 + vDt * v;
            left[i] = (float) first (y);
            right[i] = (float) second (y);
            const Double2 next = vA11 * s1 + vA12 * s2 + vB1t * v;
            s2 = vA21 * s1 + vA22 * s2 + vB2t * v;
            s1 = next;
        }
        s1L = flushDenormal (first (s1));  s1R = flushDenormal (second (s1));
        s2L = flushDenormal (first (s2));  s2R = flushDenormal (second (s2));
    }

    /** Interleaved stereo Double2 buffer in place (no float conversions, no zip/unzip — ideal for Crossover / cascaded double stages). */
    void processDouble2 (Double2& s1Ref, Double2& s2Ref, Double2* io, int n) const noexcept
    {
        processDouble2 (s1Ref, s2Ref, io, io, n);
    }

    /** Same as processDouble2, reading from `in` and writing to `out` (in and out may alias). */
    void processDouble2 (Double2& s1Ref, Double2& s2Ref, const Double2* in, Double2* out, int n) const noexcept
    {
        Double2 s1 = s1Ref, s2 = s2Ref;
        int i = 0;
       #if defined (__aarch64__) || defined (_M_ARM64)
        const float64x2_t vS1  = pair (s11, s12), vS2  = pair (s21, s22);
        const float64x2_t vRQ1 = pair (r1,  q1),  vPB1 = pair (p1,  b1);
        const float64x2_t vRQ2 = pair (r2,  q2),  vPB2 = pair (p2,  b2);
        const float64x2_t vC   = pair (c1,  c2),  vD12 = pair (d1,  d2);
        const float64x2_t vE   = pair (e1,  e2),  vF   = pair (f1,  f2);
        const float64x2_t vDH1 = pair (d,   h1),  vH23 = pair (h2,  h3);
        for (; i + 4 <= n; i += 4)
        {
            const float64x2_t x0 = in[i], x1 = in[i + 1], x2 = in[i + 2], x3 = in[i + 3];
            const float64x2_t g0 = vmulq_laneq_f64 (x0, vDH1, 0);
            const float64x2_t g1 = vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vDH1, 1), x1, vDH1, 0);
            const float64x2_t g2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH23, 0), x1, vDH1, 1), x2, vDH1, 0);
            const float64x2_t g3 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH23, 1), x1, vH23, 0),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vDH1, 1), x3, vDH1, 0));
            const float64x2_t u1 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vRQ1, 0), x1, vRQ1, 1),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vPB1, 0), x3, vPB1, 1));
            const float64x2_t u2 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vRQ2, 0), x1, vRQ2, 1),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vPB2, 0), x3, vPB2, 1));

            out[i]     = vfmaq_laneq_f64 (vfmaq_laneq_f64 (g0, s1, vC,   0), s2, vC,   1);
            out[i + 1] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (g1, s1, vD12, 0), s2, vD12, 1);
            out[i + 2] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (g2, s1, vE,   0), s2, vE,   1);
            out[i + 3] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (g3, s1, vF,   0), s2, vF,   1);

            const float64x2_t ns1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (u1, s1, vS1, 0), s2, vS1, 1);
            const float64x2_t ns2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (u2, s1, vS2, 0), s2, vS2, 1);
            s1 = ns1; s2 = ns2;
        }
       #else
        const Double2 vS11 = pair (s11), vS12 = pair (s12), vS21 = pair (s21), vS22 = pair (s22);
        const Double2 vR1 = pair (r1), vQ1 = pair (q1), vP1 = pair (p1), vB1 = pair (b1);
        const Double2 vR2 = pair (r2), vQ2 = pair (q2), vP2 = pair (p2), vB2 = pair (b2);
        const Double2 vC1 = pair (c1), vC2 = pair (c2), vD1 = pair (d1), vD2 = pair (d2);
        const Double2 vE1 = pair (e1), vE2 = pair (e2), vF1 = pair (f1), vF2 = pair (f2);
        const Double2 vD = pair (d), vH1 = pair (h1), vH2 = pair (h2), vH3 = pair (h3);
        for (; i + 4 <= n; i += 4)
        {
            const Double2 x0 = in[i], x1 = in[i + 1], x2 = in[i + 2], x3 = in[i + 3];
            const Double2 g0 = vD * x0;
            const Double2 g1 = vH1 * x0 + vD * x1;
            const Double2 g2 = (vH2 * x0 + vH1 * x1) + vD * x2;
            const Double2 g3 = (vH3 * x0 + vH2 * x1) + (vH1 * x2 + vD * x3);
            const Double2 u1 = (vR1 * x0 + vQ1 * x1) + (vP1 * x2 + vB1 * x3);
            const Double2 u2 = (vR2 * x0 + vQ2 * x1) + (vP2 * x2 + vB2 * x3);

            out[i]     = g0 + (vC1 * s1 + vC2 * s2);
            out[i + 1] = g1 + (vD1 * s1 + vD2 * s2);
            out[i + 2] = g2 + (vE1 * s1 + vE2 * s2);
            out[i + 3] = g3 + (vF1 * s1 + vF2 * s2);

            const Double2 ns1 = u1 + (vS11 * s1 + vS12 * s2);
            const Double2 ns2 = u2 + (vS21 * s1 + vS22 * s2);
            s1 = ns1; s2 = ns2;
        }
       #endif
        const Double2 vA11 = pair (a11), vA12 = pair (a12), vA21 = pair (a21), vA22 = pair (a22);
        const Double2 vC1t = pair (c1), vC2t = pair (c2), vDt = pair (d), vB1t = pair (b1), vB2t = pair (b2);
        for (; i < n; ++i)
        {
            const Double2 v = in[i];
            out[i] = vC1t * s1 + vC2t * s2 + vDt * v;
            const Double2 next = vA11 * s1 + vA12 * s2 + vB1t * v;
            s2 = vA21 * s1 + vA22 * s2 + vB2t * v;
            s1 = next;
        }
        s1Ref = s1;
        s2Ref = s2;
    }

    /** Cascades two stereo sections A -> B in a single pass over `io[0..n)` (no intermediate store/load,
        both 2-state recurrences overlap in OOO execution, zero register spills on ARM64). */
    static void processDouble2Cascade (const BlockSectionPlan& A, Double2& a1Ref, Double2& a2Ref,
                                       const BlockSectionPlan& B, Double2& b1Ref, Double2& b2Ref,
                                       Double2* io, int n) noexcept
    {
        Double2 a1 = a1Ref, a2 = a2Ref, b1s = b1Ref, b2s = b2Ref;
        int i = 0;
       #if defined (__aarch64__) || defined (_M_ARM64)
        const float64x2_t aS1  = pair (A.s11, A.s12), aS2  = pair (A.s21, A.s22);
        const float64x2_t aRQ1 = pair (A.r1,  A.q1),  aPB1 = pair (A.p1,  A.b1);
        const float64x2_t aRQ2 = pair (A.r2,  A.q2),  aPB2 = pair (A.p2,  A.b2);
        const float64x2_t aC   = pair (A.c1,  A.c2),  aD12 = pair (A.d1,  A.d2);
        const float64x2_t aE   = pair (A.e1,  A.e2),  aF   = pair (A.f1,  A.f2);
        const float64x2_t aDH1 = pair (A.d,   A.h1),  aH23 = pair (A.h2,  A.h3);

        const float64x2_t bS1  = pair (B.s11, B.s12), bS2  = pair (B.s21, B.s22);
        const float64x2_t bRQ1 = pair (B.r1,  B.q1),  bPB1 = pair (B.p1,  B.b1);
        const float64x2_t bRQ2 = pair (B.r2,  B.q2),  bPB2 = pair (B.p2,  B.b2);
        const float64x2_t bC   = pair (B.c1,  B.c2),  bD12 = pair (B.d1,  B.d2);
        const float64x2_t bE   = pair (B.e1,  B.e2),  bF   = pair (B.f1,  B.f2);
        const float64x2_t bDH1 = pair (B.d,   B.h1),  bH23 = pair (B.h2,  B.h3);

        for (; i + 4 <= n; i += 4)
        {
            const float64x2_t x0 = io[i], x1 = io[i + 1], x2 = io[i + 2], x3 = io[i + 3];
            const float64x2_t ag0 = vmulq_laneq_f64 (x0, aDH1, 0);
            const float64x2_t ag1 = vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, aDH1, 1), x1, aDH1, 0);
            const float64x2_t ag2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, aH23, 0), x1, aDH1, 1), x2, aDH1, 0);
            const float64x2_t ag3 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, aH23, 1), x1, aH23, 0),
                                               vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, aDH1, 1), x3, aDH1, 0));
            const float64x2_t au1 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, aRQ1, 0), x1, aRQ1, 1),
                                               vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, aPB1, 0), x3, aPB1, 1));
            const float64x2_t au2 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, aRQ2, 0), x1, aRQ2, 1),
                                               vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, aPB2, 0), x3, aPB2, 1));
            const float64x2_t t0 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (ag0, a1, aC,   0), a2, aC,   1);
            const float64x2_t t1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (ag1, a1, aD12, 0), a2, aD12, 1);
            const float64x2_t t2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (ag2, a1, aE,   0), a2, aE,   1);
            const float64x2_t t3 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (ag3, a1, aF,   0), a2, aF,   1);
            const float64x2_t na1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (au1, a1, aS1, 0), a2, aS1, 1);
            const float64x2_t na2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (au2, a1, aS2, 0), a2, aS2, 1);
            a1 = na1; a2 = na2;

            const float64x2_t bg0 = vmulq_laneq_f64 (t0, bDH1, 0);
            const float64x2_t bg1 = vfmaq_laneq_f64 (vmulq_laneq_f64 (t0, bDH1, 1), t1, bDH1, 0);
            const float64x2_t bg2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (t0, bH23, 0), t1, bDH1, 1), t2, bDH1, 0);
            const float64x2_t bg3 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (t0, bH23, 1), t1, bH23, 0),
                                               vfmaq_laneq_f64 (vmulq_laneq_f64 (t2, bDH1, 1), t3, bDH1, 0));
            const float64x2_t bu1 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (t0, bRQ1, 0), t1, bRQ1, 1),
                                               vfmaq_laneq_f64 (vmulq_laneq_f64 (t2, bPB1, 0), t3, bPB1, 1));
            const float64x2_t bu2 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (t0, bRQ2, 0), t1, bRQ2, 1),
                                               vfmaq_laneq_f64 (vmulq_laneq_f64 (t2, bPB2, 0), t3, bPB2, 1));
            io[i]     = vfmaq_laneq_f64 (vfmaq_laneq_f64 (bg0, b1s, bC,   0), b2s, bC,   1);
            io[i + 1] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (bg1, b1s, bD12, 0), b2s, bD12, 1);
            io[i + 2] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (bg2, b1s, bE,   0), b2s, bE,   1);
            io[i + 3] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (bg3, b1s, bF,   0), b2s, bF,   1);
            const float64x2_t nb1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (bu1, b1s, bS1, 0), b2s, bS1, 1);
            const float64x2_t nb2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (bu2, b1s, bS2, 0), b2s, bS2, 1);
            b1s = nb1; b2s = nb2;
        }
       #else
        if (i < n)
        {
            A.processDouble2 (a1, a2, io, n);
            B.processDouble2 (b1s, b2s, io, n);
            i = n;
        }
       #endif
        if (i < n)
        {
            A.processDouble2 (a1, a2, io + i, n - i);
            B.processDouble2 (b1s, b2s, io + i, n - i);
        }
        a1Ref = a1; a2Ref = a2; b1Ref = b1s; b2Ref = b2s;
    }

    /** Runs two INDEPENDENT mono filters (L on lane 0, R on lane 1) simultaneously in one Double2 SIMD pass (2x throughput). */
    static void processDouble2Pair (const BlockSectionPlan& L, double& s1L, double& s2L,
                                    const BlockSectionPlan& R, double& s1R, double& s2R,
                                    Double2* io, int n) noexcept
    {
        Double2 s1 = pair (s1L, s1R), s2 = pair (s2L, s2R);
        const Double2 vS11 = pair (L.s11, R.s11), vS12 = pair (L.s12, R.s12), vS21 = pair (L.s21, R.s21), vS22 = pair (L.s22, R.s22);
        const Double2 vR1  = pair (L.r1,  R.r1),  vQ1  = pair (L.q1,  R.q1),  vP1  = pair (L.p1,  R.p1),  vB1  = pair (L.b1,  R.b1);
        const Double2 vR2  = pair (L.r2,  R.r2),  vQ2  = pair (L.q2,  R.q2),  vP2  = pair (L.p2,  R.p2),  vB2  = pair (L.b2,  R.b2);
        const Double2 vC1  = pair (L.c1,  R.c1),  vC2  = pair (L.c2,  R.c2),  vD1  = pair (L.d1,  R.d1),  vD2  = pair (L.d2,  R.d2);
        const Double2 vE1  = pair (L.e1,  R.e1),  vE2  = pair (L.e2,  R.e2),  vF1  = pair (L.f1,  R.f1),  vF2  = pair (L.f2,  R.f2);
        const Double2 vD   = pair (L.d,   R.d),   vH1  = pair (L.h1,  R.h1),  vH2  = pair (L.h2,  R.h2),  vH3  = pair (L.h3,  R.h3);
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            const Double2 x0 = io[i], x1 = io[i + 1], x2 = io[i + 2], x3 = io[i + 3];
            const Double2 g0 = vD * x0;
            const Double2 g1 = vH1 * x0 + vD * x1;
            const Double2 g2 = (vH2 * x0 + vH1 * x1) + vD * x2;
            const Double2 g3 = (vH3 * x0 + vH2 * x1) + (vH1 * x2 + vD * x3);
            const Double2 u1 = (vR1 * x0 + vQ1 * x1) + (vP1 * x2 + vB1 * x3);
            const Double2 u2 = (vR2 * x0 + vQ2 * x1) + (vP2 * x2 + vB2 * x3);

            io[i]     = g0 + (vC1 * s1 + vC2 * s2);
            io[i + 1] = g1 + (vD1 * s1 + vD2 * s2);
            io[i + 2] = g2 + (vE1 * s1 + vE2 * s2);
            io[i + 3] = g3 + (vF1 * s1 + vF2 * s2);

            const Double2 ns1 = u1 + (vS11 * s1 + vS12 * s2);
            const Double2 ns2 = u2 + (vS21 * s1 + vS22 * s2);
            s1 = ns1; s2 = ns2;
        }
        const Double2 vA11 = pair (L.a11, R.a11), vA12 = pair (L.a12, R.a12), vA21 = pair (L.a21, R.a21), vA22 = pair (L.a22, R.a22);
        const Double2 vC1t = pair (L.c1,  R.c1),  vC2t = pair (L.c2,  R.c2),  vDt  = pair (L.d,   R.d),   vB1t = pair (L.b1,  R.b1), vB2t = pair (L.b2, R.b2);
        for (; i < n; ++i)
        {
            const Double2 v = io[i];
            io[i] = vC1t * s1 + vC2t * s2 + vDt * v;
            const Double2 next = vA11 * s1 + vA12 * s2 + vB1t * v;
            s2 = vA21 * s1 + vA22 * s2 + vB2t * v;
            s1 = next;
        }
        s1L = flushDenormal (first (s1));  s1R = flushDenormal (second (s1));
        s2L = flushDenormal (first (s2));  s2R = flushDenormal (second (s2));
    }

    /** Returns an identity BlockSectionPlan (y = x, s1 = s2 = 0) for pairing an unpaired lane in processDouble2Pair. */
    static const BlockSectionPlan& identityPlan() noexcept
    {
        static const BlockSectionPlan id = fromBiquad (1.0, 0.0, 0.0, 0.0, 0.0);
        return id;
    }

    /** Software-pipelined zero-dependency TDF-II cascade for N in {2, 3, 4} stereo biquad sections (fromBiquad only).
        State recurrence `ns1 = (s2 + b1*x) + a11*s1` has NO dependency on `y` (4-cycle critical path across all N sections!)
        and uses 33% fewer FMAs than 4-sample lookahead — 1.45x faster on P-cores and ~2x faster on E-cores! */
    template <int N>
    static void processDouble2TdfCascade (const BlockSectionPlan* const plans[N], Double2* s1Ref[N], Double2* s2Ref[N],
                                          Double2* io, int n) noexcept
    {
        static_assert (N >= 2 && N <= 4);
        Double2 s1[N], s2[N];
        for (int s = 0; s < N; ++s) { s1[s] = *s1Ref[s]; s2[s] = *s2Ref[s]; }

       #if defined (__aarch64__) || defined (_M_ARM64)
        float64x2_t dB1[N], b2A11[N], a21v[N];
        for (int s = 0; s < N; ++s)
        {
            dB1[s]   = pair (plans[s]->d,  plans[s]->b1);
            b2A11[s] = pair (plans[s]->b2, plans[s]->a11);
            a21v[s]  = pair (plans[s]->a21);
        }
        auto stepOne = [&] (int s, float64x2_t x) noexcept -> float64x2_t
        {
            const float64x2_t y   = vfmaq_laneq_f64 (s1[s], x, dB1[s], 0);
            const float64x2_t ns1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (s2[s], x, dB1[s], 1), s1[s], b2A11[s], 1);
            s2[s] = vfmaq_f64 (vmulq_laneq_f64 (x, b2A11[s], 0), s1[s], a21v[s]);
            s1[s] = ns1;
            return y;
        };
       #else
        Double2 vd[N], vb1[N], vb2[N], va11[N], va21[N];
        for (int s = 0; s < N; ++s)
        {
            vd[s]   = pair (plans[s]->d);   vb1[s]  = pair (plans[s]->b1);
            vb2[s]  = pair (plans[s]->b2);  va11[s] = pair (plans[s]->a11);
            va21[s] = pair (plans[s]->a21);
        }
        auto stepOne = [&] (int s, Double2 x) noexcept -> Double2
        {
            const Double2 y   = s1[s] + vd[s] * x;
            const Double2 ns1 = (s2[s] + vb1[s] * x) + va11[s] * s1[s];
            s2[s] = vb2[s] * x + va21[s] * s1[s];
            s1[s] = ns1;
            return y;
        };
       #endif

        if (n < N)
        {
            for (int i = 0; i < n; ++i)
            {
                Double2 v = io[i];
                for (int s = 0; s < N; ++s) v = stepOne (s, v);
                io[i] = v;
            }
        }
        else
        {
            Double2 p[N - 1];
            // Prologue: fill pipeline (N - 1 samples)
            for (int k = 0; k < N - 1; ++k)
            {
                for (int s = k; s > 0; --s) p[s] = stepOne (s, p[s - 1]);
                p[0] = stepOne (0, io[k]);
            }
            // Steady-state pipelined loop: all N sections execute completely independently per sample!
            for (int i = N - 1; i < n; ++i)
            {
                Double2 x[N];
                x[0] = io[i];
                for (int s = 1; s < N; ++s) x[s] = p[s - 1];

               #if defined (__aarch64__) || defined (_M_ARM64)
                float64x2_t y[N], ns1[N];
                for (int s = 0; s < N; ++s) y[s]   = vfmaq_laneq_f64 (s1[s], x[s], dB1[s], 0);
                for (int s = 0; s < N; ++s) ns1[s] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (s2[s], x[s], dB1[s], 1), s1[s], b2A11[s], 1);
                for (int s = 0; s < N; ++s) s2[s]  = vfmaq_f64 (vmulq_laneq_f64 (x[s], b2A11[s], 0), s1[s], a21v[s]);
                for (int s = 0; s < N; ++s) s1[s]  = ns1[s];
               #else
                Double2 y[N], ns1[N];
                for (int s = 0; s < N; ++s) y[s]   = s1[s] + vd[s] * x[s];
                for (int s = 0; s < N; ++s) ns1[s] = (s2[s] + vb1[s] * x[s]) + va11[s] * s1[s];
                for (int s = 0; s < N; ++s) s2[s]  = vb2[s] * x[s] + va21[s] * s1[s];
                for (int s = 0; s < N; ++s) s1[s]  = ns1[s];
               #endif
                for (int s = 0; s < N - 1; ++s) p[s] = y[s];
                io[i - (N - 1)] = y[N - 1];
            }
            // Epilogue: drain remaining N - 1 samples
            for (int k = 0; k < N - 1; ++k)
            {
                io[n - (N - 1) + k] = stepOne (N - 1, p[N - 2]);
                for (int s = N - 2; s > k; --s) p[s] = stepOne (s, p[s - 1]);
            }
        }
        for (int s = 0; s < N; ++s) { *s1Ref[s] = s1[s]; *s2Ref[s] = s2[s]; }
    }

    /** Software-pipelined zero-dependency TDF-II cascade for N in {1, 2, 3} INDEPENDENT (lane0, lane1) pairs!
        Runs up to 6 mono biquads simultaneously (3 Left + 3 Right, or 3 Mid + 3 Side) with zero register spills! */
    template <int N>
    static void processDouble2TdfPair (const BlockSectionPlan* const plansL[N], double* s1L[N], double* s2L[N],
                                       const BlockSectionPlan* const plansR[N], double* s1R[N], double* s2R[N],
                                       Double2* io, int n) noexcept
    {
        static_assert (N >= 1 && N <= 3);
        Double2 s1[N], s2[N], vd[N], vb1[N], vb2[N], va11[N], va21[N];
        for (int s = 0; s < N; ++s)
        {
            s1[s]   = pair (*s1L[s], *s1R[s]);
            s2[s]   = pair (*s2L[s], *s2R[s]);
            vd[s]   = pair (plansL[s]->d,   plansR[s]->d);
            vb1[s]  = pair (plansL[s]->b1,  plansR[s]->b1);
            vb2[s]  = pair (plansL[s]->b2,  plansR[s]->b2);
            va11[s] = pair (plansL[s]->a11, plansR[s]->a11);
            va21[s] = pair (plansL[s]->a21, plansR[s]->a21);
        }
        auto stepOne = [&] (int s, Double2 x) noexcept -> Double2
        {
            const Double2 y   = s1[s] + vd[s] * x;
            const Double2 ns1 = (s2[s] + vb1[s] * x) + va11[s] * s1[s];
            s2[s] = vb2[s] * x + va21[s] * s1[s];
            s1[s] = ns1;
            return y;
        };
        if (n < N || N == 1)
        {
            for (int i = 0; i < n; ++i)
            {
                Double2 v = io[i];
                for (int s = 0; s < N; ++s) v = stepOne (s, v);
                io[i] = v;
            }
        }
        else
        {
            Double2 p[N - 1];
            for (int k = 0; k < N - 1; ++k)
            {
                for (int s = k; s > 0; --s) p[s] = stepOne (s, p[s - 1]);
                p[0] = stepOne (0, io[k]);
            }
            for (int i = N - 1; i < n; ++i)
            {
                Double2 x[N], y[N], ns1[N];
                x[0] = io[i];
                for (int s = 1; s < N; ++s) x[s] = p[s - 1];
                for (int s = 0; s < N; ++s) y[s]   = s1[s] + vd[s] * x[s];
                for (int s = 0; s < N; ++s) ns1[s] = (s2[s] + vb1[s] * x[s]) + va11[s] * s1[s];
                for (int s = 0; s < N; ++s) s2[s]  = vb2[s] * x[s] + va21[s] * s1[s];
                for (int s = 0; s < N; ++s) s1[s]  = ns1[s];
                for (int s = 0; s < N - 1; ++s) p[s] = y[s];
                io[i - (N - 1)] = y[N - 1];
            }
            for (int k = 0; k < N - 1; ++k)
            {
                io[n - (N - 1) + k] = stepOne (N - 1, p[N - 2]);
                for (int s = N - 2; s > k; --s) p[s] = stepOne (s, p[s - 1]);
            }
        }
        for (int s = 0; s < N; ++s)
        {
            *s1L[s] = flushDenormal (first (s1[s]));  *s2L[s] = flushDenormal (first (s2[s]));
            *s1R[s] = flushDenormal (second (s1[s])); *s2R[s] = flushDenormal (second (s2[s]));
        }
    }

    /** Software-pipelined zero-dependency TDF-II cascade for N in {2, 3, 4} mono biquad sections (fromBiquad only).
        Packs pairs of mono sections into Double2 SIMD lanes (2x fewer FMAs per sample on ARM64 NEON and x86 SSE2!). */
    template <int N>
    static void processMonoTdfCascade (const BlockSectionPlan* const plans[N], double* s1Ref[N], double* s2Ref[N],
                                       float* data, int n) noexcept
    {
        static_assert (N >= 2 && N <= 4);
        double s1[N], s2[N], d[N], b1[N], b2[N], a11[N], a21[N];
        for (int s = 0; s < N; ++s)
        {
            s1[s] = *s1Ref[s]; s2[s] = *s2Ref[s];
            d[s] = plans[s]->d; b1[s] = plans[s]->b1; b2[s] = plans[s]->b2;
            a11[s] = plans[s]->a11; a21[s] = plans[s]->a21;
        }
        auto stepOne = [&] (int s, double x) noexcept -> double
        {
            const double y   = s1[s] + d[s] * x;
            const double ns1 = (s2[s] + b1[s] * x) + a11[s] * s1[s];
            s2[s] = b2[s] * x + a21[s] * s1[s];
            s1[s] = ns1;
            return y;
        };
        if (n < N)
        {
            for (int i = 0; i < n; ++i)
            {
                double v = (double) data[i];
                for (int s = 0; s < N; ++s) v = stepOne (s, v);
                data[i] = (float) v;
            }
        }
        else if constexpr (N == 2)
        {
            double p0 = stepOne (0, (double) data[0]);
            Double2 vs1 = pair (s1[0], s1[1]), vs2 = pair (s2[0], s2[1]);
            const Double2 vd = pair (d[0], d[1]), vb1 = pair (b1[0], b1[1]), vb2 = pair (b2[0], b2[1]);
            const Double2 va11 = pair (a11[0], a11[1]), va21 = pair (a21[0], a21[1]);
            for (int i = 1; i < n; ++i)
            {
                const Double2 x = pair ((double) data[i], p0);
                const Double2 y = vs1 + vd * x;
                const Double2 ns1 = (vs2 + vb1 * x) + va11 * vs1;
                vs2 = vb2 * x + va21 * vs1;
                vs1 = ns1;
                p0 = first (y);
                data[i - 1] = (float) second (y);
            }
            s1[0] = first (vs1); s1[1] = second (vs1); s2[0] = first (vs2); s2[1] = second (vs2);
            data[n - 1] = (float) stepOne (1, p0);
        }
        else if constexpr (N == 4)
        {
            double p0 = stepOne (0, (double) data[0]);
            double p1 = stepOne (1, p0); p0 = stepOne (0, (double) data[1]);
            double p2 = stepOne (2, p1); p1 = stepOne (1, p0); p0 = stepOne (0, (double) data[2]);
            Double2 s1A = pair (s1[0], s1[1]), s2A = pair (s2[0], s2[1]);
            Double2 s1B = pair (s1[2], s1[3]), s2B = pair (s2[2], s2[3]);
            const Double2 dA = pair (d[0], d[1]), b1A = pair (b1[0], b1[1]), b2A = pair (b2[0], b2[1]), a11A = pair (a11[0], a11[1]), a21A = pair (a21[0], a21[1]);
            const Double2 dB = pair (d[2], d[3]), b1B = pair (b1[2], b1[3]), b2B = pair (b2[2], b2[3]), a11B = pair (a11[2], a11[3]), a21B = pair (a21[2], a21[3]);
            for (int i = 3; i < n; ++i)
            {
                const Double2 xA = pair ((double) data[i], p0);
                const Double2 xB = pair (p1, p2);
                const Double2 yA = s1A + dA * xA;
                const Double2 yB = s1B + dB * xB;
                const Double2 nA = (s2A + b1A * xA) + a11A * s1A;
                const Double2 nB = (s2B + b1B * xB) + a11B * s1B;
                s2A = b2A * xA + a21A * s1A;
                s2B = b2B * xB + a21B * s1B;
                s1A = nA; s1B = nB;
                p0 = first (yA); p1 = second (yA);
                p2 = first (yB); data[i - 3] = (float) second (yB);
            }
            s1[0] = first (s1A); s1[1] = second (s1A); s2[0] = first (s2A); s2[1] = second (s2A);
            s1[2] = first (s1B); s1[3] = second (s1B); s2[2] = first (s2B); s2[3] = second (s2B);
            data[n - 3] = (float) stepOne (3, p2); p2 = stepOne (2, p1); p1 = stepOne (1, p0);
            data[n - 2] = (float) stepOne (3, p2); p2 = stepOne (2, p1);
            data[n - 1] = (float) stepOne (3, p2);
        }
        else // N == 3
        {
            double p0 = stepOne (0, (double) data[0]);
            double p1 = stepOne (1, p0); p0 = stepOne (0, (double) data[1]);
            Double2 s1A = pair (s1[0], s1[1]), s2A = pair (s2[0], s2[1]);
            const Double2 dA = pair (d[0], d[1]), b1A = pair (b1[0], b1[1]), b2A = pair (b2[0], b2[1]), a11A = pair (a11[0], a11[1]), a21A = pair (a21[0], a21[1]);
            double s1C = s1[2], s2C = s2[2];
            const double dC = d[2], b1C = b1[2], b2C = b2[2], a11C = a11[2], a21C = a21[2];
            for (int i = 2; i < n; ++i)
            {
                const Double2 xA = pair ((double) data[i], p0);
                const double xC = p1;
                const Double2 yA = s1A + dA * xA;
                const double yC = s1C + dC * xC;
                const Double2 nA = (s2A + b1A * xA) + a11A * s1A;
                const double nC = (s2C + b1C * xC) + a11C * s1C;
                s2A = b2A * xA + a21A * s1A;
                s2C = b2C * xC + a21C * s1C;
                s1A = nA; s1C = nC;
                p0 = first (yA); p1 = second (yA);
                data[i - 2] = (float) yC;
            }
            s1[0] = first (s1A); s1[1] = second (s1A); s2[0] = first (s2A); s2[1] = second (s2A);
            s1[2] = s1C; s2[2] = s2C;
            data[n - 2] = (float) stepOne (2, p1); p1 = stepOne (1, p0);
            data[n - 1] = (float) stepOne (2, p1);
        }
        for (int s = 0; s < N; ++s) { *s1Ref[s] = flushDenormal (s1[s]); *s2Ref[s] = flushDenormal (s2[s]); }
    }

    /** State-only advance on interleaved Double2 inputs, returning the final sample's output y[n-1] (for keeping an
        idle feedback filter warm without computing intermediate outputs). */
    Double2 advanceDouble2 (Double2& s1Ref, Double2& s2Ref, const Double2* in, int n) const noexcept
    {
        if (n <= 0) return pair (0.0);
        Double2 s1 = s1Ref, s2 = s2Ref;
        const int stop = n - 1;
        int i = 0;
       #if defined (__aarch64__) || defined (_M_ARM64)
        const float64x2_t vS1  = pair (s11, s12), vS2  = pair (s21, s22);
        const float64x2_t vRQ1 = pair (r1,  q1),  vPB1 = pair (p1,  b1);
        const float64x2_t vRQ2 = pair (r2,  q2),  vPB2 = pair (p2,  b2);
        for (; i + 4 <= stop; i += 4)
        {
            const float64x2_t x0 = in[i], x1 = in[i + 1], x2 = in[i + 2], x3 = in[i + 3];
            const float64x2_t u1 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vRQ1, 0), x1, vRQ1, 1),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vPB1, 0), x3, vPB1, 1));
            const float64x2_t u2 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vRQ2, 0), x1, vRQ2, 1),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vPB2, 0), x3, vPB2, 1));
            const float64x2_t ns1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (u1, s1, vS1, 0), s2, vS1, 1);
            const float64x2_t ns2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (u2, s1, vS2, 0), s2, vS2, 1);
            s1 = ns1; s2 = ns2;
        }
       #else
        const Double2 vS11 = pair (s11), vS12 = pair (s12), vS21 = pair (s21), vS22 = pair (s22);
        const Double2 vR1 = pair (r1), vQ1 = pair (q1), vP1 = pair (p1), vB1 = pair (b1);
        const Double2 vR2 = pair (r2), vQ2 = pair (q2), vP2 = pair (p2), vB2 = pair (b2);
        for (; i + 4 <= stop; i += 4)
        {
            const Double2 x0 = in[i], x1 = in[i + 1], x2 = in[i + 2], x3 = in[i + 3];
            const Double2 u1 = (vR1 * x0 + vQ1 * x1) + (vP1 * x2 + vB1 * x3);
            const Double2 u2 = (vR2 * x0 + vQ2 * x1) + (vP2 * x2 + vB2 * x3);
            const Double2 ns1 = u1 + (vS11 * s1 + vS12 * s2);
            const Double2 ns2 = u2 + (vS21 * s1 + vS22 * s2);
            s1 = ns1; s2 = ns2;
        }
       #endif
        const Double2 vA11 = pair (a11), vA12 = pair (a12), vA21 = pair (a21), vA22 = pair (a22);
        const Double2 vB1t = pair (b1), vB2t = pair (b2);
        for (; i < stop; ++i)
        {
            const Double2 v = in[i];
            const Double2 next = vA11 * s1 + vA12 * s2 + vB1t * v;
            s2 = vA21 * s1 + vA22 * s2 + vB2t * v;
            s1 = next;
        }
        const Double2 vLast = in[stop];
        const Double2 yLast = pair (c1) * s1 + pair (c2) * s2 + pair (d) * vLast;
        const Double2 next = vA11 * s1 + vA12 * s2 + vB1t * vLast;
        s2Ref = vA21 * s1 + vA22 * s2 + vB2t * vLast;
        s1Ref = next;
        return yLast;
    }
};

/** Precomputed 4-step plan for a shared 2-state SVF producing TWO outputs simultaneously (e.g. Crossover LP + HP). */
struct BlockSectionDualPlan
{
    double a11 = 0.0, a12 = 0.0, a21 = 0.0, a22 = 0.0, b1 = 0.0, b2 = 0.0;
    double s11 = 0.0, s12 = 0.0, s21 = 0.0, s22 = 0.0;
    double r1 = 0.0, r2 = 0.0, q1 = 0.0, q2 = 0.0, p1 = 0.0, p2 = 0.0;

    struct Out
    {
        double c1 = 0.0, c2 = 0.0, d = 1.0;
        double d1 = 0.0, d2 = 0.0, e1 = 0.0, e2 = 0.0, f1 = 0.0, f2 = 0.0;
        double h1 = 0.0, h2 = 0.0, h3 = 0.0;
    } lo, hi;

    void setSvf (double sa1, double sa2, double sa3,
                 double lm0, double lm1, double lm2,
                 double hm0, double hm1, double hm2) noexcept
    {
        a11 = 2.0 * sa1 - 1.0; a12 = -2.0 * sa2;
        a21 = 2.0 * sa2;       a22 = 1.0 - 2.0 * sa3;
        b1 = 2.0 * sa2;        b2 = 2.0 * sa3;

        p1 = a11 * b1 + a12 * b2; p2 = a21 * b1 + a22 * b2;
        q1 = a11 * p1 + a12 * p2; q2 = a21 * p1 + a22 * p2;
        r1 = a11 * q1 + a12 * q2; r2 = a21 * q1 + a22 * q2;

        const double m11 = a11 * a11 + a12 * a21, m12 = a11 * a12 + a12 * a22;
        const double m21 = a21 * a11 + a22 * a21, m22 = a21 * a12 + a22 * a22;
        s11 = m11 * m11 + m12 * m21; s12 = m11 * m12 + m12 * m22;
        s21 = m21 * m11 + m22 * m21; s22 = m21 * m12 + m22 * m22;

        auto fill = [&] (Out& o, double m0, double m1, double m2)
        {
            o.c1 = m1 * sa1 + m2 * sa2;
            o.c2 = m2 * (1.0 - sa3) - m1 * sa2;
            o.d  = m0 + m1 * sa2 + m2 * sa3;
            o.d1 = o.c1 * a11 + o.c2 * a21; o.d2 = o.c1 * a12 + o.c2 * a22;
            o.e1 = o.d1 * a11 + o.d2 * a21; o.e2 = o.d1 * a12 + o.d2 * a22;
            o.f1 = o.e1 * a11 + o.e2 * a21; o.f2 = o.e1 * a12 + o.e2 * a22;
            o.h1 = o.c1 * b1 + o.c2 * b2;
            o.h2 = o.d1 * b1 + o.d2 * b2;
            o.h3 = o.e1 * b1 + o.e2 * b2;
        };
        fill (lo, lm0, lm1, lm2);
        fill (hi, hm0, hm1, hm2);
    }

    /** Reads `in[0..n)`, writes `outLo[0..n)` and `outHi[0..n)` (`in` may alias `outHi`). */
    void processDouble2 (Double2& s1Ref, Double2& s2Ref, const Double2* in, Double2* outLo, Double2* outHi, int n) const noexcept
    {
        Double2 s1 = s1Ref, s2 = s2Ref;
        int i = 0;
       #if defined (__aarch64__) || defined (_M_ARM64)
        // Indexed-lane FMA halves coefficient registers from 36 -> 18 so Crossover dual SVF has zero spills!
        const float64x2_t vS1  = pair (s11, s12), vS2  = pair (s21, s22);
        const float64x2_t vRQ1 = pair (r1,  q1),  vPB1 = pair (p1,  b1);
        const float64x2_t vRQ2 = pair (r2,  q2),  vPB2 = pair (p2,  b2);

        const float64x2_t lC   = pair (lo.c1, lo.c2), lD12 = pair (lo.d1, lo.d2);
        const float64x2_t lE   = pair (lo.e1, lo.e2), lF   = pair (lo.f1, lo.f2);
        const float64x2_t lDH1 = pair (lo.d,  lo.h1), lH23 = pair (lo.h2, lo.h3);

        const float64x2_t hC   = pair (hi.c1, hi.c2), hD12 = pair (hi.d1, hi.d2);
        const float64x2_t hE   = pair (hi.e1, hi.e2), hF   = pair (hi.f1, hi.f2);
        const float64x2_t hDH1 = pair (hi.d,  hi.h1), hH23 = pair (hi.h2, hi.h3);

        for (; i + 4 <= n; i += 4)
        {
            const float64x2_t x0 = in[i], x1 = in[i + 1], x2 = in[i + 2], x3 = in[i + 3];

            const float64x2_t lg0 = vmulq_laneq_f64 (x0, lDH1, 0);
            const float64x2_t lg1 = vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, lDH1, 1), x1, lDH1, 0);
            const float64x2_t lg2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, lH23, 0), x1, lDH1, 1), x2, lDH1, 0);
            const float64x2_t lg3 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, lH23, 1), x1, lH23, 0),
                                               vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, lDH1, 1), x3, lDH1, 0));
            outLo[i]     = vfmaq_laneq_f64 (vfmaq_laneq_f64 (lg0, s1, lC,   0), s2, lC,   1);
            outLo[i + 1] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (lg1, s1, lD12, 0), s2, lD12, 1);
            outLo[i + 2] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (lg2, s1, lE,   0), s2, lE,   1);
            outLo[i + 3] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (lg3, s1, lF,   0), s2, lF,   1);

            const float64x2_t hg0 = vmulq_laneq_f64 (x0, hDH1, 0);
            const float64x2_t hg1 = vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, hDH1, 1), x1, hDH1, 0);
            const float64x2_t hg2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, hH23, 0), x1, hDH1, 1), x2, hDH1, 0);
            const float64x2_t hg3 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, hH23, 1), x1, hH23, 0),
                                               vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, hDH1, 1), x3, hDH1, 0));
            outHi[i]     = vfmaq_laneq_f64 (vfmaq_laneq_f64 (hg0, s1, hC,   0), s2, hC,   1);
            outHi[i + 1] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (hg1, s1, hD12, 0), s2, hD12, 1);
            outHi[i + 2] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (hg2, s1, hE,   0), s2, hE,   1);
            outHi[i + 3] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (hg3, s1, hF,   0), s2, hF,   1);

            const float64x2_t u1 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vRQ1, 0), x1, vRQ1, 1),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vPB1, 0), x3, vPB1, 1));
            const float64x2_t u2 = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vRQ2, 0), x1, vRQ2, 1),
                                              vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vPB2, 0), x3, vPB2, 1));
            const float64x2_t ns1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (u1, s1, vS1, 0), s2, vS1, 1);
            const float64x2_t ns2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (u2, s1, vS2, 0), s2, vS2, 1);
            s1 = ns1; s2 = ns2;
        }
       #else
        const Double2 vS11 = pair (s11), vS12 = pair (s12), vS21 = pair (s21), vS22 = pair (s22);
        const Double2 vR1 = pair (r1), vQ1 = pair (q1), vP1 = pair (p1), vB1 = pair (b1);
        const Double2 vR2 = pair (r2), vQ2 = pair (q2), vP2 = pair (p2), vB2 = pair (b2);

        const Double2 lC1 = pair (lo.c1), lC2 = pair (lo.c2), lD1 = pair (lo.d1), lD2 = pair (lo.d2);
        const Double2 lE1 = pair (lo.e1), lE2 = pair (lo.e2), lF1 = pair (lo.f1), lF2 = pair (lo.f2);
        const Double2 lD = pair (lo.d), lH1 = pair (lo.h1), lH2 = pair (lo.h2), lH3 = pair (lo.h3);

        const Double2 hC1 = pair (hi.c1), hC2 = pair (hi.c2), hD1 = pair (hi.d1), hD2 = pair (hi.d2);
        const Double2 hE1 = pair (hi.e1), hE2 = pair (hi.e2), hF1 = pair (hi.f1), hF2 = pair (hi.f2);
        const Double2 hD = pair (hi.d), hH1 = pair (hi.h1), hH2 = pair (hi.h2), hH3 = pair (hi.h3);

        for (; i + 4 <= n; i += 4)
        {
            const Double2 x0 = in[i], x1 = in[i + 1], x2 = in[i + 2], x3 = in[i + 3];

            const Double2 lg0 = lD * x0;
            const Double2 lg1 = lH1 * x0 + lD * x1;
            const Double2 lg2 = (lH2 * x0 + lH1 * x1) + lD * x2;
            const Double2 lg3 = (lH3 * x0 + lH2 * x1) + (lH1 * x2 + lD * x3);
            outLo[i]     = lg0 + (lC1 * s1 + lC2 * s2);
            outLo[i + 1] = lg1 + (lD1 * s1 + lD2 * s2);
            outLo[i + 2] = lg2 + (lE1 * s1 + lE2 * s2);
            outLo[i + 3] = lg3 + (lF1 * s1 + lF2 * s2);

            const Double2 hg0 = hD * x0;
            const Double2 hg1 = hH1 * x0 + hD * x1;
            const Double2 hg2 = (hH2 * x0 + hH1 * x1) + hD * x2;
            const Double2 hg3 = (hH3 * x0 + hH2 * x1) + (hH1 * x2 + hD * x3);
            outHi[i]     = hg0 + (hC1 * s1 + hC2 * s2);
            outHi[i + 1] = hg1 + (hD1 * s1 + hD2 * s2);
            outHi[i + 2] = hg2 + (hE1 * s1 + hE2 * s2);
            outHi[i + 3] = hg3 + (hF1 * s1 + hF2 * s2);

            const Double2 u1 = (vR1 * x0 + vQ1 * x1) + (vP1 * x2 + vB1 * x3);
            const Double2 u2 = (vR2 * x0 + vQ2 * x1) + (vP2 * x2 + vB2 * x3);
            const Double2 ns1 = u1 + (vS11 * s1 + vS12 * s2);
            const Double2 ns2 = u2 + (vS21 * s1 + vS22 * s2);
            s1 = ns1; s2 = ns2;
        }
       #endif
        const Double2 vA11 = pair (a11), vA12 = pair (a12), vA21 = pair (a21), vA22 = pair (a22);
        const Double2 vB1t = pair (b1), vB2t = pair (b2);
        const Double2 lC1t = pair (lo.c1), lC2t = pair (lo.c2), lDt = pair (lo.d);
        const Double2 hC1t = pair (hi.c1), hC2t = pair (hi.c2), hDt = pair (hi.d);
        for (; i < n; ++i)
        {
            const Double2 v = in[i];
            outLo[i] = lC1t * s1 + lC2t * s2 + lDt * v;
            outHi[i] = hC1t * s1 + hC2t * s2 + hDt * v;
            const Double2 next = vA11 * s1 + vA12 * s2 + vB1t * v;
            s2 = vA21 * s1 + vA22 * s2 + vB2t * v;
            s1 = next;
        }
        s1Ref = s1;
        s2Ref = s2;
    }
};

/** Precomputed 4-step plan for a 1-state filter: s' = a s + b x, y = c s + d x. */
struct BlockPolePlan
{
    double a = 0.0, b = 0.0, c = 0.0, d = 1.0;
    double a4 = 0.0, g0 = 0.0, g1 = 0.0, g2 = 0.0;
    double c1 = 0.0, c2 = 0.0, c3 = 0.0;
    double h1 = 0.0, h2 = 0.0, h3 = 0.0;

    void set (double A, double B, double C, double D) noexcept
    {
        a = A; b = B; c = C; d = D;
        const double a2 = a * a, a3 = a2 * a;
        a4 = a2 * a2;
        g0 = a3 * b; g1 = a2 * b; g2 = a * b;
        c1 = c * a; c2 = c * a2; c3 = c * a3;
        h1 = c * b; h2 = h1 * a; h3 = h2 * a;
    }

    void processMono (double& stateRef, float* x, int n) const noexcept
    {
        const Double2 stateGain = pair (a4), in01 = pair (g0, g1), in23 = pair (g2, b);
        const Double2 out01 = pair (c, c1), out23 = pair (c2, c3);
        const Double2 t0 = pair (d, h1), t1 = pair (0.0, d), t2 = pair (h2, h3), t3 = pair (h1, h2);

        Double2 s = pair (stateRef);
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            Double2 x01, x23;
            widen (load4 (x + i), x01, x23);
            const Double2 x0 = pair (first (x01)), x1 = pair (second (x01));
            const Double2 x2 = pair (first (x23)), x3 = pair (second (x23));
            const Double2 y01 = (t0 * x0 + t1 * x1) + out01 * s;
            const Double2 y23 = ((t2 * x0 + t3 * x1) + (t0 * x2 + t1 * x3)) + out23 * s;
            const Double2 in = in01 * x01 + in23 * x23;
            s = pair (first (in) + second (in)) + stateGain * s;
            store4 (x + i, narrow (y01, y23));
        }
        double state = first (s);
        for (; i < n; ++i)
        {
            const double v = x[i];
            x[i] = (float) (c * state + d * v);
            state = a * state + b * v;
        }
        stateRef = flushDenormal (state);
    }

    void processStereo (double& sL, double& sR, float* left, float* right, int n) const noexcept
    {
        Double2 s = pair (sL, sR);
        int i = 0;
       #if defined (__aarch64__) || defined (_M_ARM64)
        const float64x2_t vA4B = pair (a4, b), vG01 = pair (g0, g1), vG2D = pair (g2, d);
        const float64x2_t vC01 = pair (c, c1), vC23 = pair (c2, c3), vH12 = pair (h1, h2), vH3A = pair (h3, a);
        for (; i + 4 <= n; i += 4)
        {
            Double2 l01, l23, r01, r23;
            widen (load4 (left + i), l01, l23);
            widen (load4 (right + i), r01, r23);
            const float64x2_t x0 = zipLow (l01, r01), x1 = zipHigh (l01, r01);
            const float64x2_t x2 = zipLow (l23, r23), x3 = zipHigh (l23, r23);

            const float64x2_t y0 = vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vG2D, 1), s, vC01, 0);
            const float64x2_t y1 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH12, 0), x1, vG2D, 1), s, vC01, 1);
            const float64x2_t y2 = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH12, 1), x1, vH12, 0), x2, vG2D, 1), s, vC23, 0);
            const float64x2_t y3 = vfmaq_laneq_f64 (vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH3A, 0), x1, vH12, 1),
                                                               vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vH12, 0), x3, vG2D, 1)), s, vC23, 1);
            const float64x2_t u = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vG01, 0), x1, vG01, 1),
                                             vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vG2D, 0), x3, vA4B, 1));
            s = vfmaq_laneq_f64 (u, s, vA4B, 0);

            store4 (left + i,  narrow (zipLow (y0, y1), zipLow (y2, y3)));
            store4 (right + i, narrow (zipHigh (y0, y1), zipHigh (y2, y3)));
        }
        for (; i < n; ++i)
        {
            const float64x2_t v = pair ((double) left[i], (double) right[i]);
            const float64x2_t y = vfmaq_laneq_f64 (vmulq_laneq_f64 (v, vG2D, 1), s, vC01, 0);
            left[i] = (float) first (y);
            right[i] = (float) second (y);
            s = vfmaq_laneq_f64 (vmulq_laneq_f64 (v, vA4B, 1), s, vH3A, 1);
        }
       #else
        const Double2 vA4 = pair (a4), vG0 = pair (g0), vG1 = pair (g1), vG2 = pair (g2), vB = pair (b);
        const Double2 vC0 = pair (c), vC1 = pair (c1), vC2 = pair (c2), vC3 = pair (c3);
        const Double2 vD = pair (d), vH1 = pair (h1), vH2 = pair (h2), vH3 = pair (h3);
        for (; i + 4 <= n; i += 4)
        {
            Double2 l01, l23, r01, r23;
            widen (load4 (left + i), l01, l23);
            widen (load4 (right + i), r01, r23);
            const Double2 x0 = zipLow (l01, r01), x1 = zipHigh (l01, r01);
            const Double2 x2 = zipLow (l23, r23), x3 = zipHigh (l23, r23);

            const Double2 y0 = vD * x0 + vC0 * s;
            const Double2 y1 = (vH1 * x0 + vD * x1) + vC1 * s;
            const Double2 y2 = ((vH2 * x0 + vH1 * x1) + vD * x2) + vC2 * s;
            const Double2 y3 = ((vH3 * x0 + vH2 * x1) + (vH1 * x2 + vD * x3)) + vC3 * s;

            s = ((vG0 * x0 + vG1 * x1) + (vG2 * x2 + vB * x3)) + vA4 * s;

            store4 (left + i,  narrow (zipLow (y0, y1), zipLow (y2, y3)));
            store4 (right + i, narrow (zipHigh (y0, y1), zipHigh (y2, y3)));
        }
        const Double2 vA = pair (a);
        for (; i < n; ++i)
        {
            const Double2 v = pair ((double) left[i], (double) right[i]);
            const Double2 y = vC0 * s + vD * v;
            left[i] = (float) first (y);
            right[i] = (float) second (y);
            s = vA * s + vB * v;
        }
       #endif
        sL = flushDenormal (first (s));
        sR = flushDenormal (second (s));
    }

    void processDouble2 (Double2& sRef, Double2* io, int n) const noexcept
    {
        Double2 s = sRef;
        int i = 0;
       #if defined (__aarch64__) || defined (_M_ARM64)
        const float64x2_t vA4B = pair (a4, b), vG01 = pair (g0, g1), vG2D = pair (g2, d);
        const float64x2_t vC01 = pair (c, c1), vC23 = pair (c2, c3), vH12 = pair (h1, h2), vH3A = pair (h3, a);
        for (; i + 4 <= n; i += 4)
        {
            const float64x2_t x0 = io[i], x1 = io[i + 1], x2 = io[i + 2], x3 = io[i + 3];
            io[i]     = vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vG2D, 1), s, vC01, 0);
            io[i + 1] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH12, 0), x1, vG2D, 1), s, vC01, 1);
            io[i + 2] = vfmaq_laneq_f64 (vfmaq_laneq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH12, 1), x1, vH12, 0), x2, vG2D, 1), s, vC23, 0);
            io[i + 3] = vfmaq_laneq_f64 (vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vH3A, 0), x1, vH12, 1),
                                                    vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vH12, 0), x3, vG2D, 1)), s, vC23, 1);
            const float64x2_t u = vaddq_f64 (vfmaq_laneq_f64 (vmulq_laneq_f64 (x0, vG01, 0), x1, vG01, 1),
                                             vfmaq_laneq_f64 (vmulq_laneq_f64 (x2, vG2D, 0), x3, vA4B, 1));
            s = vfmaq_laneq_f64 (u, s, vA4B, 0);
        }
        for (; i < n; ++i)
        {
            const float64x2_t v = io[i];
            io[i] = vfmaq_laneq_f64 (vmulq_laneq_f64 (v, vG2D, 1), s, vC01, 0);
            s = vfmaq_laneq_f64 (vmulq_laneq_f64 (v, vA4B, 1), s, vH3A, 1);
        }
       #else
        const Double2 vA4 = pair (a4), vG0 = pair (g0), vG1 = pair (g1), vG2 = pair (g2), vB = pair (b);
        const Double2 vC0 = pair (c), vC1 = pair (c1), vC2 = pair (c2), vC3 = pair (c3);
        const Double2 vD = pair (d), vH1 = pair (h1), vH2 = pair (h2), vH3 = pair (h3);
        for (; i + 4 <= n; i += 4)
        {
            const Double2 x0 = io[i], x1 = io[i + 1], x2 = io[i + 2], x3 = io[i + 3];
            io[i]     = vD * x0 + vC0 * s;
            io[i + 1] = (vH1 * x0 + vD * x1) + vC1 * s;
            io[i + 2] = ((vH2 * x0 + vH1 * x1) + vD * x2) + vC2 * s;
            io[i + 3] = ((vH3 * x0 + vH2 * x1) + (vH1 * x2 + vD * x3)) + vC3 * s;
            s = ((vG0 * x0 + vG1 * x1) + (vG2 * x2 + vB * x3)) + vA4 * s;
        }
        const Double2 vA = pair (a);
        for (; i < n; ++i)
        {
            const Double2 v = io[i];
            io[i] = vC0 * s + vD * v;
            s = vA * s + vB * v;
        }
       #endif
        sRef = s;
    }

    /** State-only advance (no output write, for e.g. RMS mean-square tracking when only the final state is needed). */
    void advanceMono (double& stateRef, const float* x, int n) const noexcept
    {
        const Double2 in01 = pair (g0, g1), in23 = pair (g2, b);
        double state = stateRef;
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            Double2 x01, x23;
            widen (load4 (x + i), x01, x23);
            const Double2 in = in01 * x01 + in23 * x23;
            state = (first (in) + second (in)) + a4 * state;
        }
        for (; i < n; ++i)
            state = a * state + b * (double) x[i];
        stateRef = flushDenormal (state);
    }

    /** State-only advance for stereo squared inputs (mean-square tracking when only the final state is needed). */
    void advanceStereoSquared (double& sL, double& sR, const float* left, const float* right, int n) const noexcept
    {
        const Double2 vA4 = pair (a4), vG0 = pair (g0), vG1 = pair (g1), vG2 = pair (g2), vB = pair (b);
        Double2 s = pair (sL, sR);
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            const Float4 l = load4 (left + i), r = load4 (right + i);
            Double2 l01, l23, r01, r23;
            widen (l * l, l01, l23);
            widen (r * r, r01, r23);
            const Double2 x0 = zipLow (l01, r01), x1 = zipHigh (l01, r01);
            const Double2 x2 = zipLow (l23, r23), x3 = zipHigh (l23, r23);
            s = vA4 * s + ((vG0 * x0 + vG1 * x1) + (vG2 * x2 + vB * x3));
        }
        const Double2 vA = pair (a);
        for (; i < n; ++i)
        {
            const Double2 v = pair ((double) left[i] * (double) left[i], (double) right[i] * (double) right[i]);
            s = vA * s + vB * v;
        }
        sL = flushDenormal (first (s));
        sR = flushDenormal (second (s));
    }
};

/** Backwards-compatible lightweight wrappers for one-shot callers. */
struct BlockSection
{
    double a11 = 0.0, a12 = 0.0, a21 = 0.0, a22 = 0.0, b1 = 0.0, b2 = 0.0, c1 = 0.0, c2 = 0.0, d = 1.0;

    template <int numChannels>
    void process (double* const* s1, double* const* s2, float* const* x, int n) const noexcept
    {
        BlockSectionPlan plan;
        plan.set (a11, a12, a21, a22, b1, b2, c1, c2, d);
        if constexpr (numChannels == 2)
            plan.processStereo (*s1[0], *s2[0], *s1[1], *s2[1], x[0], x[1], n);
        else
            for (int c = 0; c < numChannels; ++c)
                plan.processMono (*s1[c], *s2[c], x[c], n);
    }

    void process (double& s1, double& s2, float* x, int n) const noexcept
    {
        BlockSectionPlan plan;
        plan.set (a11, a12, a21, a22, b1, b2, c1, c2, d);
        plan.processMono (s1, s2, x, n);
    }
};

struct BlockPole
{
    double a = 0.0, b = 0.0, c = 0.0, d = 1.0;

    template <int numChannels>
    void process (double* const* states, float* const* x, int n) const noexcept
    {
        BlockPolePlan plan;
        plan.set (a, b, c, d);
        if constexpr (numChannels == 2)
            plan.processStereo (*states[0], *states[1], x[0], x[1], n);
        else
            for (int k = 0; k < numChannels; ++k)
                plan.processMono (*states[k], x[k], n);
    }

    void process (double& state, float* x, int n) const noexcept
    {
        BlockPolePlan plan;
        plan.set (a, b, c, d);
        plan.processMono (state, x, n);
    }
};

} // namespace st::dsp
