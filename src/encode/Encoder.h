// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — interface de encoder: PCM float estéreo intercalado → bytes.
#pragma once

#include <QString>

#include <cstdint>
#include <vector>

namespace brs {

class Encoder {
public:
    virtual ~Encoder() = default;
    virtual bool open(int sampleRate, int channels, int bitrateKbps) = 0;
    // Codifica e acrescenta os bytes em `out`. Devolve false em erro.
    virtual bool encode(const float *interleaved, int frames, std::vector<uint8_t> &out) = 0;
    // Esvazia o que estiver retido no encoder.
    virtual void flush(std::vector<uint8_t> &out) = 0;
    virtual void close() = 0;
    virtual QString mimeType() const = 0;
    virtual QString formatName() const = 0;
    virtual QString errorString() const { return m_error; }

protected:
    QString m_error;
};

// Encoder sem compressão (PCM s16le) para testes do envio.
class PcmEncoder final : public Encoder {
public:
    bool open(int, int channels, int) override
    {
        m_channels = channels;
        return true;
    }
    bool encode(const float *in, int frames, std::vector<uint8_t> &out) override
    {
        const size_t n = size_t(frames) * size_t(m_channels);
        const size_t base = out.size();
        out.resize(base + n * 2);
        for (size_t i = 0; i < n; ++i) {
            float v = in[i];
            v = v > 1.0f ? 1.0f : (v < -1.0f ? -1.0f : v);
            const int16_t s = int16_t(v * 32767.0f);
            out[base + i * 2] = uint8_t(s & 0xff);
            out[base + i * 2 + 1] = uint8_t((s >> 8) & 0xff);
        }
        return true;
    }
    void flush(std::vector<uint8_t> &) override {}
    void close() override {}
    QString mimeType() const override { return QStringLiteral("audio/L16"); }
    QString formatName() const override { return QStringLiteral("PCM"); }

private:
    int m_channels = 2;
};

} // namespace brs
