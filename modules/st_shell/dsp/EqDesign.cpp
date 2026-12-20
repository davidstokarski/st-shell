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
    double safeDb (double mag) noexcept { return 20.0 * std::log10 (std::max (1.0e-15, mag)); }

    /** Matched design of a section oriented so that its poles are the "easier" part (see matchSection). */
    BiquadCoeffs matchCore (const AnalogSection& s, double fs) noexcept
    {
        const double T = 1.0 / fs;
        BiquadCoeffs c;

        if (s.firstOrder)
        {
            const double p = std::max (1.0e-9, s.d0);
            const double wz = std::abs (s.n1) > 1.0e-15 ? std::abs (s.n0 / s.n1) : 0.0;
            const double wMax = std::max (p, wz);
            const double settled = std::abs (safeDb (std::abs (s.response (kPi * fs))) - safeDb (std::abs (s.n1)));

            if ((wMax * T < kBilinearLimit && settled < 0.05) || p * T > 0.95 * kPi)
            {
                const double K = p * T < 0.95 * kPi ? p / std::tan (0.5 * p * T) : 2.0 * fs;
                const double a0 = K + s.d0, a1 = s.d0 - K;
                c.b0 = (s.n1 * K + s.n0) / a0;
                c.b1 = (s.n0 - s.n1 * K) / a0;
                c.a1 = a1 / a0;
                return c;
            }

            c.a1 = -std::exp (-p * T);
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
        const double zeta = s.d1 / (2.0 * wp);
        const double wz = std::abs (s.n2) > 1.0e-15 ? std::sqrt (std::abs (s.n0 / s.n2))
                        : (std::abs (s.n1) > 1.0e-15 ? std::abs (s.n0 / s.n1) : 0.0);
        const double wMax = std::max (wp, wz);

        auto bilinear = [&] (double K, bool numeratorToo)
        {
            const double K2 = K * K;
            const double a0 = K2 + s.d1 * K + s.d0;
            c.a1 = 2.0 * (s.d0 - K2) / a0;
            c.a2 = (K2 - s.d1 * K + s.d0) / a0;
            if (numeratorToo)
            {
                c.b0 = (s.n2 * K2 + s.n1 * K + s.n0) / a0;
                c.b1 = 2.0 * (s.n0 - s.n2 * K2) / a0;
                c.b2 = (s.n2 * K2 - s.n1 * K + s.n0) / a0;
            }
        };

        // Low sections whose response has fully settled by Nyquist: the prewarped bilinear transform is
        // exact enough and numerically best conditioned.
        const double settled = std::abs (safeDb (std::abs (s.response (kPi * fs))) - safeDb (std::abs (s.n2)));
        if (wMax * T < kBilinearLimit && settled < 0.05)
        {
            bilinear (wp / std::tan (0.5 * wp * T), true);
            return c;
        }

        // Poles: impulse invariance (exact pole positions) unless the resonance lies beyond Nyquist.
        if (zeta < 1.0)
        {
            const double wd = wp * T * std::sqrt (1.0 - zeta * zeta);
            if (wd < 0.95 * kPi)
            {
                const double e = std::exp (-zeta * wp * T);
                c.a1 = -2.0 * e * std::cos (wd);
                c.a2 = e * e;
            }
            else
                bilinear (2.0 * fs, false);
        }
        else
        {
            const double r = std::sqrt (zeta * zeta - 1.0);
            const double e1 = std::exp (-(zeta - r) * wp * T), e2 = std::exp (-(zeta + r) * wp * T);
            c.a1 = -(e1 + e2);
            c.a2 = e1 * e2;
        }

        if (s.allPass)
        {
            c.b0 = c.a2; c.b1 = c.a1; c.b2 = 1.0;
            return c;
        }

        const double A0 = std::pow (1.0 + c.a1 + c.a2, 2.0);
        const double A1 = std::pow (1.0 - c.a1 + c.a2, 2.0);
        const double A2 = -4.0 * c.a2;
        const double h0 = std::norm (s.response (0.0));
        const double hn = std::norm (s.response (kPi * fs));

        const double wmAnalog = wz > 0.0 ? std::sqrt (wp * wz) : wp;
        const double wm = std::clamp (wmAnalog * T, kBilinearLimit, 0.9 * kPi);
        const double hm = std::norm (s.response (wm * fs));
        const double phi1 = std::pow (std::sin (0.5 * wm), 2.0);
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
        // matched z-transform, like the poles, and fit only the section gain (log-domain least squares).
        if (s.n2 > 0.0 && s.n0 > 0.0)
        {
            const double zn = (s.n1 / s.n2) / (2.0 * wz);
            const double wzd = wz * T * std::sqrt (std::max (0.0, 1.0 - zn * zn));
            if (zn < 0.4 && wzd < 0.9 * kPi)
            {
                const double e = std::exp (-zn * wz * T);
                const double u1 = -2.0 * e * std::cos (wzd), u2 = e * e;
                double sumW = 0.0, sumL = 0.0;
                constexpr int nGrid = 24;
                for (int i = 0; i < nGrid; ++i)
                {
                    const double w = i == 0 ? 0.0 : (i == 1 ? kPi : kPi * std::pow (0.004, 1.0 - (double) (i - 2) / (double) (nGrid - 3)));
                    const std::complex<double> z1 = std::polar (1.0, -w);
                    const double bu = std::norm (1.0 + u1 * z1 + u2 * z1 * z1);
                    const double au = std::norm (1.0 + c.a1 * z1 + c.a2 * z1 * z1);
                    const double h = std::norm (s.response (w * fs));
                    if (bu < 1.0e-30 || h < 1.0e-30) continue;
                    const double weight = i == 0 ? 20.0 : (i == 1 ? 3.0 : 1.0);
                    sumL += weight * 0.5 * std::log (h * au / bu);
                    sumW += weight;
                }
                const double k = sumW > 0.0 ? std::exp (sumL / sumW) : 1.0;
                c.b0 = k; c.b1 = k * u1; c.b2 = k * u2;
                return c;
            }
        }

        // General: fit |B|^2 = B0*phi0 + B1*phi1 + B2*phi2 (linear in B) to |H|^2 |A|^2 by weighted least squares
        // on relative error, with DC, Nyquist and wm weighted heavily (after Vicanek's matched design, which
        // matches exactly at those three points; the extra points keep wide skirts near Nyquist right).
        double M[3][3] = {}, v[3] = {};
        double tMax = 0.0;
        constexpr int nGrid = 28;
        double grid[nGrid], target[nGrid], weightMul[nGrid];
        grid[0] = 0.0;        weightMul[0] = 12.0;
        grid[1] = kPi;        weightMul[1] = 12.0;
        grid[2] = wm;         weightMul[2] = 12.0;
        for (int i = 3; i < nGrid; ++i)
        {
            grid[i] = kPi * std::pow (0.004, 1.0 - (double) (i - 3) / (double) (nGrid - 4));
            weightMul[i] = 1.0;
        }
        for (int i = 0; i < nGrid; ++i)
        {
            const double p1 = std::pow (std::sin (0.5 * grid[i]), 2.0), p0 = 1.0 - p1, p2 = 4.0 * p0 * p1;
            target[i] = std::norm (s.response (grid[i] * fs)) * (A0 * p0 + A1 * p1 + A2 * p2);
            tMax = std::max (tMax, target[i]);
        }
        for (int i = 0; i < nGrid; ++i)
        {
            const double p1 = std::pow (std::sin (0.5 * grid[i]), 2.0), p0 = 1.0 - p1, p2 = 4.0 * p0 * p1;
            const double r[3] = { p0, p1, p2 };
            const double w = weightMul[i] / (target[i] + 1.0e-7 * tMax + 1.0e-300);
            const double w2 = w * w;
            for (int a = 0; a < 3; ++a)
            {
                v[a] += w2 * r[a] * target[i];
                for (int b = 0; b < 3; ++b) M[a][b] += w2 * r[a] * r[b];
            }
        }

        const double det = M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1])
                         - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0])
                         + M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
        double B0, B1, B2;
        if (std::abs (det) > 1.0e-300 && std::isfinite (det))
        {
            auto solve = [&] (int col)
            {
                double m[3][3];
                for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) m[a][b] = b == col ? v[a] : M[a][b];
                return (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
                      - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
                      + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0])) / det;
            };
            B0 = solve (0); B1 = solve (1); B2 = solve (2);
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
        B0 = std::max (0.0, B0);
        B1 = std::max (0.0, B1);

        const double sb0 = std::sqrt (B0), sb1 = std::sqrt (B1);
        const double W = 0.5 * (sb0 + sb1);
        if (W * W + B2 < 0.0) B2 = -W * W;

        c.b0 = 0.5 * (W + std::sqrt (std::max (0.0, W * W + B2)));
        c.b1 = 0.5 * (sb0 - sb1);
        c.b2 = c.b0 > 1.0e-300 ? -B2 / (4.0 * c.b0) : 0.0;
        return c;
    }

    BiquadCoeffs invert (BiquadCoeffs c) noexcept
    {
        if (std::abs (c.b2) > 0.99995 * std::abs (c.b0)) c.b2 = std::copysign (0.99995 * std::abs (c.b0), c.b2);   // keep poles inside
        const double g = 1.0 / c.b0;
        return { g, c.a1 * g, c.a2 * g, c.b1 * g, c.b2 * g };
    }
}

