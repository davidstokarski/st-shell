namespace st::dsp
{

std::complex<double> AnalogSection::response (double w) const noexcept
{
    if (firstOrder)
        return std::complex<double> (n0, n1 * w) / std::complex<double> (d0, w);
    return std::complex<double> (n0 - n2 * w * w, n1 * w) / std::complex<double> (d0 - w * w, d1 * w);
}

namespace eq
{

namespace
{
    constexpr double kBilinearLimit = 0.3;   // section frequency * T below which the prewarped bilinear transform is used

    struct Builder
    {
        Analog a;
        double w0 = 1.0;

        void second (double n2, double n1, double n0, double d1, double d0, bool ap = false) noexcept
        {
            if (a.numSections >= kMaxSections) return;
            auto& s = a.sections[(size_t) a.numSections++];
            s.firstOrder = false;
            s.allPass = ap;
            s.n2 = n2; s.n1 = n1 * w0; s.n0 = n0 * w0 * w0;
            s.d1 = d1 * w0; s.d0 = d0 * w0 * w0;
        }

        void first (double n1, double n0, double d0, bool ap = false) noexcept
        {
            if (a.numSections >= kMaxSections) return;
            auto& s = a.sections[(size_t) a.numSections++];
            s.firstOrder = true;
            s.allPass = ap;
            s.n2 = 0.0; s.n1 = n1; s.n0 = n0 * w0;
            s.d1 = 1.0; s.d0 = d0 * w0;
        }
    };

    double butterworthDamping (int k, int order) noexcept   // k = 1..order/2
    {
        return 2.0 * std::sin ((2.0 * k - 1.0) * kPi / (2.0 * order));
    }

    /** Butterworth-type shelf with DC gain `g` (linear) and HF gain 1, order N, resonance via q. */
    void lowShelfSections (Builder& b, double g, int order, double q) noexcept
    {
        const double ga = std::pow (g, -1.0 / (2.0 * order));   // pole radius
        const double gb = std::pow (g, 1.0 / (2.0 * order));    // zero radius
        const double reso = 0.70710678118654752 / std::clamp (q, 0.025, 40.0);

        for (int k = 1; k <= order / 2; ++k)
        {
            double damp = butterworthDamping (k, order);
            if (k == 1) damp *= reso;
            b.second (1.0, damp * gb, gb * gb, damp * ga, ga * ga);
        }
        if (order % 2 == 1)
            b.first (1.0, gb, ga);
    }
}

bool hasGain (EqShape s) noexcept
{
    return s == EqShape::bell || s == EqShape::lowShelf || s == EqShape::highShelf || s == EqShape::tiltShelf || s == EqShape::flatTilt;
}

bool hasSlope (EqShape s) noexcept
{
    return s != EqShape::bell && s != EqShape::flatTilt;
}

bool hasQ (EqShape s) noexcept
{
    return s != EqShape::flatTilt;
}

Analog designAnalog (const EqBandSpec& spec) noexcept
{
    Builder b;
    b.w0 = kTwoPi * std::clamp (spec.freq, 1.0, 1.0e6);
    const int order = std::clamp (spec.order, 1, kMaxOrder);
    const double q = std::clamp (spec.q, 0.025, 40.0);
    const double gainDb = std::clamp (spec.gainDb, -60.0, 60.0);

    switch (spec.shape)
    {
        case EqShape::bell:
        {
            const double A = std::pow (10.0, gainDb / 40.0);
            b.second (1.0, A / q, 1.0, 1.0 / (A * q), 1.0);
            break;
        }

        case EqShape::lowShelf:
            lowShelfSections (b, std::pow (10.0, gainDb / 20.0), order, q);
            break;

        case EqShape::highShelf:
        case EqShape::tiltShelf:
        {
            // High shelf = G * lowShelf(1/G); tilt shelf splits the gain around the pivot.
            const double g = std::pow (10.0, gainDb / 20.0);
            lowShelfSections (b, 1.0 / g, order, q);
            b.a.gain = spec.shape == EqShape::tiltShelf ? std::sqrt (g) : g;
            break;
        }

        case EqShape::lowCut:
        case EqShape::highCut:
        {
            const bool hp = spec.shape == EqShape::lowCut;
            const double reso = 0.70710678118654752 / q;
            for (int k = 1; k <= order / 2; ++k)
            {
                double damp = butterworthDamping (k, order);
                if (k == 1) damp *= reso;
                if (hp) b.second (1.0, 0.0, 0.0, damp, 1.0);
                else    b.second (0.0, 0.0, 1.0, damp, 1.0);
            }
            if (order % 2 == 1)
            {
                if (hp) b.first (1.0, 0.0, 1.0);
                else    b.first (0.0, 1.0, 1.0);
            }
            break;
        }

        case EqShape::notch:
            for (int k = 0; k < std::max (1, order / 2); ++k)
                b.second (1.0, 0.0, 1.0, 1.0 / q, 1.0);
            break;

        case EqShape::bandPass:
            for (int k = 0; k < std::max (1, order / 2); ++k)
                b.second (0.0, 1.0 / q, 0.0, 1.0 / q, 1.0);
            break;

        case EqShape::allPass:
            if (order == 1)
                b.first (1.0, -1.0, 1.0, true);
            else
                for (int k = 0; k < order / 2; ++k)
                    b.second (1.0, -1.0 / q, 1.0, 1.0 / q, 1.0, true);
            break;

        case EqShape::flatTilt:
        {
            // Constant slope across the spectrum: alternating real poles / zeros spaced 1.5 octaves apart
            // (zero = pole * r^-alpha gives 6*alpha dB/oct on average). gainDb = tilt over 5 octaves.
            const double slope = std::clamp (gainDb / 5.0, -6.0, 6.0);   // dB/oct
            const double alpha = slope / 6.0;
            const double r = std::exp2 (1.5);
            b.w0 = 1.0;
            double p = kTwoPi * 3.0;
            constexpr int pairs = 10;
            for (int k = 0; k < pairs; k += 2)
            {
                const double p1 = p, p2 = p * r;
                const double z1 = p1 * std::pow (r, -alpha), z2 = p2 * std::pow (r, -alpha);
                b.second (1.0, z1 + z2, z1 * z2, p1 + p2, p1 * p2);
                p *= r * r;
            }
            // 0 dB at the pivot
            b.a.gain = 1.0;
            const double m = b.a.magnitude (std::clamp (spec.freq, 1.0, 1.0e5));
            b.a.gain = m > 1.0e-12 ? 1.0 / m : 1.0;
            break;
        }
    }

    return b.a;
}

std::complex<double> Analog::response (double hz) const noexcept
{
    const double w = kTwoPi * hz;
    std::complex<double> h (gain, 0.0);
    for (int i = 0; i < numSections; ++i)
        h *= sections[(size_t) i].response (w);
    return h;
}

double Analog::magnitudeDb (double hz) const noexcept
{
    return 20.0 * std::log10 (std::max (1.0e-12, magnitude (hz)));
}

std::complex<double> Digital::response (double hz, double sampleRate) const noexcept
{
    std::complex<double> h (1.0, 0.0);
    for (int i = 0; i < numSections; ++i)
        h *= sections[(size_t) i].response (hz, sampleRate);
    return h;
}

namespace
{
    inline double safeDb (double mag) noexcept { return 20.0 * std::log10 (std::max (1.0e-15, mag)); }

    /** |H(jw)|^2 for an AnalogSection without slow complex division (__divdc3). */
    inline double analogNorm (const AnalogSection& s, double w) noexcept
    {
        if (s.firstOrder)
        {
            const double ni = s.n1 * w;
            return (s.n0 * s.n0 + ni * ni) / (s.d0 * s.d0 + w * w);
        }
        const double w2 = w * w;
        const double nr = s.n0 - s.n2 * w2, ni = s.n1 * w;
        const double dr = s.d0 - w2,        di = s.d1 * w;
        return (nr * nr + ni * ni) / (dr * dr + di * di);
    }

    /** The fixed frequency grids the fits use (rad/sample), worked out once. */
    struct Grids
    {
        static constexpr int nFit = 25, nGain = 24, nStray = 15;
        // numerator fit: 0.004 pi .. pi, log spaced; phi1 = sin^2 (w/2), phi0 = 1 - phi1, phi2 = 4 phi0 phi1
        double fitW[nFit], fitP0[nFit], fitP1[nFit], fitP2[nFit];
        // resonant-zero gain fit: DC, pi, 0.004 pi .. pi; e^-jw and e^-2jw as real and imaginary parts
        double gainW[nGain], gainC1[nGain], gainS1[nGain], gainC2[nGain], gainS2[nGain], gainWeight[nGain];
        double strayW[nStray]; std::complex<double> strayZ[nStray];   // strayDb: 0.0005 pi .. pi

        Grids() noexcept
        {
            for (int i = 0; i < nFit; ++i)
            {
                fitW[i] = kPi * std::pow (0.004, 1.0 - (double) i / (double) (nFit - 1));
                const double sh = std::sin (0.5 * fitW[i]);
                fitP1[i] = sh * sh;
                fitP0[i] = 1.0 - fitP1[i];
                fitP2[i] = 4.0 * fitP0[i] * fitP1[i];
            }
            for (int i = 0; i < nGain; ++i)
            {
                gainW[i] = i == 0 ? 0.0 : (i == 1 ? kPi : kPi * std::pow (0.004, 1.0 - (double) (i - 2) / (double) (nGain - 3)));
                gainC1[i] = std::cos (gainW[i]);
                gainS1[i] = -std::sin (gainW[i]);
                gainC2[i] = gainC1[i] * gainC1[i] - gainS1[i] * gainS1[i];
                gainS2[i] = 2.0 * gainC1[i] * gainS1[i];
                gainWeight[i] = i == 0 ? 20.0 : (i == 1 ? 3.0 : 1.0);
            }
            for (int k = 1; k <= nStray; ++k)
            {
                strayW[k - 1] = kPi * std::pow (0.0005, (15 - k) / 14.0);
                strayZ[k - 1] = std::polar (1.0, -strayW[k - 1]);
            }
        }
    };
    const Grids grids;   // built at load time, never on the audio thread

    /** Where a design fell back on something known to be rough (collected while designing a section; a section designed
        without any of them is used as it is). */
    enum Rough : int
    {
        roughPole  = 1,   // a resonance at or past 0.95 Nyquist: unwarped bilinear poles
        roughZeros = 2,   // resonant zeros too close to Nyquist for the matched z-transform: least-squares zeros
        roughFit   = 4,   // the least-squares numerator clamped (a zero forced onto the unit circle or to DC)
        roughDc    = 8,   // the level at DC off
        roughTurn  = 16   // the inverted design of a cut-type section turned down (see sound) although its poles are calm
    };

    /** How poles are placed: impulse invariance up to 0.95 Nyquist, the unwarped bilinear transform past it (standard), or
        impulse invariance right up to Nyquist and, for a resonance past it, a double pole at Nyquist as far inside the
        circle as the analog one is from it (toNyquist: a candidate for sections near Nyquist). */
    enum class PoleMap { standard, toNyquist };

    /** The section's analog poles in z (sets a1, a2): impulse invariance (exact pole positions) unless the resonance lies
        beyond Nyquist (see PoleMap). */
    void placePoles (const AnalogSection& s, double fs, BiquadCoeffs& c, int& rough, PoleMap map = PoleMap::standard) noexcept
    {
        const double T = 1.0 / fs;
        if (s.firstOrder)
        {
            const double p = std::max (1.0e-9, s.d0);
            if (p * T > 0.95 * kPi)
            {
                rough |= roughPole;
                const double K = 2.0 * fs;
                c.a1 = (s.d0 - K) / (K + s.d0);
            }
            else
                c.a1 = -std::exp (-p * T);
            c.a2 = 0.0;
            return;
        }

        const double wp = std::sqrt (std::max (1.0e-18, s.d0));
        const double zeta = s.d1 / (2.0 * wp);
        if (zeta < 1.0)
        {
            const double wd = wp * T * std::sqrt (1.0 - zeta * zeta);
            if (wd < (map == PoleMap::toNyquist ? kPi : 0.95 * kPi))
            {
                const double e = std::exp (-zeta * wp * T);
                c.a1 = -2.0 * e * std::cos (wd);
                c.a2 = e * e;
            }
            else if (map == PoleMap::toNyquist)
            {
                const double e = std::exp (-std::hypot (zeta * wp * T, wd - kPi));
                c.a1 = 2.0 * e;
                c.a2 = e * e;
            }
            else
            {
                rough |= roughPole;
                const double K = 2.0 * fs, K2 = K * K;
                const double a0 = K2 + s.d1 * K + s.d0;
                c.a1 = 2.0 * (s.d0 - K2) / a0;
                c.a2 = (K2 - s.d1 * K + s.d0) / a0;
            }
        }
        else
        {
            const double r = std::sqrt (zeta * zeta - 1.0);
            const double e1 = std::exp (-(zeta - r) * wp * T), e2 = std::exp (-(zeta + r) * wp * T);
            c.a1 = -(e1 + e2);
            c.a2 = e1 * e2;
        }
    }

    /** The bilinear transform of a section, prewarped to its pole frequency (exact there; unwarped for a pole past Nyquist).
        Poles inside the unit circle for any analog section with its poles in the left half plane. */
    BiquadCoeffs bilinear (const AnalogSection& s, double fs) noexcept
    {
        const double T = 1.0 / fs;
        BiquadCoeffs c;
        if (s.firstOrder)
        {
            const double p = std::max (1.0e-9, s.d0);
            const double K = p * T < 0.95 * kPi ? p / std::tan (0.5 * p * T) : 2.0 * fs;
            const double a0 = K + s.d0, a1 = s.d0 - K;
            c.b0 = (s.n1 * K + s.n0) / a0;
            c.b1 = (s.n0 - s.n1 * K) / a0;
            c.a1 = a1 / a0;
            return c;
        }
        const double wp = std::sqrt (std::max (1.0e-18, s.d0));
        const double K = wp * T < 0.95 * kPi ? wp / std::tan (0.5 * wp * T) : 2.0 * fs, K2 = K * K;
        const double a0 = K2 + s.d1 * K + s.d0;
        c.a1 = 2.0 * (s.d0 - K2) / a0;
        c.a2 = (K2 - s.d1 * K + s.d0) / a0;
        c.b0 = (s.n2 * K2 + s.n1 * K + s.n0) / a0;
        c.b1 = 2.0 * (s.n0 - s.n2 * K2) / a0;
        c.b2 = (s.n2 * K2 - s.n1 * K + s.n0) / a0;
        return c;
    }

    /** How far a section strays from the analog one: the largest dB difference at DC, Nyquist and 14 frequencies
        between (log spaced from 0.0005 Nyquist). */
    double strayDb (const BiquadCoeffs& c, const AnalogSection& s, double fs) noexcept
    {
        double worst = std::abs (safeDb (std::abs ((c.b0 + c.b1 + c.b2) / (1.0 + c.a1 + c.a2))) - safeDb (std::abs (s.response (0.0))));
        for (int k = 0; k < Grids::nStray; ++k)
        {
            const auto z1 = grids.strayZ[k];
            const double hd = std::abs ((c.b0 + c.b1 * z1 + c.b2 * z1 * z1) / (1.0 + c.a1 * z1 + c.a2 * z1 * z1));
            worst = std::max (worst, std::abs (safeDb (hd) - safeDb (std::abs (s.response (grids.strayW[k] * fs)))));
        }
        return worst;
    }

    /** Matched design of a section oriented so that its poles are the "easier" part (see primarySection). nearNyquist: the
        candidate for sections near Nyquist (poles by PoleMap::toNyquist, resonant zeros matched up to 0.999 Nyquist). */
    BiquadCoeffs matchCore (const AnalogSection& s, double fs, int& rough, bool nearNyquist = false) noexcept
    {
        const auto poleMap = nearNyquist ? PoleMap::toNyquist : PoleMap::standard;
        const double T = 1.0 / fs;
        BiquadCoeffs c;

        if (s.firstOrder)
        {
            const double p = std::max (1.0e-9, s.d0);
            const double wz = std::abs (s.n1) > 1.0e-15 ? std::abs (s.n0 / s.n1) : 0.0;
            const double wMax = std::max (p, wz);
            const double settled = std::abs (safeDb (std::abs (s.response (kPi * fs))) - safeDb (std::abs (s.n1)));

            if ((wMax * T < kBilinearLimit && settled < 0.05) || p * T > 0.95 * kPi)
                return bilinear (s, fs);

            placePoles (s, fs, c, rough, poleMap);
            if (s.allPass)
            {
                c.b0 = c.a1; c.b1 = 1.0;
                return c;
            }
            const double h0 = std::abs (s.n0 / s.d0);
            const double hn = std::abs (s.response (kPi * fs));
            const double sum = h0 * (1.0 + c.a1), diff = hn * (1.0 - c.a1);
            c.b0 = 0.5 * (sum + diff);
            c.b1 = 0.5 * (sum - diff);
            return c;
        }

        const double wp = std::sqrt (std::max (1.0e-18, s.d0));
        const double wz = std::abs (s.n2) > 1.0e-15 ? std::sqrt (std::abs (s.n0 / s.n2))
                        : (std::abs (s.n1) > 1.0e-15 ? std::abs (s.n0 / s.n1) : 0.0);
        const double wMax = std::max (wp, wz);

        // Low sections whose response has fully settled by Nyquist: the prewarped bilinear transform is
        // exact enough and numerically best conditioned.
        const double settled = std::abs (safeDb (std::abs (s.response (kPi * fs))) - safeDb (std::abs (s.n2)));
        if (wMax * T < kBilinearLimit && settled < 0.05)
            return bilinear (s, fs);

        placePoles (s, fs, c, rough, poleMap);

        if (s.allPass)
        {
            c.b0 = c.a2; c.b1 = c.a1; c.b2 = 1.0;
            return c;
        }

        const double A0 = (1.0 + c.a1 + c.a2) * (1.0 + c.a1 + c.a2);
        const double A1 = (1.0 - c.a1 + c.a2) * (1.0 - c.a1 + c.a2);
        const double A2 = -4.0 * c.a2;
        const double h0 = analogNorm (s, 0.0);
        const double hn = analogNorm (s, kPi * fs);

        const double wmAnalog = wz > 0.0 ? std::sqrt (wp * wz) : wp;
        const double wm = std::clamp (wmAnalog * T, kBilinearLimit, 0.9 * kPi);
        const double hm = analogNorm (s, wm * fs);
        const double shM = std::sin (0.5 * wm);
        const double phi1 = shM * shM;
        const double phi0 = 1.0 - phi1;
        const double phi2 = 4.0 * phi0 * phi1;
        const double Am = A0 * phi0 + A1 * phi1 + A2 * phi2;

        // Double zero at DC (high pass): keep it, match at wm.
        if (std::abs (s.n0) < 1.0e-300 && std::abs (s.n1) < 1.0e-300)
        {
            const double k = std::sqrt (hm * Am) / (4.0 * phi1);
            c.b0 = k; c.b1 = -2.0 * k; c.b2 = k;
            return c;
        }

        // Resonant complex zeros (high-Q shelves, cut bells inverted above): place them exactly with the
        // matched z-transform, like the poles, and fit only the section gain (log-domain least squares). Zeros past
        // 0.9 Nyquist (near-Nyquist candidate only): where they pull the level 20 dB down, they set it alone, so those
        // points are left out of the gain fit (else the notch's own depth, never quite where the analog one has it,
        // tilts the gain everywhere else).
        if (s.n2 > 0.0 && s.n0 > 0.0)
        {
            const double zn = (s.n1 / s.n2) / (2.0 * wz);
            const double wzd = wz * T * std::sqrt (std::max (0.0, 1.0 - zn * zn));
            const double zeroLimit = nearNyquist ? 0.999 * kPi : 0.9 * kPi;
            if (zn < 0.4 && wzd >= zeroLimit)
                rough |= roughZeros;
            if (zn < 0.4 && wzd < zeroLimit)
            {
                const double e = std::exp (-zn * wz * T);
                const double u1 = -2.0 * e * std::cos (wzd), u2 = e * e;
                const double zerosDc = (1.0 + u1 + u2) * (1.0 + u1 + u2);
                const bool skipDips = wzd >= 0.9 * kPi;
                double sumW = 0.0, sumL = 0.0;
                for (int i = 0; i < Grids::nGain; ++i)
                {
                    const double br = 1.0 + u1 * grids.gainC1[i] + u2 * grids.gainC2[i], bi = u1 * grids.gainS1[i] + u2 * grids.gainS2[i];
                    const double ar = 1.0 + c.a1 * grids.gainC1[i] + c.a2 * grids.gainC2[i], ai = c.a1 * grids.gainS1[i] + c.a2 * grids.gainS2[i];
                    const double bu = br * br + bi * bi, au = ar * ar + ai * ai;
                    const double h = analogNorm (s, grids.gainW[i] * fs);
                    if (bu < 1.0e-30 || h < 1.0e-30) continue;
                    if (skipDips && bu < 0.01 * zerosDc) continue;
                    sumL += grids.gainWeight[i] * 0.5 * std::log (h * au / bu);
                    sumW += grids.gainWeight[i];
                }
                const double k = sumW > 0.0 ? std::exp (sumL / sumW) : 1.0;
                c.b0 = k; c.b1 = k * u1; c.b2 = k * u2;
                return c;
            }
        }

        // General: fit |B|^2 = B0*phi0 + B1*phi1 + B2*phi2 (linear in B) to |H|^2 |A|^2 by weighted least squares
        // on relative error, with DC, Nyquist and wm weighted heavily (a matched design matches exactly at those three
        // points; the extra points keep wide skirts near Nyquist right).
        double m00 = 0.0, m01 = 0.0, m02 = 0.0, m11 = 0.0, m12 = 0.0, m22 = 0.0;
        double v0 = 0.0, v1 = 0.0, v2 = 0.0;
        double target[Grids::nFit];
        const double targetDc = h0 * A0, targetNyquist = hn * A1, targetMid = hm * Am;
        double tMax = std::max ({ targetDc, targetNyquist, targetMid });
        for (int i = 0; i < Grids::nFit; ++i)
        {
            target[i] = analogNorm (s, grids.fitW[i] * fs) * (A0 * grids.fitP0[i] + A1 * grids.fitP1[i] + A2 * grids.fitP2[i]);
            tMax = std::max (tMax, target[i]);
        }
        const double eps = 1.0e-7 * tMax + 1.0e-300;
        auto accum = [&] (double r0, double r1, double r2, double tgt, double wMul) noexcept
        {
            const double w = wMul / (tgt + eps), w2 = w * w, w2t = w2 * tgt;
            v0 += w2t * r0; v1 += w2t * r1; v2 += w2t * r2;
            const double wr0 = w2 * r0, wr1 = w2 * r1;
            m00 += wr0 * r0; m01 += wr0 * r1; m02 += wr0 * r2;
            m11 += wr1 * r1; m12 += wr1 * r2; m22 += w2 * r2 * r2;
        };
        accum (1.0, 0.0, 0.0, targetDc, 12.0);
        accum (0.0, 1.0, 0.0, targetNyquist, 12.0);
        accum (phi0, phi1, phi2, targetMid, 12.0);
        for (int i = 0; i < Grids::nFit; ++i)
            accum (grids.fitP0[i], grids.fitP1[i], grids.fitP2[i], target[i], 1.0);

        // Symmetric 3x3 cofactor solve (M is symmetric positive semi-definite).
        const double c00 = m11 * m22 - m12 * m12;
        const double c01 = m02 * m12 - m01 * m22;
        const double c02 = m01 * m12 - m02 * m11;
        const double c11 = m00 * m22 - m02 * m02;
        const double c12 = m01 * m02 - m00 * m12;
        const double c22 = m00 * m11 - m01 * m01;
        const double det = m00 * c00 + m01 * c01 + m02 * c02;
        double B0, B1, B2;
        if (std::abs (det) > 1.0e-300 && std::isfinite (det))
        {
            const double invDet = 1.0 / det;
            B0 = (c00 * v0 + c01 * v1 + c02 * v2) * invDet;
            B1 = (c01 * v0 + c11 * v1 + c12 * v2) * invDet;
            B2 = (c02 * v0 + c12 * v1 + c22 * v2) * invDet;
        }
        else
        {
            B0 = h0 * A0; B1 = hn * A1;
            B2 = (hm * Am - B0 * phi0 - B1 * phi1) / phi2;
        }

        if (! std::isfinite (B0 + B1 + B2))
        {
            B0 = h0 * A0; B1 = hn * A1;
            B2 = (hm * Am - B0 * phi0 - B1 * phi1) / phi2;
        }
        const double scale = std::abs (B0) + std::abs (B1) + std::abs (B2);
        if (B0 < -1.0e-6 * scale || B1 < -1.0e-6 * scale)
            rough |= roughFit;
        B0 = std::max (0.0, B0);
        B1 = std::max (0.0, B1);

        const double sb0 = std::sqrt (B0), sb1 = std::sqrt (B1);
        const double W = 0.5 * (sb0 + sb1);
        if (W * W + B2 < 0.0)
        {
            if (W * W + B2 < -1.0e-6 * (W * W + std::abs (B2)))
                rough |= roughFit;
            B2 = -W * W;
        }

        c.b0 = 0.5 * (W + std::sqrt (std::max (0.0, W * W + B2)));
        c.b1 = 0.5 * (sb0 - sb1);
        c.b2 = c.b0 > 1.0e-300 ? -B2 / (4.0 * c.b0) : 0.0;
        return c;
    }

    BiquadCoeffs invert (const BiquadCoeffs& c) noexcept
    {
        const double g = 1.0 / c.b0;
        return { g, c.a1 * g, c.a2 * g, c.b1 * g, c.b2 * g };
    }

    /** Both poles strictly inside the unit circle (the triangle of stable second-order sections), with a hair to
        spare, and every coefficient finite. */
    bool stable (const BiquadCoeffs& c) noexcept
    {
        constexpr double margin = 1.0e-12;
        return std::isfinite (c.b0 + c.b1 + c.b2 + c.a1 + c.a2) && c.a2 < 1.0 - margin && std::abs (c.a1) < 1.0 + c.a2 - margin;
    }

    /** How far the section's poles stay from the unit circle: 1 - the largest pole radius. */
    double poleMargin (const BiquadCoeffs& c) noexcept
    {
        const double disc = c.a1 * c.a1 - 4.0 * c.a2;
        if (disc < 0.0) return (1.0 - c.a2) / (1.0 + std::sqrt (c.a2));   // complex pair, radius sqrt (a2)
        return 1.0 - 0.5 * (std::abs (c.a1) + std::sqrt (disc));
    }

    /** An inverted section is used only if it is stable and its poles (the fitted zeros of the reciprocal section) come no
        closer to the unit circle than half way from where the analog poles put them: a fit that lets a zero touch the circle
        would ring as a needle-sharp resonance the analog section doesn't have. */
    bool sound (const BiquadCoeffs& c, const AnalogSection& s, double fs) noexcept
    {
        if (! stable (c)) return false;
        BiquadCoeffs analog;
        int rough = 0;
        placePoles (s, fs, analog, rough);
        return poleMargin (c) >= 0.5 * poleMargin (analog);
    }

    /** Stable, with poles so far inside the unit circle (radius 0.9 at most) that they can't ring as a sharp resonance,
        wherever the analog ones are. The analog poles of a deep, wide cut near Nyquist sit almost at the centre, so sound
        turns down inverted designs that are perfectly calm (radius 0.5 .. 0.9) and follow the curve best: those are judged
        against it instead. */
    bool calm (const BiquadCoeffs& c) noexcept { return stable (c) && poleMargin (c) >= 0.1; }
}

namespace
{
    bool sameCoeffs (const BiquadCoeffs& a, const BiquadCoeffs& b) noexcept
    {
        const std::equal_to<double> same;
        return same (a.b0, b.b0) && same (a.b1, b.b1) && same (a.b2, b.b2) && same (a.a1, b.a1) && same (a.a2, b.a2);
    }

    bool sameSection (const AnalogSection& a, const AnalogSection& b) noexcept
    {
        const std::equal_to<double> same;   // exactly the same coefficients
        return a.firstOrder == b.firstOrder && a.allPass == b.allPass
            && same (a.n2, b.n2) && same (a.n1, b.n1) && same (a.n0, b.n0) && same (a.d1, b.d1) && same (a.d0, b.d0);
    }

    /** The band a section is designed for: its overall gain and how many identical copies of the section it holds. */
    struct BandContext
    {
        double gainDb = 0.0;
        int copies = 1;
    };

    /** The section designed the standard way (rough collects where it fell back on something known to be rough).
        Cut-type sections (zeros below / sharper than the poles) are designed as the reciprocal boost section (r) and
        inverted: their poles then stay well below Nyquist and the match is far better. The boost section's zeros become
        the poles, though, and a fitted zero may touch the unit circle (a skirt very wide or close to Nyquist). If
        inverting doesn't give a sound section, it is designed the right way up, its poles straight from the analog ones:
        always inside. (No coefficient is clamped: holding b2 back alone once pushed a pole of very sharp, very low
        resonant shelves past z = 1.) */
    BiquadCoeffs primarySection (const AnalogSection& s, double fs, AnalogSection& r, bool& reciprocal, int& rough) noexcept
    {
        reciprocal = false;
        if (! s.allPass)
        {
            if (s.firstOrder)
            {
                if (std::abs (s.n1) > 1.0e-15 && s.n0 > 0.0 && s.n0 / s.n1 < s.d0 * (1.0 - 1.0e-9))
                {
                    r.firstOrder = true;
                    r.n1 = 1.0 / s.n1; r.n0 = s.d0 / s.n1; r.d1 = 1.0; r.d0 = s.n0 / s.n1;
                    reciprocal = true;
                }
            }
            else if (s.n2 > 0.0 && s.n0 > 0.0 && s.n1 > 0.0)
            {
                const double wn = std::sqrt (s.n0 / s.n2), zn = (s.n1 / s.n2) / (2.0 * wn);
                const double wd = std::sqrt (s.d0), zd = s.d1 / (2.0 * wd);
                const bool sameFreq = std::abs (wn - wd) < 1.0e-9 * wd;
                if ((! sameFreq && wn < wd) || (sameFreq && zn < zd))
                {
                    r.n2 = 1.0 / s.n2; r.n1 = s.d1 / s.n2; r.n0 = s.d0 / s.n2;
                    r.d1 = s.n1 / s.n2; r.d0 = s.n0 / s.n2;
                    reciprocal = true;
                }
            }
            if (reciprocal)
            {
                const auto c = invert (matchCore (r, fs, rough));
                if (sound (c, s, fs)) return c;
                if (calm (c)) rough |= roughTurn;
                // The section the right way up, its poles straight from the analog ones: matched, or by the prewarped bilinear
                // transform where that strays less from the analog section (the matched fit can miss DC by tens of dB when an
                // overdamped section's lower pole lies far below the audio band).
                const auto matched = matchCore (s, fs, rough), warped = bilinear (s, fs);
                return strayDb (matched, s, fs) <= strayDb (warped, s, fs) ? matched : warped;
            }
        }
        return matchCore (s, fs, rough);
    }

    /** Level checks of designs against the analog ones (Judge, BandJudge) all look at the same grid: DC, log spaced up to a
        quarter of the top of the audio band (20 kHz, or 0.9 Nyquist), evenly spaced from there to the top (the designs
        differ most there) and a few points above it, up to 0.95 Nyquist. Returns the number of points. */
    constexpr double kAuditEnd = 0.95 * kPi;
    constexpr int kAuditLog = 12, kAuditLin = 12, kAuditHigh = 6, kAuditPoints = 1 + kAuditLog + kAuditLin + kAuditHigh;

    int auditGrid (double fs, double* w, double& wTop) noexcept
    {
        wTop = std::min (0.9 * kPi, kTwoPi * 20000.0 / fs);
        int n = 0;
        w[n++] = 0.0;
        constexpr double wLow = 0.0005 * kPi;
        const double wMid = 0.25 * wTop;
        const double step = std::pow (wMid / wLow, 1.0 / (double) (kAuditLog - 1));
        double wr = wLow;
        for (int i = 0; i < kAuditLog; ++i, wr *= step) w[n++] = wr;
        for (int i = 1; i <= kAuditLin; ++i) w[n++] = wMid + (wTop - wMid) * i / (double) kAuditLin;
        for (int i = 1; i <= kAuditHigh; ++i) w[n++] = wTop + (kAuditEnd - wTop) * i / (double) kAuditHigh;
        return n;
    }

    /** |H|^2 of an analog section at wr (rad/sample). */
    double analogPower (const AnalogSection& s, double wr, double fs) noexcept
    {
        const double x = wr * fs, x2 = x * x;
        double num, den;
        if (s.firstOrder)
        {
            num = s.n0 * s.n0 + s.n1 * s.n1 * x2;
            den = s.d0 * s.d0 + x2;
        }
        else
        {
            const double nr = s.n0 - s.n2 * x2, dr = s.d0 - x2;
            num = nr * nr + s.n1 * s.n1 * x2;
            den = dr * dr + s.d1 * s.d1 * x2;
        }
        return num / std::max (1.0e-300, den);
    }

    /** |H|^2 of a biquad at the angle whose cosine is cw. */
    double digitalPower (const BiquadCoeffs& c, double cw) noexcept
    {
        const double c2w = 2.0 * cw * cw - 1.0;
        const double bb = c.b0 * c.b0 + c.b1 * c.b1 + c.b2 * c.b2 + 2.0 * (c.b0 * c.b1 + c.b1 * c.b2) * cw + 2.0 * c.b0 * c.b2 * c2w;
        const double aa = 1.0 + c.a1 * c.a1 + c.a2 * c.a2 + 2.0 * (c.a1 + c.a1 * c.a2) * cw + 2.0 * c.a2 * c2w;
        return std::max (0.0, bb) / std::max (1.0e-300, aa);
    }

    double powerDb (double p) noexcept { return 10.0 * std::log10 (std::max (1.0e-30, p)); }

    /** The angle of a complex pair of roots of z^2 + p1 z + p2, or -1. */
    double rootAngle (double p1, double p2) noexcept
    {
        return p1 * p1 < 4.0 * p2 && p2 > 0.0 ? std::acos (std::clamp (-p1 / (2.0 * std::sqrt (p2)), -1.0, 1.0)) : -1.0;
    }

    /** The error of a digital level (ld) against the analog one (la), dB, levels under floor counting as floor. In the
        audio band either way; above it only excess level, a tenth (a resonance there mustn't ring; missing level there
        can't be heard). */
    double auditError (double ld, double la, double floor, bool audible) noexcept
    {
        const double e = std::max (ld, floor) - std::max (la, floor);
        return audible ? std::abs (e) : 0.1 * std::max (0.0, e);
    }

    /** Judges designs of a section against the analog one: the largest level error on the audit grid, at the analog
        section's pole and zero frequencies and at the design's own pole and zero angles, so a resonance or a dip that isn't
        where the analog one is can't hide between grid points. Within a band, the section's error counts once per
        identical copy and levels 80 dB under 0 dB in the band don't count; alone, levels 60 dB under the section's peak
        (and under -60 dB) don't. */
    class Judge
    {
    public:
        Judge (const AnalogSection& s, double fs, const BandContext* band) noexcept
            : section (s), sampleRate (fs),
              gainDb (band != nullptr ? band->gainDb : 0.0), copies (band != nullptr ? (double) band->copies : 1.0)
        {
            n = auditGrid (fs, w, wTop);
            const double T = 1.0 / fs;
            if (! s.firstOrder)
            {
                add (std::sqrt (std::max (0.0, s.d0)) * T);
                if (std::abs (s.n2) > 1.0e-300 && s.n0 / s.n2 > 0.0) add (std::sqrt (s.n0 / s.n2) * T);
            }
            double top = -1.0e300;
            for (int i = 0; i < n; ++i)
            {
                cosW[i] = std::cos (w[i]);
                analogDb[i] = powerDb (analogPower (s, w[i], fs));
                top = std::max (top, analogDb[i]);
            }
            floor = band != nullptr ? -80.0 : std::min (top - 60.0, -60.0);
        }

        double error (const BiquadCoeffs& c) const noexcept
        {
            double worst = 0.0;
            for (int i = 0; i < n; ++i)
                worst = std::max (worst, pointError (c, w[i], cosW[i], analogDb[i]));
            for (const double wr : { rootAngle (c.a1, c.a2), std::abs (c.b0) > 1.0e-300 ? rootAngle (c.b1 / c.b0, c.b2 / c.b0) : -1.0 })
                if (wr > 0.0 && wr <= kAuditEnd)
                    worst = std::max (worst, pointError (c, wr, std::cos (wr), powerDb (analogPower (section, wr, sampleRate))));
            return std::isfinite (worst) ? worst : 1.0e300;
        }

    private:
        static constexpr int kMaxPoints = kAuditPoints + 2;

        const AnalogSection& section;
        const double sampleRate, gainDb, copies;
        double wTop = 0.0, floor = -80.0;
        int n = 0;
        double w[kMaxPoints] {}, cosW[kMaxPoints] {}, analogDb[kMaxPoints] {};

        void add (double wr) noexcept
        {
            if (n < kMaxPoints && std::isfinite (wr) && wr > 0.0 && wr <= kAuditEnd)
                w[n++] = wr;
        }

        double pointError (const BiquadCoeffs& c, double wr, double cw, double la) const noexcept
        {
            return auditError (gainDb + copies * powerDb (digitalPower (c, cw)), gainDb + copies * la, floor,
                               wr <= wTop * (1.0 + 1.0e-12));
        }
    };

    /** Judges a whole band's design (its gain left out) against the analog band on the audit grid and at the design's own
        resonances, levels 80 dB under 0 dB not counting: sections each judged alone (Judge) can still add their errors up. */
    class BandJudge
    {
    public:
        BandJudge (const Analog& a, double fs) noexcept
            : band (a), sampleRate (fs), gainDb (safeDb (std::abs (a.gain)))
        {
            n = auditGrid (fs, w, wTop);
            for (int i = 0; i < n; ++i)
            {
                cosW[i] = std::cos (w[i]);
                analogDb[i] = analogLevel (w[i]);
            }
        }

        double error (const std::array<BiquadCoeffs, kMaxSections>& sections) const noexcept
        {
            double worst = 0.0;
            for (int i = 0; i < n; ++i)
                worst = std::max (worst, pointError (sections, w[i], cosW[i], analogDb[i]));
            for (int k = 0; k < band.numSections; ++k)
            {
                const auto& c = sections[(size_t) k];
                const double wr = rootAngle (c.a1, c.a2);
                if (wr > 0.0 && wr <= kAuditEnd && (k == 0 || ! sameCoeffs (c, sections[(size_t) k - 1])))
                    worst = std::max (worst, pointError (sections, wr, std::cos (wr), analogLevel (wr)));
            }
            return std::isfinite (worst) ? worst : 1.0e300;
        }

    private:
        const Analog& band;
        const double sampleRate, gainDb;
        double wTop = 0.0;
        int n = 0;
        double w[kAuditPoints] {}, cosW[kAuditPoints] {}, analogDb[kAuditPoints] {};

        double analogLevel (double wr) const noexcept
        {
            double p = 1.0;
            for (int k = 0; k < band.numSections; ++k)
                p *= analogPower (band.sections[(size_t) k], wr, sampleRate);
            return gainDb + powerDb (p);
        }

        double pointError (const std::array<BiquadCoeffs, kMaxSections>& sections, double wr, double cw, double la) const noexcept
        {
            double p = 1.0;
            for (int k = 0; k < band.numSections; ++k)
                p *= digitalPower (sections[(size_t) k], cw);
            return auditError (gainDb + powerDb (p), la, -80.0, wr <= wTop * (1.0 + 1.0e-12));
        }
    };

    /** A section's digital design. The standard design (primarySection) is kept unless it fell back on something rough:
        poles or resonant zeros too close to Nyquist for the matched z-transform, a numerator fit that had to clamp a zero
        onto the unit circle or to DC, a calm inverted design turned down, or a level at DC more than 0.05 dB off. Then the
        near-Nyquist match (straight, and inverted for cut-type sections) and the prewarped bilinear transform are tried
        too, and the one that follows the analog section best (Judge) is kept. Only a few sections in a hundred, nearly all near Nyquist, get that far.
        standard (if given) receives the standard design. */
    BiquadCoeffs designSection (const AnalogSection& s, double fs, const BandContext* band, BiquadCoeffs* standard = nullptr) noexcept
    {
        AnalogSection r;
        bool reciprocal = false;
        int rough = 0;
        const auto primary = primarySection (s, fs, r, reciprocal, rough);
        if (standard != nullptr)
            *standard = primary;
        if (s.allPass)
            return primary;

        BiquadCoeffs unused;
        placePoles (s, fs, unused, rough);   // poles past the standard map (also of a section designed inverted)

        const double dcAnalog = safeDb (std::abs (s.response (0.0)));
        const double dcDigital = safeDb (std::abs ((primary.b0 + primary.b1 + primary.b2) / (1.0 + primary.a1 + primary.a2)));
        if (std::abs (dcDigital - dcAnalog) > 0.05 && std::max (dcAnalog, dcDigital) > -200.0)
            rough |= roughDc;

        if (rough == 0)
            return primary;

        const Judge judge (s, fs, band);
        BiquadCoeffs best = primary;
        double bestError = judge.error (primary);
        auto consider = [&] (const BiquadCoeffs& c, bool usable)
        {
            if (! usable) return;
            const double e = judge.error (c);
            if (e < bestError - 1.0e-9) { bestError = e; best = c; }
        };
        int ignored = 0;
        const auto nearNyquist = matchCore (s, fs, ignored, true);
        consider (nearNyquist, stable (nearNyquist));
        if (reciprocal)
        {
            const auto inverted = invert (matchCore (r, fs, ignored, true));
            consider (inverted, sound (inverted, s, fs) || calm (inverted));
        }
        const auto warped = bilinear (s, fs);
        consider (warped, stable (warped));
        return best;
    }
}

BiquadCoeffs matchSection (const AnalogSection& s, double fs) noexcept
{
    return designSection (s, fs, nullptr);
}

namespace
{
    /** Cut filters (pure low-pass / high-pass sections): the bilinear transform, pre-warped so the corner lands exactly
        where it is set. It maps the analog curve onto the digital frequency axis monotonically, so a cut can't wiggle,
        bump or jump: corner, Q bump and slope are kept; the only difference from the analog curve is that a high cut
        falls away faster right at the top, where the digital band ends (the classic digital cut). Analog-matching
        cuts can't promise that near Nyquist (they bulged, rippled and jumped).
        A corner towards / past Nyquist eases smoothly up to 0.99 of it, so a high cut dragged to 30 kHz slides off the
        top continuously (raising a cut's cutoff only ever raises the curve).
        Returns false for sections that aren't pure cuts. */
    bool cutSection (const AnalogSection& s, double fs, BiquadCoeffs& c) noexcept
    {
        if (s.allPass) return false;
        const bool lp1 = s.firstOrder && std::abs (s.n1) < 1.0e-300 && s.n0 > 0.0;
        const bool hp1 = s.firstOrder && std::abs (s.n0) < 1.0e-300 && s.n1 > 0.0;
        const bool lp2 = ! s.firstOrder && std::abs (s.n2) < 1.0e-300 && std::abs (s.n1) < 1.0e-300 && s.n0 > 0.0;
        const bool hp2 = ! s.firstOrder && std::abs (s.n0) < 1.0e-300 && std::abs (s.n1) < 1.0e-300 && s.n2 > 0.0;
        if (! (lp1 || hp1 || lp2 || hp2)) return false;

        const double w0 = s.firstOrder ? s.d0 : std::sqrt (std::max (1.0e-18, s.d0));
        const double wa = w0 / fs;   // corner, rad/sample
        constexpr double knee = 0.8 * kPi, room = 0.19 * kPi;
        const double past = wa <= knee ? 0.0 : std::tanh ((wa - knee) / room);   // 0 .. 1 as the corner passes the knee
        const double wd = knee * (wa <= knee ? wa / knee : 1.0) + room * past;   // eases to 0.99 pi
        const double K = w0 / std::tan (0.5 * wd);

        if (s.firstOrder)
        {
            const double a0 = K + s.d0;
            c.b0 = (s.n1 * K + s.n0) / a0;
            c.b1 = (s.n0 - s.n1 * K) / a0;
            c.b2 = 0.0;
            c.a1 = (s.d0 - K) / a0;
            c.a2 = 0.0;
            return true;
        }
        const double d1 = s.d1;
        const double K2 = K * K;
        const double a0 = K2 + d1 * K + s.d0;
        c.b0 = (s.n2 * K2 + s.n0) / a0;
        c.b1 = 2.0 * (s.n0 - s.n2 * K2) / a0;
        c.b2 = (s.n2 * K2 + s.n0) / a0;
        c.a1 = 2.0 * (s.d0 - K2) / a0;
        c.a2 = (K2 - d1 * K + s.d0) / a0;
        return true;
    }
}

Digital designDigital (const Analog& a, double sampleRate, CutStyle style) noexcept
{
    Digital d;
    const double fs = sampleRate > 0.0 ? sampleRate : 44100.0;
    d.numSections = a.numSections;
    std::array<BiquadCoeffs, kMaxSections> standard {};   // every section designed the standard way
    bool swapped = false;
    for (int i = 0; i < a.numSections; ++i)
    {
        const auto& s = a.sections[(size_t) i];
        auto& c = d.sections[(size_t) i];
        int same = -1;   // an identical section earlier in the band: same design
        for (int k = 0; k < i && same < 0; ++k)
            if (sameSection (a.sections[(size_t) k], s)) same = k;
        if (same >= 0)
        {
            c = d.sections[(size_t) same];
            standard[(size_t) i] = standard[(size_t) same];
            continue;
        }
        if (style == CutStyle::matched || ! cutSection (s, fs, c))
        {
            BandContext band;
            band.gainDb = safeDb (std::abs (a.gain));
            band.copies = 0;
            for (int k = i; k < a.numSections; ++k)
                band.copies += sameSection (a.sections[(size_t) k], s) ? 1 : 0;
            c = designSection (s, fs, &band, &standard[(size_t) i]);
            swapped = swapped || ! sameCoeffs (c, standard[(size_t) i]);
        }
        else
            standard[(size_t) i] = c;
    }

    // Sections swapped for near-Nyquist designs: the band as a whole must come out better than its standard design.
    if (swapped)
    {
        const BandJudge judge (a, fs);
        if (judge.error (standard) <= judge.error (d.sections))
            d.sections = standard;
    }

    if (d.numSections == 0 && std::abs (a.gain - 1.0) > 1.0e-12)
        d.numSections = 1;   // pure gain

    if (d.numSections > 0)
    {
        auto& s0 = d.sections[0];
        s0.b0 *= a.gain; s0.b1 *= a.gain; s0.b2 *= a.gain;
    }
    return d;
}

} // namespace eq

//==============================================================================
void EqCascade::reset() noexcept
{
    for (auto& s : state) s = { 0.0, 0.0 };
}

void EqCascade::setDesign (const eq::Digital& d, bool glide) noexcept
{
    plansDirty = true;
    steadyBlocks = 0;
    if (d.numSections != target.numSections)
    {
        if (! glide)
        {
            reset();
            current = target = d;
            ramping = false;
            return;
        }
        // Gliding into a design with a different section count (e.g. the near-Nyquist correction section comes
        // or goes while a cut is swept): pad the shorter one with pass-through sections (whose state is zero
        // and exact) instead of resetting, which would click.
        if (ramping) current = target;
        eq::Digital next = d;
        const int n = std::max (d.numSections, current.numSections);
        for (int i = next.numSections; i < n; ++i) next.sections[(size_t) i] = BiquadCoeffs {};
        for (int i = current.numSections; i < n; ++i)
        {
            current.sections[(size_t) i] = BiquadCoeffs {};
            for (int ch = 0; ch < kMaxChannels; ++ch) state[(size_t) (i * kMaxChannels + ch)] = { 0.0, 0.0 };
        }
        next.numSections = current.numSections = n;
        target = next;
        ramping = true;
        return;
    }

    if (glide)
    {
        if (ramping) current = target;   // previous ramp never ran: start from where we would have ended
        target = d;
        ramping = true;
    }
    else
    {
        current = target = d;
        ramping = false;
    }
}

void EqCascade::ensurePlans() noexcept
{
    if (! plansDirty) return;
    const int ns = target.numSections;
    for (int s = 0; s < ns; ++s)
    {
        const auto& t = target.sections[(size_t) s];
        const bool id = juce::exactlyEqual (t.b0, 1.0) && juce::exactlyEqual (t.b1, 0.0) && juce::exactlyEqual (t.b2, 0.0)
                     && juce::exactlyEqual (t.a1, 0.0) && juce::exactlyEqual (t.a2, 0.0);
        const bool u = id || (std::abs (t.b0 - 1.0) < 1.0e-12 && std::abs (t.b1 - t.a1) < 1.0e-12 && std::abs (t.b2 - t.a2) < 1.0e-12);
        identity[(size_t) s] = id;
        unity[(size_t) s] = u;
        if (! id)
            plans[(size_t) s] = BlockSectionPlan::fromBiquad (t.b0, t.b1, t.b2, t.a1, t.a2);
    }
    plansDirty = false;
}

bool EqCascade::isIdentity (int numChannels) noexcept
{
    if (ramping) return false;
    const int ns = target.numSections;
    if (ns == 0) return true;
    ensurePlans();
    const int nc = std::clamp (numChannels, 1, kMaxChannels);
    for (int s = 0; s < ns; ++s)
    {
        if (identity[(size_t) s]) continue;
        if (! unity[(size_t) s]) return false;
        for (int c = 0; c < nc; ++c)
        {
            const auto& z = state[(size_t) (s * kMaxChannels + c)];
            if (z[0] != 0.0 || z[1] != 0.0) return false;
        }
    }
    return true;
}

void EqCascade::process (int ch, float* data, int n) noexcept
{
    const int ns = target.numSections;
    if (ns == 0 || n <= 0) return;

    if (! ramping)
    {
        MonoSection secs[eq::kMaxSections];
        const int na = collectMonoSections (ch, secs, eq::kMaxSections);
        int a = 0;
        for (; a + 4 <= na; a += 4)
        {
            const BlockSectionPlan* ps[4] = { secs[a].plan, secs[a + 1].plan, secs[a + 2].plan, secs[a + 3].plan };
            double* s1[4] = { secs[a].s1, secs[a + 1].s1, secs[a + 2].s1, secs[a + 3].s1 };
            double* s2[4] = { secs[a].s2, secs[a + 1].s2, secs[a + 2].s2, secs[a + 3].s2 };
            BlockSectionPlan::processMonoTdfCascade<4> (ps, s1, s2, data, n);
        }
        if (na - a == 3)
        {
            const BlockSectionPlan* ps[3] = { secs[a].plan, secs[a + 1].plan, secs[a + 2].plan };
            double* s1[3] = { secs[a].s1, secs[a + 1].s1, secs[a + 2].s1 };
            double* s2[3] = { secs[a].s2, secs[a + 1].s2, secs[a + 2].s2 };
            BlockSectionPlan::processMonoTdfCascade<3> (ps, s1, s2, data, n);
        }
        else if (na - a == 2)
        {
            const BlockSectionPlan* ps[2] = { secs[a].plan, secs[a + 1].plan };
            double* s1[2] = { secs[a].s1, secs[a + 1].s1 };
            double* s2[2] = { secs[a].s2, secs[a + 1].s2 };
            BlockSectionPlan::processMonoTdfCascade<2> (ps, s1, s2, data, n);
        }
        else if (na - a == 1)
        {
            secs[a].plan->processMono (*secs[a].s1, *secs[a].s2, data, n);
        }
        return;
    }

    for (int s = 0; s < ns; ++s)
    {
        auto& z = state[(size_t) (s * kMaxChannels + ch)];
        double z1 = z[0], z2 = z[1];
        const auto& t = target.sections[(size_t) s];
        const auto& c = current.sections[(size_t) s];
        const double inv = 1.0 / (double) n;
        const double db0 = (t.b0 - c.b0) * inv, db1 = (t.b1 - c.b1) * inv, db2 = (t.b2 - c.b2) * inv;
        const double da1 = (t.a1 - c.a1) * inv, da2 = (t.a2 - c.a2) * inv;
        double b0 = c.b0, b1 = c.b1, b2 = c.b2, a1 = c.a1, a2 = c.a2;
        for (int i = 0; i < n; ++i)
        {
            b0 += db0; b1 += db1; b2 += db2; a1 += da1; a2 += da2;
            const double x = data[i];
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            data[i] = (float) y;
        }

        z[0] = flushDenormal (z1);
        z[1] = flushDenormal (z2);
    }
}

void EqCascade::process (float* left, float* right, int n) noexcept
{
    const int ns = target.numSections;
    if (ns == 0 || n <= 0) return;

    if (! ramping)
    {
        ensurePlans();
        int activeIdx[eq::kMaxSections];
        int na = 0;
        for (int s = 0; s < ns; ++s)
        {
            if (identity[(size_t) s]) continue;
            const auto& l = state[(size_t) (s * kMaxChannels)];
            const auto& r = state[(size_t) (s * kMaxChannels + 1)];
            if (unity[(size_t) s] && l[0] == 0.0 && l[1] == 0.0 && r[0] == 0.0 && r[1] == 0.0) continue;
            activeIdx[na++] = s;
        }
        if (na == 0) return;
        if (na == 1)
        {
            const int s = activeIdx[0];
            auto& l = state[(size_t) (s * kMaxChannels)];
            auto& r = state[(size_t) (s * kMaxChannels + 1)];
            plans[(size_t) s].processStereo (l[0], l[1], r[0], r[1], left, right, n);
            return;
        }
        // Multiple sections: tile into L1-resident Double2[64] and run pairs via processDouble2Cascade!
        constexpr int kTile = 64;
        Double2 tile[kTile];
        Double2 st1[eq::kMaxSections], st2[eq::kMaxSections];
        for (int a = 0; a < na; ++a)
        {
            const int s = activeIdx[a];
            const auto& l = state[(size_t) (s * kMaxChannels)];
            const auto& r = state[(size_t) (s * kMaxChannels + 1)];
            st1[a] = pair (l[0], r[0]);
            st2[a] = pair (l[1], r[1]);
        }
        for (int off = 0; off < n; off += kTile)
        {
            const int m = std::min (kTile, n - off);
            int i = 0;
            for (; i + 4 <= m; i += 4)
            {
                Double2 l01, l23, r01, r23;
                widen (load4 (left + off + i), l01, l23);
                widen (load4 (right + off + i), r01, r23);
                tile[i]     = zipLow (l01, r01);
                tile[i + 1] = zipHigh (l01, r01);
                tile[i + 2] = zipLow (l23, r23);
                tile[i + 3] = zipHigh (l23, r23);
            }
            for (; i < m; ++i) tile[i] = pair ((double) left[off + i], (double) right[off + i]);

            int a = 0;
            for (; a + 4 <= na; a += 4)
            {
                const BlockSectionPlan* ps[4] = { &plans[(size_t) activeIdx[a]], &plans[(size_t) activeIdx[a + 1]],
                                                  &plans[(size_t) activeIdx[a + 2]], &plans[(size_t) activeIdx[a + 3]] };
                Double2* s1p[4] = { &st1[a], &st1[a + 1], &st1[a + 2], &st1[a + 3] };
                Double2* s2p[4] = { &st2[a], &st2[a + 1], &st2[a + 2], &st2[a + 3] };
                BlockSectionPlan::processDouble2TdfCascade<4> (ps, s1p, s2p, tile, m);
            }
            if (na - a == 3)
            {
                const BlockSectionPlan* ps[3] = { &plans[(size_t) activeIdx[a]], &plans[(size_t) activeIdx[a + 1]], &plans[(size_t) activeIdx[a + 2]] };
                Double2* s1p[3] = { &st1[a], &st1[a + 1], &st1[a + 2] };
                Double2* s2p[3] = { &st2[a], &st2[a + 1], &st2[a + 2] };
                BlockSectionPlan::processDouble2TdfCascade<3> (ps, s1p, s2p, tile, m);
            }
            else if (na - a == 2)
            {
                const BlockSectionPlan* ps[2] = { &plans[(size_t) activeIdx[a]], &plans[(size_t) activeIdx[a + 1]] };
                Double2* s1p[2] = { &st1[a], &st1[a + 1] };
                Double2* s2p[2] = { &st2[a], &st2[a + 1] };
                BlockSectionPlan::processDouble2TdfCascade<2> (ps, s1p, s2p, tile, m);
            }
            else if (na - a == 1)
            {
                plans[(size_t) activeIdx[a]].processDouble2 (st1[a], st2[a], tile, m);
            }

            i = 0;
            for (; i + 4 <= m; i += 4)
            {
                store4 (left + off + i,  narrow (zipLow (tile[i], tile[i + 1]), zipLow (tile[i + 2], tile[i + 3])));
                store4 (right + off + i, narrow (zipHigh (tile[i], tile[i + 1]), zipHigh (tile[i + 2], tile[i + 3])));
            }
            for (; i < m; ++i)
            {
                left[off + i]  = (float) first (tile[i]);
                right[off + i] = (float) second (tile[i]);
            }
        }
        for (int a = 0; a < na; ++a)
        {
            const int s = activeIdx[a];
            state[(size_t) (s * kMaxChannels)]     = { flushDenormal (first (st1[a])),  flushDenormal (first (st2[a])) };
            state[(size_t) (s * kMaxChannels + 1)] = { flushDenormal (second (st1[a])), flushDenormal (second (st2[a])) };
        }
        return;
    }

    for (int s = 0; s < ns; ++s)
    {
        auto& l = state[(size_t) (s * kMaxChannels)];
        auto& r = state[(size_t) (s * kMaxChannels + 1)];
        const auto& t = target.sections[(size_t) s];
        Double2 z1 = pair (l[0], r[0]), z2 = pair (l[1], r[1]);
        const auto& c = current.sections[(size_t) s];
        const double inv = 1.0 / (double) n;
        const Double2 db0 = pair ((t.b0 - c.b0) * inv), db1 = pair ((t.b1 - c.b1) * inv), db2 = pair ((t.b2 - c.b2) * inv);
        const Double2 da1 = pair ((t.a1 - c.a1) * inv), da2 = pair ((t.a2 - c.a2) * inv);
        Double2 b0 = pair (c.b0), b1 = pair (c.b1), b2 = pair (c.b2), a1 = pair (c.a1), a2 = pair (c.a2);
        auto step = [&] (Double2 x) noexcept -> Double2
        {
            b0 += db0; b1 += db1; b2 += db2; a1 += da1; a2 += da2;
            const Double2 y = z1 + b0 * x;
            const Double2 t1 = z2 + b1 * x;
            const Double2 t2 = b2 * x;
            z1 = t1 - a1 * y;
            z2 = t2 - a2 * y;
            return y;
        };
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            Double2 l01, l23, r01, r23;
            widen (load4 (left + i), l01, l23);
            widen (load4 (right + i), r01, r23);
            const Double2 y0 = step (zipLow  (l01, r01));
            const Double2 y1 = step (zipHigh (l01, r01));
            const Double2 y2 = step (zipLow  (l23, r23));
            const Double2 y3 = step (zipHigh (l23, r23));
            store4 (left + i,  narrow (zipLow  (y0, y1), zipLow  (y2, y3)));
            store4 (right + i, narrow (zipHigh (y0, y1), zipHigh (y2, y3)));
        }
        for (; i < n; ++i)
        {
            const Double2 y = step (pair ((double) left[i], (double) right[i]));
            left[i] = (float) first (y);
            right[i] = (float) second (y);
        }
        l = { flushDenormal (first (z1)), flushDenormal (first (z2)) };
        r = { flushDenormal (second (z1)), flushDenormal (second (z2)) };
    }
}

