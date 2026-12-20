// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — filtros biquad (fórmulas do "Audio EQ Cookbook", R. Bristow-Johnson)
// e o crossover Linkwitz-Riley de 4ª ordem. Sem alocação: seguros no callback.
#pragma once

#include <cmath>

namespace brs {

struct BiquadCoefs {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

    enum class Type { Peak, LowShelf, HighShelf, LowPass, HighPass, AllPass };
    // q para Peak/LowPass/HighPass/AllPass; para as prateleiras, a inclinação S (1 = máxima sem ressalto).
    static BiquadCoefs make(Type t, double rate, double freq, double q, double gainDb = 0.0)
    {
        freq = std::clamp(freq, 10.0, rate * 0.45);
        q = std::max(q, 0.05);
        const double A = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * M_PI * freq / rate;
        const double cw = std::cos(w0), sw = std::sin(w0);
        double alpha = sw / (2.0 * q);
        double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
        switch (t) {
        case Type::Peak:
            b0 = 1 + alpha * A;
            b1 = -2 * cw;
            b2 = 1 - alpha * A;
            a0 = 1 + alpha / A;
            a1 = -2 * cw;
            a2 = 1 - alpha / A;
            break;
        case Type::LowShelf:
        case Type::HighShelf: {
            alpha = sw / 2.0 * std::sqrt((A + 1 / A) * (1 / q - 1) + 2);
            const double sa = 2 * std::sqrt(A) * alpha;
            if (t == Type::LowShelf) {
                b0 = A * ((A + 1) - (A - 1) * cw + sa);
                b1 = 2 * A * ((A - 1) - (A + 1) * cw);
                b2 = A * ((A + 1) - (A - 1) * cw - sa);
                a0 = (A + 1) + (A - 1) * cw + sa;
                a1 = -2 * ((A - 1) + (A + 1) * cw);
                a2 = (A + 1) + (A - 1) * cw - sa;
            } else {
                b0 = A * ((A + 1) + (A - 1) * cw + sa);
                b1 = -2 * A * ((A - 1) + (A + 1) * cw);
                b2 = A * ((A + 1) + (A - 1) * cw - sa);
                a0 = (A + 1) - (A - 1) * cw + sa;
                a1 = 2 * ((A - 1) - (A + 1) * cw);
                a2 = (A + 1) - (A - 1) * cw - sa;
            }
            break;
        }
        case Type::LowPass:
            b0 = (1 - cw) / 2;
            b1 = 1 - cw;
            b2 = (1 - cw) / 2;
            a0 = 1 + alpha;
            a1 = -2 * cw;
            a2 = 1 - alpha;
            break;
        case Type::HighPass:
            b0 = (1 + cw) / 2;
            b1 = -(1 + cw);
            b2 = (1 + cw) / 2;
            a0 = 1 + alpha;
            a1 = -2 * cw;
            a2 = 1 - alpha;
            break;
        case Type::AllPass:
            b0 = 1 - alpha;
            b1 = -2 * cw;
            b2 = 1 + alpha;
            a0 = 1 + alpha;
            a1 = -2 * cw;
            a2 = 1 - alpha;
            break;
        }
        return BiquadCoefs{b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
    }
};

// Um biquad estéreo (forma direta transposta II, estado em double).
struct Biquad {
    BiquadCoefs c;
    double z1[2]{0, 0}, z2[2]{0, 0};

    void reset()
    {
        z1[0] = z1[1] = z2[0] = z2[1] = 0;
    }
    inline float run(float x, int ch)
    {
        const double y = c.b0 * x + z1[ch];
        z1[ch] = c.b1 * x - c.a1 * y + z2[ch];
        z2[ch] = c.b2 * x - c.a2 * y;
        return float(y);
    }
};

// Linkwitz-Riley de 4ª ordem: dois Butterworth de 2ª ordem (Q = 1/√2) em série.
// LP + HP somam um passa-tudo (magnitude plana).
struct LR4 {
    Biquad lp[2];
    Biquad hp[2];
    void setup(double rate, double freq)
    {
        const auto l = BiquadCoefs::make(BiquadCoefs::Type::LowPass, rate, freq, M_SQRT1_2);
        const auto h = BiquadCoefs::make(BiquadCoefs::Type::HighPass, rate, freq, M_SQRT1_2);
        for (auto &b : lp)
            b.c = l;
        for (auto &b : hp)
            b.c = h;
    }
    void reset()
    {
        for (auto &b : lp)
            b.reset();
        for (auto &b : hp)
            b.reset();
    }
    inline void split(float x, int ch, float &low, float &high)
    {
        low = lp[1].run(lp[0].run(x, ch), ch);
        high = hp[1].run(hp[0].run(x, ch), ch);
    }
};

// Passa-tudo de 2ª ordem com a mesma fase do LR4 na frequência (alinha bandas).
struct LR4AllPass {
    Biquad ap;
    void setup(double rate, double freq)
    {
        ap.c = BiquadCoefs::make(BiquadCoefs::Type::AllPass, rate, freq, M_SQRT1_2);
    }
    void reset() { ap.reset(); }
    inline float run(float x, int ch) { return ap.run(x, ch); }
};

} // namespace brs
