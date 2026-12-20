// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — encoder MP3 CBR (LAME).
#pragma once

#include "encode/Encoder.h"

typedef struct lame_global_struct lame_global_flags;

namespace brs {

class LameEncoder final : public Encoder {
public:
    ~LameEncoder() override;
    bool open(int sampleRate, int channels, int bitrateKbps) override;
    bool encode(const float *interleaved, int frames, std::vector<uint8_t> &out) override;
    void flush(std::vector<uint8_t> &out) override;
    void close() override;
    QString mimeType() const override { return QStringLiteral("audio/mpeg"); }
    QString formatName() const override { return QStringLiteral("MP3"); }

private:
    lame_global_flags *m_lame = nullptr;
    int m_channels = 2;
};

} // namespace brs