int EqCascade::collectStereoSections (StereoSection* out, int maxOut) noexcept
{
    const int ns = target.numSections;
    if (ns == 0) return 0;
    ensurePlans();
    int count = 0;
    for (int s = 0; s < ns && count < maxOut; ++s)
    {
        if (identity[(size_t) s]) continue;
        auto& l = state[(size_t) (s * kMaxChannels)];
        auto& r = state[(size_t) (s * kMaxChannels + 1)];
        if (unity[(size_t) s] && l[0] == 0.0 && l[1] == 0.0 && r[0] == 0.0 && r[1] == 0.0) continue;
        out[count++] = { &plans[(size_t) s], &l[0], &l[1], &r[0], &r[1] };
    }
    return count;
}

int EqCascade::collectMonoSections (int ch, MonoSection* out, int maxOut) noexcept
{
    const int ns = target.numSections;
    if (ns == 0 || ch < 0 || ch >= kMaxChannels) return 0;
    ensurePlans();
    int count = 0;
    for (int s = 0; s < ns && count < maxOut; ++s)
    {
        if (identity[(size_t) s]) continue;
        auto& z = state[(size_t) (s * kMaxChannels + ch)];
        if (unity[(size_t) s] && z[0] == 0.0 && z[1] == 0.0) continue;
        out[count++] = { &plans[(size_t) s], &z[0], &z[1] };
    }
    return count;
}

