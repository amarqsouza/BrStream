// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "decode/FfmpegDecoder.h"

#include <QFile>

#include <algorithm>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

namespace brs {

namespace {
constexpr int kMaxBadPackets = 500; // pacotes corrompidos tolerados antes de desistir
}

FfmpegDecoder::FfmpegDecoder(QString path) : m_path(std::move(path)) {}

FfmpegDecoder::~FfmpegDecoder() { close(); }

std::unique_ptr<AudioDecoder> FfmpegDecoder::create(const QString &path)
{
    return std::make_unique<FfmpegDecoder>(path);
}

void FfmpegDecoder::setError(const char *what, int err)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(err, buf, sizeof buf);
    m_error = QStringLiteral("%1: %2 (%3)").arg(QString::fromLatin1(what), QString::fromUtf8(buf), m_path);
}

void FfmpegDecoder::close()
{
    if (m_swr)
        swr_free(&m_swr);
    if (m_ctx)
        avcodec_free_context(&m_ctx);
    if (m_fmt)
        avformat_close_input(&m_fmt);
    if (m_pkt)
        av_packet_free(&m_pkt);
    if (m_frame)
        av_frame_free(&m_frame);
}

bool FfmpegDecoder::open(int sampleRate)
{
    close();
    m_rate = sampleRate;
    av_log_set_level(AV_LOG_ERROR);
    const QByteArray file = QFile::encodeName(m_path);
    int err = avformat_open_input(&m_fmt, file.constData(), nullptr, nullptr);
    if (err < 0) {
        setError("open", err);
        return false;
    }
    err = avformat_find_stream_info(m_fmt, nullptr);
    if (err < 0) {
        setError("stream info", err);
        return false;
    }
    const AVCodec *codec = nullptr;
    m_stream = av_find_best_stream(m_fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (m_stream < 0 || !codec) {
        setError("no audio stream", m_stream < 0 ? m_stream : AVERROR_DECODER_NOT_FOUND);
        return false;
    }
    for (unsigned i = 0; i < m_fmt->nb_streams; ++i)
        if (int(i) != m_stream)
            m_fmt->streams[i]->discard = AVDISCARD_ALL; // capas, vídeo etc.

    AVStream *st = m_fmt->streams[m_stream];
    m_ctx = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(m_ctx, st->codecpar);
    m_ctx->pkt_timebase = st->time_base;
    err = avcodec_open2(m_ctx, codec, nullptr);
    if (err < 0) {
        setError("codec", err);
        return false;
    }
    if (m_fmt->duration > 0)
        m_durationMs = m_fmt->duration / (AV_TIME_BASE / 1000);
    else if (st->duration > 0)
        m_durationMs = int64_t(double(st->duration) * av_q2d(st->time_base) * 1000.0);

    m_pkt = av_packet_alloc();
    m_frame = av_frame_alloc();
    m_buf.clear();
    m_bufPos = 0;
    m_demuxEof = false;
    m_done = false;
    m_badPackets = 0;
    m_nextFrameSec = 0.0;
    return setupResampler();
}

bool FfmpegDecoder::setupResampler()
{
    if (m_swr)
        swr_free(&m_swr);
    AVChannelLayout outLayout = AV_CHANNEL_LAYOUT_STEREO;
    AVChannelLayout inLayout{};
    if (m_ctx->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC || m_ctx->ch_layout.nb_channels <= 0)
        av_channel_layout_default(&inLayout, std::max(1, m_ctx->ch_layout.nb_channels));
    else
        av_channel_layout_copy(&inLayout, &m_ctx->ch_layout);
    int err = swr_alloc_set_opts2(&m_swr, &outLayout, AV_SAMPLE_FMT_FLT, m_rate, &inLayout, m_ctx->sample_fmt,
                                  m_ctx->sample_rate, 0, nullptr);
    if (err >= 0 && inLayout.nb_channels == 1) {
        // Mono no nível cheio nos dois lados (o padrão do swresample é -3 dB).
        const double matrix[2] = {1.0, 1.0};
        err = swr_set_matrix(m_swr, matrix, 1);
    }
    av_channel_layout_uninit(&inLayout);
    if (err >= 0)
        err = swr_init(m_swr);
    if (err < 0) {
        setError("resampler", err);
        return false;
    }
    return true;
}

bool FfmpegDecoder::seekMs(int64_t ms)
{
    if (!m_fmt)
        return false;
    const int64_t ts = ms * (AV_TIME_BASE / 1000);
    int err = av_seek_frame(m_fmt, -1, ts, AVSEEK_FLAG_BACKWARD);
    if (err < 0) {
        // Alguns formatos não posicionam: decodifica do início e descarta.
        err = av_seek_frame(m_fmt, -1, 0, AVSEEK_FLAG_BACKWARD);
        if (err < 0) {
            setError("seek", err);
            return false;
        }
    }
    avcodec_flush_buffers(m_ctx);
    if (!setupResampler())
        return false;
    m_buf.clear();
    m_bufPos = 0;
    m_demuxEof = false;
    m_done = false;
    m_seekTargetSec = double(ms) / 1000.0;
    m_nextFrameSec = -1.0;
    return true;
}

int FfmpegDecoder::decode(float *out, int maxFrames)
{
    int produced = 0;
    while (produced < maxFrames) {
        const size_t avail = (m_buf.size() - m_bufPos) / 2;
        if (avail > 0) {
            const size_t n = std::min<size_t>(avail, size_t(maxFrames - produced));
            std::memcpy(out + size_t(produced) * 2, m_buf.data() + m_bufPos, n * 2 * sizeof(float));
            m_bufPos += n * 2;
            produced += int(n);
            continue;
        }
        if (m_done || !refill())
            break;
    }
    if (produced == 0 && !m_error.isEmpty() && !m_done)
        return -1;
    return produced;
}

// Decodifica até ter quadros convertidos em m_buf. false = fim ou erro.
bool FfmpegDecoder::refill()
{
    m_buf.clear();
    m_bufPos = 0;
    const AVRational tb = m_fmt->streams[m_stream]->time_base;
    for (;;) {
        int ret = avcodec_receive_frame(m_ctx, m_frame);
        if (ret == 0) {
            double frameSec = m_nextFrameSec;
            if (m_frame->best_effort_timestamp != AV_NOPTS_VALUE)
                frameSec = double(m_frame->best_effort_timestamp) * av_q2d(tb);
            const int outMax = swr_get_out_samples(m_swr, m_frame->nb_samples);
            m_buf.resize(size_t(std::max(outMax, 0)) * 2);
            uint8_t *dst = reinterpret_cast<uint8_t *>(m_buf.data());
            const int got = swr_convert(m_swr, &dst, outMax, const_cast<const uint8_t **>(m_frame->extended_data),
                                        m_frame->nb_samples);
            const double frameLen = double(m_frame->nb_samples) / double(std::max(1, m_frame->sample_rate));
            m_nextFrameSec = (frameSec >= 0 ? frameSec : 0.0) + frameLen;
            av_frame_unref(m_frame);
            if (got < 0) {
                setError("convert", got);
                return false;
            }
            m_buf.resize(size_t(got) * 2);
            // Depois de um seek: descarta até o ponto exato.
            if (m_seekTargetSec >= 0.0 && frameSec >= 0.0) {
                const double skipSec = m_seekTargetSec - frameSec;
                if (skipSec > 0.0) {
                    const size_t skip = std::min(m_buf.size() / 2, size_t(skipSec * m_rate));
                    m_bufPos = skip * 2;
                }
                if (m_seekTargetSec <= frameSec + frameLen)
                    m_seekTargetSec = -1.0;
            }
            if (m_bufPos < m_buf.size())
                return true;
            m_buf.clear();
            m_bufPos = 0;
            continue;
        }
        if (ret == AVERROR(EAGAIN)) {
            if (m_demuxEof)
                return false;
            ret = av_read_frame(m_fmt, m_pkt);
            if (ret < 0) {
                // Fim do arquivo (ou erro de leitura): esvazia o decodificador.
                m_demuxEof = true;
                avcodec_send_packet(m_ctx, nullptr);
                continue;
            }
            if (m_pkt->stream_index != m_stream) {
                av_packet_unref(m_pkt);
                continue;
            }
            ret = avcodec_send_packet(m_ctx, m_pkt);
            av_packet_unref(m_pkt);
            if (ret < 0 && ret != AVERROR(EAGAIN)) {
                if (++m_badPackets > kMaxBadPackets) {
                    setError("decode", ret);
                    return false;
                }
            }
            continue;
        }
        if (ret == AVERROR_EOF) {
            // Resto que ficou no reamostrador.
            const int outMax = swr_get_out_samples(m_swr, 0);
            if (outMax > 0) {
                m_buf.resize(size_t(outMax) * 2);
                uint8_t *dst = reinterpret_cast<uint8_t *>(m_buf.data());
                const int got = swr_convert(m_swr, &dst, outMax, nullptr, 0);
                m_buf.resize(size_t(std::max(got, 0)) * 2);
            }
            m_done = true;
            return !m_buf.empty();
        }
        // Erro de decodificação num quadro: tolera alguns (arquivo parcialmente corrompido).
        if (ret == AVERROR_INVALIDDATA && ++m_badPackets <= kMaxBadPackets)
            continue;
        setError("decode", ret);
        return false;
    }
}

} // namespace brs
