// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — utilidades dos testes.
#pragma once

#include <QString>

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "decode/AudioDecoder.h"
#include "encode/WavWriter.h"

namespace brs::test {

// Decodificador de valor constante (DC): permite conferir ganhos e pontos de
// transição amostra por amostra.
class ConstDecoder final : public AudioDecoder {
public:
    ConstDecoder(float value, int64_t durationMs) : m_value(value), m_durationMs(durationMs) {}
    bool open(int sampleRate) override
    {
        m_rate = sampleRate;
        m_total = m_durationMs * sampleRate / 1000;
        return true;
    }
    bool seekMs(int64_t ms) override
    {
        m_pos = ms * m_rate / 1000;
        return true;
    }
    int decode(float *out, int maxFrames) override
    {
        const int n = int(std::min<int64_t>(maxFrames, m_total - m_pos));
        if (n <= 0)
            return 0;
        for (int i = 0; i < n * 2; ++i)
            out[i] = m_value;
        m_pos += n;
        return n;
    }
    int64_t durationMs() const override { return m_durationMs; }
    QString errorString() const override { return {}; }

private:
    float m_value;
    int64_t m_durationMs;
    int m_rate = 48000;
    int64_t m_pos = 0;
    int64_t m_total = 0;
};

// Decodificador que falha ao abrir (arquivo sumido/corrompido).
class FailingDecoder final : public AudioDecoder {
public:
    bool open(int) override { return false; }
    bool seekMs(int64_t) override { return false; }
    int decode(float *, int) override { return -1; }
    int64_t durationMs() const override { return -1; }
    QString errorString() const override { return QStringLiteral("arquivo corrompido"); }
};

inline DecoderFactory constTrack(float value, int64_t ms)
{
    return [=] { return std::make_unique<ConstDecoder>(value, ms); };
}

inline DecoderFactory toneTrack(double hz, int64_t ms, float amp = 0.5f, int64_t headMs = 0, int64_t tailMs = 0)
{
    return [=] { return std::make_unique<ToneDecoder>(hz, ms, amp, headMs, tailMs); };
}

inline DecoderFactory failingTrack()
{
    return [] { return std::make_unique<FailingDecoder>(); };
}

// Grava um WAV de teste (tom com silêncio nas pontas), 16 bits estéreo.
inline bool writeToneWav(const QString &path, double hz, int64_t ms, float amp = 0.5f, int64_t headMs = 0,
                         int64_t tailMs = 0, int rate = 44100)
{
    ToneDecoder tone(hz, ms, amp, headMs, tailMs);
    tone.open(rate);
    WavWriter w;
    if (!w.open(path, rate, 2, WavWriter::Format::Int16))
        return false;
    std::vector<float> buf(4096 * 2);
    int n;
    while ((n = tone.decode(buf.data(), 4096)) > 0)
        w.write(buf.data(), n);
    return w.close();
}

inline float dbOf(float gain) { return gain <= 0.0f ? -150.0f : 20.0f * std::log10(gain); }

} // namespace brs::test
