// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp/SilenceDetector.h"

#include <algorithm>
#include <cmath>

#include "dsp/Curves.h"

namespace brs {

SilenceDetector::SilenceDetector(int sampleRate, float thresholdDb)
    : m_rate(sampleRate), m_threshold(dbToGain(thresholdDb)), m_blockFrames(std::max(1, sampleRate / 100))
{
}

void SilenceDetector::process(const float *in, int frames)
{
    for (int i = 0; i < frames; ++i) {
        const float l = in[i * 2];
        const float r = in[i * 2 + 1];
        const float a = std::max(std::fabs(l), std::fabs(r));
        m_blockPeak = std::max(m_blockPeak, a);
        m_blockSq += 0.5 * (double(l) * l + double(r) * r);
        ++m_inBlock;
        ++m_total;
        if (m_inBlock == m_blockFrames)
            closeBlock();
    }
}

void SilenceDetector::finish()
{
    if (m_inBlock > 0)
        closeBlock();
}

void SilenceDetector::closeBlock()
{
    const int64_t end = m_blockStart + m_inBlock;
    if (m_blockPeak > m_threshold) {
        if (m_first < 0)
            m_first = m_blockStart;
        m_last = end;
    }
    m_peak = std::max(m_peak, m_blockPeak);
    m_blockRms.push_back(float(std::sqrt(m_blockSq / std::max(1, m_inBlock))));
    m_blockStart = end;
    m_inBlock = 0;
    m_blockPeak = 0.0f;
    m_blockSq = 0.0;
}

float SilenceDetector::tailRms(double seconds) const
{
    if (m_last <= 0 || m_blockRms.empty())
        return 0.0f;
    const int64_t endBlock = std::min<int64_t>(int64_t(m_blockRms.size()), (m_last + m_blockFrames - 1) / m_blockFrames);
    const int64_t count = std::max<int64_t>(1, int64_t(seconds * m_rate / m_blockFrames));
    const int64_t startBlock = std::max<int64_t>(0, endBlock - count);
    double sq = 0.0;
    for (int64_t b = startBlock; b < endBlock; ++b)
        sq += double(m_blockRms[size_t(b)]) * m_blockRms[size_t(b)];
    const int64_t n = endBlock - startBlock;
    return n > 0 ? float(std::sqrt(sq / double(n))) : 0.0f;
}

} // namespace brs
