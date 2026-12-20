// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — loudness integrado EBU R128 / ITU-R BS.1770-4 (filtro K, blocos
// de 400 ms com 75% de sobreposição, gates absoluto -70 LUFS e relativo -10 LU).
#pragma once

#include <vector>

namespace brs {

class LoudnessAnalyzer {
public:
    explicit LoudnessAnalyzer(int sampleRate);
    void process(const float *interleaved, int frames);
    // Loudness integrado em LUFS (-70 ou menos = silêncio).
    double integratedLufs() const;

private:
    struct Biquad {
        double b0, b1, b2, a1, a2;
        double z1[2]{0, 0}, z2[2]{0, 0};
        double run(double x, int c)
        {
            const double y = b0 * x + z1[c];
            z1[c] = b1 * x - a1 * y + z2[c];
            z2[c] = b2 * x - a2 * y;
            return y;
        }
    };
    Biquad m_shelf{};
    Biquad m_hp{};
    int m_subFrames;
    int m_inSub = 0;
    double m_subSum = 0.0;
    std::vector<double> m_subBlocks; // energia média por sub-bloco de 100 ms
};

} // namespace brs