BiquadCoeffs matchSection (const AnalogSection& s, double fs) noexcept
{
    // Cut-type sections (zeros below / sharper than the poles) are designed as the reciprocal boost
    // section and inverted: their poles then stay well below Nyquist and the match is far better.
    if (! s.allPass)
    {
        if (s.firstOrder)
        {
            if (std::abs (s.n1) > 1.0e-15 && s.n0 > 0.0 && s.n0 / s.n1 < s.d0 * (1.0 - 1.0e-9))
            {
                AnalogSection r;
                r.firstOrder = true;
                r.n1 = 1.0 / s.n1; r.n0 = s.d0 / s.n1; r.d1 = 1.0; r.d0 = s.n0 / s.n1;
                return invert (matchCore (r, fs));
            }
        }
        else if (s.n2 > 0.0 && s.n0 > 0.0 && s.n1 > 0.0)
        {
            const double wn = std::sqrt (s.n0 / s.n2), zn = (s.n1 / s.n2) / (2.0 * wn);
            const double wd = std::sqrt (s.d0), zd = s.d1 / (2.0 * wd);
            const bool sameFreq = std::abs (wn - wd) < 1.0e-9 * wd;
            if ((! sameFreq && wn < wd) || (sameFreq && zn < zd))
            {
                AnalogSection r;
                r.n2 = 1.0 / s.n2; r.n1 = s.d1 / s.n2; r.n0 = s.d0 / s.n2;
                r.d1 = s.n1 / s.n2; r.d0 = s.n0 / s.n2;
                return invert (matchCore (r, fs));
            }
        }
    }
    return matchCore (s, fs);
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
    for (int i = 0; i < a.numSections; ++i)
        if (style == CutStyle::matched || ! cutSection (a.sections[(size_t) i], fs, d.sections[(size_t) i]))
            d.sections[(size_t) i] = matchSection (a.sections[(size_t) i], fs);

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

namespace
{
    BlockSection blockSection (const BiquadCoeffs& k) noexcept
    {
        return { -k.a1, 1.0, -k.a2, 0.0, k.b1 - k.a1 * k.b0, k.b2 - k.a2 * k.b0, 1.0, 0.0, k.b0 };
    }
}

void EqCascade::process (int ch, float* data, int n) noexcept
{
    const int ns = target.numSections;
    if (ns == 0 || n <= 0) return;

    for (int s = 0; s < ns; ++s)
    {
        auto& z = state[(size_t) (s * kMaxChannels + ch)];
        double z1 = z[0], z2 = z[1];
        const auto& t = target.sections[(size_t) s];

        if (! ramping)
        {
            blockSection (t).process (z[0], z[1], data, n);
            continue;
        }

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

    for (int s = 0; s < ns; ++s)
    {
        auto& l = state[(size_t) (s * kMaxChannels)];
        auto& r = state[(size_t) (s * kMaxChannels + 1)];
        const auto& t = target.sections[(size_t) s];
        if (! ramping)
        {
            double* const first[] { &l[0], &r[0] };
            double* const second[] { &l[1], &r[1] };
            float* const x[] { left, right };
            blockSection (t).process<2> (first, second, x, n);
            continue;
        }
        Double2 z1 = pair (l[0], r[0]), z2 = pair (l[1], r[1]);
        const auto& c = current.sections[(size_t) s];
        const double inv = 1.0 / (double) n;
        const Double2 db0 = pair ((t.b0 - c.b0) * inv), db1 = pair ((t.b1 - c.b1) * inv), db2 = pair ((t.b2 - c.b2) * inv);
        const Double2 da1 = pair ((t.a1 - c.a1) * inv), da2 = pair ((t.a2 - c.a2) * inv);
        Double2 b0 = pair (c.b0), b1 = pair (c.b1), b2 = pair (c.b2), a1 = pair (c.a1), a2 = pair (c.a2);
        for (int i = 0; i < n; ++i)
        {
            b0 += db0; b1 += db1; b2 += db2; a1 += da1; a2 += da2;
            const Double2 x = pair (left[i], right[i]);
            const Double2 y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            left[i] = (float) first (y);
            right[i] = (float) second (y);
        }
        l = { flushDenormal (first (z1)), flushDenormal (first (z2)) };
        r = { flushDenormal (second (z1)), flushDenormal (second (z2)) };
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