void EqCascade::processDouble2 (Double2* io, int n) noexcept
{
    StereoSection secs[eq::kMaxSections];
    const int na = collectStereoSections (secs, eq::kMaxSections);
    if (na == 0 || n <= 0) return;
    int a = 0;
    for (; a + 1 < na; a += 2)
    {
        Double2 s1a = pair (*secs[a].s1L,     *secs[a].s1R),     s2a = pair (*secs[a].s2L,     *secs[a].s2R);
        Double2 s1b = pair (*secs[a + 1].s1L, *secs[a + 1].s1R), s2b = pair (*secs[a + 1].s2L, *secs[a + 1].s2R);
        BlockSectionPlan::processDouble2Cascade (*secs[a].plan, s1a, s2a, *secs[a + 1].plan, s1b, s2b, io, n);
        *secs[a].s1L     = flushDenormal (first (s1a));  *secs[a].s2L     = flushDenormal (first (s2a));
        *secs[a].s1R     = flushDenormal (second (s1a)); *secs[a].s2R     = flushDenormal (second (s2a));
        *secs[a + 1].s1L = flushDenormal (first (s1b));  *secs[a + 1].s2L = flushDenormal (first (s2b));
        *secs[a + 1].s1R = flushDenormal (second (s1b)); *secs[a + 1].s2R = flushDenormal (second (s2b));
    }
    if (a < na)
    {
        Double2 s1a = pair (*secs[a].s1L, *secs[a].s1R), s2a = pair (*secs[a].s2L, *secs[a].s2R);
        secs[a].plan->processDouble2 (s1a, s2a, io, n);
        *secs[a].s1L = flushDenormal (first (s1a));  *secs[a].s2L = flushDenormal (first (s2a));
        *secs[a].s1R = flushDenormal (second (s1a)); *secs[a].s2R = flushDenormal (second (s2a));
    }
}

void EqCascade::advance() noexcept
{
    if (ramping)
    {
        current = target;
        ramping = false;
    }
}

} // namespace st::dsp
