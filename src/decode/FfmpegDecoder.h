// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — decodificador FFmpeg (libavformat/libavcodec/libswresample).
#pragma once

#include <QString>

#include <memory>
#include <vector>

#include "decode/AudioDecoder.h"

struct AVFormatContext;
struct AVCodecContext;
struct SwrContext;
struct AVPacket;
struct AVFrame;

namespace brs {

class FfmpegDecoder final : public AudioDecoder {
public:
    explicit FfmpegDecoder(QString path);
    ~FfmpegDecoder() override;

    bool open(int sampleRate) override;
    bool seekMs(int64_t ms) override;
    int decode(float *out, int maxFrames) override;
    int64_t durationMs() const override { return m_durationMs; }
    QString errorString() const override { return m_error; }

    // Fábrica para o QueueManager.
    static std::unique_ptr<AudioDecoder> create(const QString &path);

private:
    bool refill();
    bool setupResampler();
    void close();
    void setError(const char *what, int err);

    QString m_path;
    QString m_error;
    AVFormatContext *m_fmt = nullptr;
    AVCodecContext *m_ctx = nullptr;
    SwrContext *m_swr = nullptr;
    AVPacket *m_pkt = nullptr;
    AVFrame *m_frame = nullptr;
    int m_stream = -1;
    int m_rate = 48000;
    int64_t m_durationMs = -1;
    std::vector<float> m_buf; // quadros convertidos ainda não entregues
    size_t m_bufPos = 0;      // em floats
    bool m_demuxEof = false;
    bool m_done = false;
    int m_badPackets = 0;
    double m_seekTargetSec = -1.0;
    double m_nextFrameSec = 0.0;
};

} // namespace brs
