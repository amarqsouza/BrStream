// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "encode/FfmpegAacEncoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
}

#include "encode/Adts.h"

namespace brs {

FfmpegAacEncoder::~FfmpegAacEncoder() { close(); }

bool FfmpegAacEncoder::open(int sampleRate, int channels, int bitrateKbps)
{
    close();
    const AVCodec *codec = avcodec_find_encoder_by_name("aac");
    if (!codec) {
        m_error = QStringLiteral("FFmpeg sem o encoder AAC");
        return false;
    }
    m_ctx = avcodec_alloc_context3(codec);
    m_ctx->sample_fmt = AV_SAMPLE_FMT_FLTP;
    m_ctx->sample_rate = sampleRate;
    av_channel_layout_default(&m_ctx->ch_layout, channels);
    m_ctx->bit_rate = int64_t(bitrateKbps) * 1000;
    m_ctx->profile = AV_PROFILE_AAC_LOW;
    const int err = avcodec_open2(m_ctx, codec, nullptr);
    if (err < 0) {
        char buf[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(err, buf, sizeof buf);
        m_error = QStringLiteral("AAC: %1").arg(QString::fromUtf8(buf));
        close();
        return false;
    }
    m_channels = channels;
    m_rate = sampleRate;
    m_frame = av_frame_alloc();
    m_frame->format = AV_SAMPLE_FMT_FLTP;
    m_frame->nb_samples = m_ctx->frame_size;
    av_channel_layout_copy(&m_frame->ch_layout, &m_ctx->ch_layout);
    m_frame->sample_rate = sampleRate;
    av_frame_get_buffer(m_frame, 0);
    m_pkt = av_packet_alloc();
    m_fifo.clear();
    m_pts = 0;
    return true;
}

bool FfmpegAacEncoder::drain(std::vector<uint8_t> &out)
{
    for (;;) {
        const int r = avcodec_receive_packet(m_ctx, m_pkt);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF)
            return true;
        if (r < 0) {
            m_error = QStringLiteral("AAC: erro ao codificar");
            return false;
        }
        adts::append(out, m_pkt->data, m_pkt->size, m_rate, m_channels);
        av_packet_unref(m_pkt);
    }
}

bool FfmpegAacEncoder::encode(const float *in, int frames, std::vector<uint8_t> &out)
{
    if (!m_ctx)
        return false;
    m_fifo.insert(m_fifo.end(), in, in + size_t(frames) * size_t(m_channels));
    const int fs = m_ctx->frame_size;
    size_t used = 0;
    while (m_fifo.size() - used >= size_t(fs) * size_t(m_channels)) {
        if (av_frame_make_writable(m_frame) < 0)
            return false;
        for (int c = 0; c < m_channels; ++c) {
            float *dst = reinterpret_cast<float *>(m_frame->data[c]);
            for (int i = 0; i < fs; ++i)
                dst[i] = m_fifo[used + size_t(i) * size_t(m_channels) + size_t(c)];
        }
        m_frame->pts = m_pts;
        m_pts += fs;
        used += size_t(fs) * size_t(m_channels);
        if (avcodec_send_frame(m_ctx, m_frame) < 0) {
            m_error = QStringLiteral("AAC: erro ao enviar quadro");
            return false;
        }
        if (!drain(out))
            return false;
    }
    m_fifo.erase(m_fifo.begin(), m_fifo.begin() + ptrdiff_t(used));
    return true;
}

void FfmpegAacEncoder::flush(std::vector<uint8_t> &out)
{
    if (!m_ctx)
        return;
    avcodec_send_frame(m_ctx, nullptr);
    drain(out);
}

void FfmpegAacEncoder::close()
{
    if (m_pkt)
        av_packet_free(&m_pkt);
    if (m_frame)
        av_frame_free(&m_frame);
    if (m_ctx)
        avcodec_free_context(&m_ctx);
}

} // namespace brs
