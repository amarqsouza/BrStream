// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "decode/AudioDecoder.h"

#include <algorithm>
#include <cmath>

namespace brs {

ToneDecoder::ToneDecoder(double frequencyHz, int64_t durationMs, float amplitude,
                         int64_t silenceHeadMs, int64_t silenceTailMs)
    : m_freq(frequencyHz), m_durationMs(durationMs), m_amp(amplitude),
      m_headMs(silenceHeadMs), m_tailMs(silenceTailMs)
{
}

bool ToneDecoder::open(int sampleRate)
{
    m_rate = sampleRate;
    m_pos = 0;
    m_total = m_durationMs < 0 ? -1 : m_durationMs * sampleRate / 1000;
    return true;
}

bool ToneDecoder::seekMs(int64_t ms)
{
    m_pos = std::max<int64_t>(0, ms) * m_rate / 1000;
    return true;
}

int ToneDecoder::decode(float *out, int maxFrames)
{
    int n = maxFrames;
    if (m_total >= 0)
        n = int(std::min<int64_t>(n, m_total - m_pos));
    if (n <= 0)
        return 0;
    const int64_t head = m_headMs * m_rate / 1000;
    const int64_t tailStart = m_total >= 0 ? m_total - m_tailMs * m_rate / 1000 : INT64_MAX;
    const double w = 2.0 * M_PI * m_freq / double(m_rate);
    const double ramp = m_rate / 100.0; // 10 ms nas bordas do tom, como numa gravação real
    for (int i = 0; i < n; ++i) {
        const int64_t p = m_pos + i;
        float s = 0.0f;
        if (p >= head && p < tailStart) {
            const double edge = std::min(double(p - head + 1), double(tailStart - p)) / ramp;
            const double env = edge >= 1.0 ? 1.0 : 0.5 - 0.5 * std::cos(M_PI * edge);
            s = m_amp * float(env * std::sin(w * double(p - head)));
        }
        out[2 * i] = s;
        out[2 * i + 1] = s;
    }
    m_pos += n;
    return n;
}

} // namespace brs
