// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — cabeçalho ADTS (AAC em fluxo, sem contêiner).
#pragma once

#include <cstdint>
#include <vector>

namespace brs::adts {

inline int freqIndex(int rate)
{
    static const int rates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
    for (int i = 0; i < 13; ++i)
        if (rates[i] == rate)
            return i;
    return 3;
}

// objectType: 2 = AAC LC. Acrescenta cabeçalho (7 bytes) + payload em `out`.
inline void append(std::vector<uint8_t> &out, const uint8_t *payload, int size, int rate, int channels, int objectType = 2)
{
    const int len = size + 7;
    const int fi = freqIndex(rate);
    const uint8_t h[7] = {0xFF,
                          0xF1, // MPEG-4, camada 0, sem CRC
                          uint8_t(((objectType - 1) << 6) | (fi << 2) | (channels >> 2)),
                          uint8_t(((channels & 3) << 6) | (len >> 11)),
                          uint8_t((len >> 3) & 0xFF),
                          uint8_t(((len & 7) << 5) | 0x1F),
                          0xFC};
    out.insert(out.end(), h, h + 7);
    out.insert(out.end(), payload, payload + size);
}

} // namespace brs::adts
