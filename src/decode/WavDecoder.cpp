// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "decode/WavDecoder.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace brs {

namespace {
uint32_t le32(const char *p)
{
    return uint32_t(uint8_t(p[0])) | uint32_t(uint8_t(p[1])) << 8 | uint32_t(uint8_t(p[2])) << 16
           | uint32_t(uint8_t(p[3])) << 24;
}
uint16_t le16(const char *p) { return uint16_t(uint8_t(p[0]) | uint8_t(p[1]) << 8); }
} // namespace

WavDecoder::WavDecoder(QString path) : m_path(std::move(path)) {}

bool WavDecoder::open(int sampleRate)
{
    m_outRate = sampleRate;
    m_file.setFileName(m_path);
    if (!m_file.open(QIODevice::ReadOnly)) {
        m_error = m_file.errorString();
        return false;
    }
    char hdr[12];
    if (m_file.read(hdr, 12) != 12 || std::memcmp(hdr, "RIFF", 4) != 0 || std::memcmp(hdr + 8, "WAVE", 4) != 0) {
        m_error = QStringLiteral("not a WAV file");
        return false;
    }
    int fmtTag = 0;
    for (;;) {
        char ch[8];
        if (m_file.read(ch, 8) != 8) {
            m_error = QStringLiteral("no data chunk");
            return false;
        }
        const uint32_t len = le32(ch + 4);
        if (std::memcmp(ch, "fmt ", 4) == 0) {
            QByteArray f = m_file.read(len + (len & 1));
            if (f.size() < 16) {
                m_error = QStringLiteral("bad fmt chunk");
                return false;
            }
            fmtTag = le16(f.constData());
            m_channels = le16(f.constData() + 2);
            m_rate = int(le32(f.constData() + 4));
            m_bits = le16(f.constData() + 14);
            if (fmtTag == 0xFFFE && f.size() >= 26)
                fmtTag = le16(f.constData() + 24); // WAVE_FORMAT_EXTENSIBLE
        } else if (std::memcmp(ch, "data", 4) == 0) {
            m_dataOffset = m_file.pos();
            const qint64 avail = m_file.size() - m_dataOffset;
            const qint64 bytes = std::min<qint64>(len, avail);
            m_float = fmtTag == 3;
            if (m_channels <= 0 || m_rate <= 0 || !((fmtTag == 1 && (m_bits == 16 || m_bits == 24 || m_bits == 32))
                                                    || (fmtTag == 3 && m_bits == 32))) {
                m_error = QStringLiteral("unsupported WAV format");
                return false;
            }
            m_frames = bytes / (m_channels * (m_bits / 8));
            m_srcPos = 0.0;
            return true;
        } else {
            m_file.seek(m_file.pos() + len + (len & 1));
        }
    }
}

int64_t WavDecoder::durationMs() const { return m_rate > 0 ? m_frames * 1000 / m_rate : -1; }

bool WavDecoder::seekMs(int64_t ms)
{
    m_srcPos = double(std::max<int64_t>(0, ms)) * m_rate / 1000.0;
    return true;
}

bool WavDecoder::readSourceFrames(int64_t first, int count, std::vector<float> &dst)
{
    dst.assign(size_t(count) * 2, 0.0f);
    if (first >= m_frames || count <= 0)
        return true;
    const int n = int(std::min<int64_t>(count, m_frames - first));
    const int bps = m_bits / 8;
    const int frameBytes = bps * m_channels;
    if (!m_file.seek(m_dataOffset + first * frameBytes))
        return false;
    const QByteArray raw = m_file.read(qint64(n) * frameBytes);
    const int got = int(raw.size() / frameBytes);
    const char *p = raw.constData();
    auto sample = [&](const char *s) -> float {
        if (m_float) {
            float v;
            std::memcpy(&v, s, 4);
            return v;
        }
        switch (m_bits) {
        case 16: return float(int16_t(le16(s))) / 32768.0f;
        case 24: {
            int32_t v = int32_t(uint32_t(uint8_t(s[0])) << 8 | uint32_t(uint8_t(s[1])) << 16 | uint32_t(uint8_t(s[2])) << 24);
            return float(v) / 2147483648.0f;
        }
        case 32: return float(int32_t(le32(s))) / 2147483648.0f;
        }
        return 0.0f;
    };
    for (int i = 0; i < got; ++i) {
        const char *f = p + size_t(i) * frameBytes;
        const float l = sample(f);
        const float r = m_channels > 1 ? sample(f + bps) : l;
        dst[size_t(i) * 2] = l;
        dst[size_t(i) * 2 + 1] = r;
    }
    return true;
}

int WavDecoder::decode(float *out, int maxFrames)
{
    if (!m_file.isOpen())
        return -1;
    const double step = double(m_rate) / double(m_outRate);
    const double endPos = double(m_frames);
    if (m_srcPos >= endPos)
        return 0;
    const int n = int(std::min<double>(maxFrames, std::floor((endPos - m_srcPos) / step)));
    if (n <= 0) {
        m_srcPos = endPos;
        return 0;
    }
    const int64_t first = int64_t(std::floor(m_srcPos));
    const int span = int(std::ceil(m_srcPos + step * n - double(first))) + 2;
    if (!readSourceFrames(first, span, m_tmp)) {
        m_error = m_file.errorString();
        return -1;
    }
    for (int i = 0; i < n; ++i) {
        const double pos = m_srcPos + step * i - double(first);
        const int k = int(pos);
        const float frac = float(pos - k);
        for (int c = 0; c < 2; ++c) {
            const float a = m_tmp[size_t(k) * 2 + c];
            const float b = m_tmp[size_t(k + 1) * 2 + c];
            out[i * 2 + c] = a + (b - a) * frac;
        }
    }
    m_srcPos += step * n;
    return n;
}

} // namespace brs
