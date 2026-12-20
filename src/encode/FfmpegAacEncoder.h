// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — AAC-LC pelo encoder nativo do FFmpeg, em ADTS (seção 12.1).
#pragma once

#include <vector>

#include "encode/Encoder.h"

struct AVCodecContext;
struct AVFrame;
struct AVPacket;

namespace brs {

class FfmpegAacEncoder final : public Encoder {
public:
    ~FfmpegAacEncoder() override;
    bool open(int sampleRate, int channels, int bitrateKbps) override;
    bool encode(const float *interleaved, int frames, std::vector<uint8_t> &out) override;
    void flush(std::vector<uint8_t> &out) override;
    void close() override;
    QString mimeType() const override { return QStringLiteral("audio/aac"); }
    QString formatName() const override { return QStringLiteral("AAC-LC"); }

private:
    bool drain(std::vector<uint8_t> &out);
    AVCodecContext *m_ctx = nullptr;
    AVFrame *m_frame = nullptr;
    AVPacket *m_pkt = nullptr;
    int m_channels = 2;
    int m_rate = 48000;
    std::vector<float> m_fifo; // intercalado, até completar um quadro AAC
    int64_t m_pts = 0;
};

} // namespace brs
