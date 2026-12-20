// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "decode/TrackStream.h"

#include <chrono>
#include <vector>

namespace brs {

namespace {
std::atomic<int> g_pollMicros{10000};
constexpr int kChunkFrames = 4096;
} // namespace

void TrackStream::setPollIntervalMicros(int us) { g_pollMicros.store(std::max(50, us)); }

TrackStream::TrackStream(std::unique_ptr<AudioDecoder> decoder, int sampleRate, double bufferSeconds)
    : m_decoder(std::move(decoder)), m_sampleRate(sampleRate),
      m_ring(size_t(bufferSeconds * sampleRate) * 2)
{
}

TrackStream::~TrackStream() { stop(); }

void TrackStream::start(int64_t startMs, int64_t endMs)
{
    if (m_thread.joinable())
        return;
    m_status.store(Status::Opening);
    m_thread = std::thread([this, startMs, endMs] { run(startMs, endMs); });
}

void TrackStream::stop()
{
    m_stop.store(true);
    if (m_thread.joinable())
        m_thread.join();
}

bool TrackStream::prebuffered(double seconds) const noexcept
{
    if (decodeDone())
        return true;
    return double(bufferedFrames()) >= seconds * m_sampleRate;
}

bool TrackStream::waitPrebuffer(double seconds, int timeoutMs) const
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!prebuffered(seconds)) {
        if (failed() || std::chrono::steady_clock::now() > deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return !failed();
}

QString TrackStream::errorString() const
{
    std::lock_guard lock(m_errorMutex);
    return m_error;
}

void TrackStream::fail(const QString &msg)
{
    {
        std::lock_guard lock(m_errorMutex);
        m_error = msg;
    }
    m_status.store(Status::Failed, std::memory_order_release);
    m_decodeDone.store(true, std::memory_order_release);
}

void TrackStream::run(int64_t startMs, int64_t endMs)
{
    if (!m_decoder || !m_decoder->open(m_sampleRate)) {
        fail(m_decoder ? m_decoder->errorString() : QStringLiteral("no decoder"));
        return;
    }
    m_durationMs.store(m_decoder->durationMs(), std::memory_order_release);
    if (startMs > 0 && !m_decoder->seekMs(startMs)) {
        fail(m_decoder->errorString());
        return;
    }
    m_status.store(Status::Buffering, std::memory_order_release);

    // Quantos quadros ainda decodificar (endMs limita).
    int64_t remaining = endMs >= 0 ? (endMs - std::max<int64_t>(0, startMs)) * m_sampleRate / 1000 : INT64_MAX;
    std::vector<float> chunk(size_t(kChunkFrames) * 2);
    const size_t prebufferFrames = size_t(m_sampleRate) * 2; // 2 s

    while (!m_stop.load(std::memory_order_relaxed) && remaining > 0) {
        const size_t freeFrames = m_ring.writeAvailable() / 2;
        if (freeFrames < size_t(kChunkFrames)) {
            if (m_status.load(std::memory_order_relaxed) == Status::Buffering)
                m_status.store(Status::Ready, std::memory_order_release);
            std::this_thread::sleep_for(std::chrono::microseconds(g_pollMicros.load(std::memory_order_relaxed)));
            continue;
        }
        const int want = int(std::min<int64_t>(kChunkFrames, remaining));
        const int got = m_decoder->decode(chunk.data(), want);
        if (got < 0) {
            // Erro no meio do arquivo: o que já foi decodificado ainda toca.
            if (bufferedFrames() == 0 && m_status.load() != Status::Ready) {
                fail(m_decoder->errorString());
                return;
            }
            {
                std::lock_guard lock(m_errorMutex);
                m_error = m_decoder->errorString();
            }
            break;
        }
        if (got == 0)
            break;
        m_ring.write(chunk.data(), size_t(got) * 2);
        remaining -= got;
        if (m_status.load(std::memory_order_relaxed) == Status::Buffering && bufferedFrames() >= prebufferFrames)
            m_status.store(Status::Ready, std::memory_order_release);
    }
    if (m_status.load() != Status::Failed)
        m_status.store(Status::Finished, std::memory_order_release);
    m_decodeDone.store(true, std::memory_order_release);
}

} // namespace brs
