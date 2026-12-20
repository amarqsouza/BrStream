// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp/LoudnessAnalyzer.h"

#include <cmath>

namespace brs {

LoudnessAnalyzer::LoudnessAnalyzer(int rate) : m_subFrames(rate / 10)
{
    // Coeficientes do filtro K para qualquer taxa (mesma derivação do libebur128).
    double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
    double K = std::tan(M_PI * f0 / rate);
    const double Vh = std::pow(10.0, G / 20.0);
    const double Vb = std::pow(Vh, 0.4996667741545416);
    double a0 = 1.0 + K / Q + K * K;
    m_shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
    m_shelf.b1 = 2.0 * (K * K - Vh) / a0;
    m_shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
    m_shelf.a1 = 2.0 * (K * K - 1.0) / a0;
    m_shelf.a2 = (1.0 - K / Q + K * K) / a0;
    f0 = 38.13547087602444;
    Q = 0.5003270373238773;
    K = std::tan(M_PI * f0 / rate);
    a0 = 1.0 + K / Q + K * K;
    m_hp.b0 = 1.0;
    m_hp.b1 = -2.0;
    m_hp.b2 = 1.0;
    m_hp.a1 = 2.0 * (K * K - 1.0) / a0;
    m_hp.a2 = (1.0 - K / Q + K * K) / a0;
}

void LoudnessAnalyzer::process(const float *in, int frames)
{
    for (int i = 0; i < frames; ++i) {
        for (int c = 0; c < 2; ++c) {
            const double y = m_hp.run(m_shelf.run(double(in[i * 2 + c]), c), c);
            m_subSum += y * y;
        }
        if (++m_inSub == m_subFrames) {
            m_subBlocks.push_back(m_subSum / m_subFrames);
            m_subSum = 0.0;
            m_inSub = 0;
        }
    }
}

double LoudnessAnalyzer::integratedLufs() const
{
    if (m_subBlocks.size() < 4)
        return -150.0;
    std::vector<double> blocks;
    blocks.reserve(m_subBlocks.size());
    for (size_t i = 3; i < m_subBlocks.size(); ++i)
        blocks.push_back((m_subBlocks[i - 3] + m_subBlocks[i - 2] + m_subBlocks[i - 1] + m_subBlocks[i]) / 4.0);
    auto lufs = [](double e) { return e > 0.0 ? -0.691 + 10.0 * std::log10(e) : -150.0; };
    double sum = 0.0;
    int n = 0;
    for (double e : blocks)
        if (lufs(e) > -70.0) {
            sum += e;
            ++n;
        }
    if (n == 0)
        return -150.0;
    const double relGate = lufs(sum / n) - 10.0;
    sum = 0.0;
    n = 0;
    for (double e : blocks)
        if (lufs(e) > -70.0 && lufs(e) > relGate) {
            sum += e;
            ++n;
        }
    return n ? lufs(sum / n) : -150.0;
}

} // namespace brs
