// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "encode/WavWriter.h"

#include <QFile>

#include <algorithm>
#include <cstring>

namespace brs {

namespace {
void put16(uint8_t *p, uint16_t v)
{
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
}
void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        p[i] = uint8_t(v >> (8 * i));
}
uint32_t get32(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint16_t get16(const uint8_t *p) { return uint16_t(p[0] | p[1] << 8); }
} // namespace

WavWriter::~WavWriter() { close(); }

bool WavWriter::open(const QString &path, int sampleRate, int channels, Format fmt)
{
    close();
    m_file = std::fopen(QFile::encodeName(path).constData(), "wb");
    if (!m_file)
        return false;
    m_rate = sampleRate;
    m_channels = channels;
    m_fmt = fmt;
    m_frames = 0;
    return writeHeader();
}

bool WavWriter::writeHeader()
{
    const int bytesPerSample = m_fmt == Format::Float32 ? 4 : 2;
    const uint64_t dataBytes64 = m_frames * uint64_t(m_channels) * uint64_t(bytesPerSample);
    const uint32_t dataBytes = uint32_t(std::min<uint64_t>(dataBytes64, 0xFFFFFFFFu - 64));
    uint8_t h[44];
    std::memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + dataBytes);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, m_fmt == Format::Float32 ? 3 : 1);
    put16(h + 22, uint16_t(m_channels));
    put32(h + 24, uint32_t(m_rate));
    put32(h + 28, uint32_t(m_rate * m_channels * bytesPerSample));
    put16(h + 32, uint16_t(m_channels * bytesPerSample));
    put16(h + 34, uint16_t(bytesPerSample * 8));
    std::memcpy(h + 36, "data", 4);
    put32(h + 40, dataBytes);
    std::fseek(m_file, 0, SEEK_SET);
    const bool ok = std::fwrite(h, 1, sizeof h, m_file) == sizeof h;
    std::fseek(m_file, 0, SEEK_END);
    return ok;
}

bool WavWriter::write(const float *in, int frames)
{
    if (!m_file || frames <= 0)
        return m_file != nullptr;
    const size_t n = size_t(frames) * size_t(m_channels);
    bool ok;
    if (m_fmt == Format::Float32) {
        ok = std::fwrite(in, sizeof(float), n, m_file) == n;
    } else {
        m_tmp.resize(n);
        for (size_t i = 0; i < n; ++i)
            m_tmp[i] = int16_t(std::clamp(in[i], -1.0f, 1.0f) * 32767.0f);
        ok = std::fwrite(m_tmp.data(), sizeof(int16_t), n, m_file) == n;
    }
    m_frames += uint64_t(frames);
    return ok;
}

bool WavWriter::close()
{
    if (!m_file)
        return true;
    const bool ok = writeHeader();
    std::fclose(m_file);
    m_file = nullptr;
    return ok;
}

bool WavWriter::read(const QString &path, std::vector<float> &out, int &sampleRate, int &channels)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray all = f.readAll();
    const auto *d = reinterpret_cast<const uint8_t *>(all.constData());
    const size_t size = size_t(all.size());
    if (size < 12 || std::memcmp(d, "RIFF", 4) != 0 || std::memcmp(d + 8, "WAVE", 4) != 0)
        return false;
    size_t pos = 12;
    int fmtTag = 0, bits = 0;
    while (pos + 8 <= size) {
        const uint32_t len = get32(d + pos + 4);
        const uint8_t *body = d + pos + 8;
        if (std::memcmp(d + pos, "fmt ", 4) == 0 && pos + 8 + 16 <= size) {
            fmtTag = get16(body);
            channels = get16(body + 2);
            sampleRate = int(get32(body + 4));
            bits = get16(body + 14);
        } else if (std::memcmp(d + pos, "data", 4) == 0) {
            const size_t avail = std::min<size_t>(len, size - pos - 8);
            if (fmtTag == 3 && bits == 32) {
                out.resize(avail / 4);
                std::memcpy(out.data(), body, out.size() * 4);
            } else if (fmtTag == 1 && bits == 16) {
                out.resize(avail / 2);
                for (size_t i = 0; i < out.size(); ++i)
                    out[i] = float(int16_t(get16(body + i * 2))) / 32768.0f;
            } else {
                return false;
            }
            return true;
        }
        pos += 8 + len + (len & 1);
    }
    return false;
}

} // namespace brs
