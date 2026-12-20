// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stream/StreamOutput.h"

#include <pthread.h>
#include <csignal>

#include <algorithm>

#include "engine/AudioEngine.h"

namespace brs {

using clock_t_ = std::chrono::steady_clock;

namespace {
constexpr int kChunkFrames = 4608; // 4 quadros MP3
}

StreamOutput::StreamOutput(AudioEngine &engine, std::unique_ptr<Encoder> encoder,
                           std::unique_ptr<StreamSink> sink, int bitrateKbps)
    : m_engine(engine), m_encoder(std::move(encoder)), m_sink(std::move(sink)), m_bitrate(bitrateKbps),
      m_ring(size_t(engine.sampleRate()) * 2 * 8) // 8 s de folga
{
    m_stats.target = m_sink ? m_sink->describe() : QString();
}

StreamOutput::~StreamOutput() { stop(); }

namespace {
// Escrever num socket que o servidor fechou gera SIGPIPE, que por padrão mata o
// processo em silêncio. Ignorado, a escrita só devolve erro e o envio reconecta.
void ignoreSigpipe()
{
    struct sigaction cur {};
    if (sigaction(SIGPIPE, nullptr, &cur) == 0 && cur.sa_handler == SIG_DFL) {
        struct sigaction ign {};
        ign.sa_handler = SIG_IGN;
        sigemptyset(&ign.sa_mask);
        sigaction(SIGPIPE, &ign, nullptr);
    }
}
} // namespace

bool StreamOutput::start()
{
    if (m_thread.joinable())
        return true;
    ignoreSigpipe();
    m_sampleRate = m_engine.sampleRate();
    if (!m_encoder->open(m_sampleRate, 2, m_bitrate)) {
        std::lock_guard lock(m_mutex);
        m_stats.lastError = m_encoder->errorString();
        return false;
    }
    m_ring.drain();
    m_tap = m_engine.addTap(&m_ring);
    if (m_tap < 0) {
        std::lock_guard lock(m_mutex);
        m_stats.lastError = QStringLiteral("no free tap");
        return false;
    }
    m_stop.store(false);
    m_thread = std::thread([this] { run(); });
    return true;
}

void StreamOutput::stop()
{
    m_stop.store(true);
    if (m_thread.joinable())
        m_thread.join();
    if (m_tap >= 0) {
        m_engine.removeTap(m_tap);
        m_tap = -1;
    }
    if (m_sink && m_sink->isConnected())
        m_sink->disconnect();
    m_encoder->close();
    setState(State::Stopped);
}

void StreamOutput::setMetadata(const QString &song)
{
    std::lock_guard lock(m_mutex);
    m_pendingMeta = song;
    m_metaDirty = true;
}

StreamOutput::Stats StreamOutput::stats() const
{
    std::lock_guard lock(m_mutex);
    Stats s = m_stats;
    const auto now = clock_t_::now();
    if (s.state == State::Connected)
        s.connectedForMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_connectedAt).count();
    if (m_retrying)
        s.retryingForMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_retryingSince).count();
    return s;
}

void StreamOutput::setState(State s)
{
    std::lock_guard lock(m_mutex);
    m_stats.state = s;
}

bool StreamOutput::connectNow()
{
    setState(State::Connecting);
    if (!m_sink->connect()) {
        std::lock_guard lock(m_mutex);
        m_stats.lastError = m_sink->errorString();
        ++m_stats.failures;
        m_stats.state = State::Retrying;
        if (!m_retrying) {
            m_retrying = true;
            m_retryingSince = clock_t_::now();
        }
        return false;
    }
    std::lock_guard lock(m_mutex);
    m_stats.state = State::Connected;
    ++m_stats.connects;
    m_connectedAt = clock_t_::now();
    m_retrying = false;
    m_metaDirty = !m_pendingMeta.isEmpty(); // reenvia o título atual
    return true;
}

void StreamOutput::dropConnection(const QString &why)
{
    m_sink->disconnect();
    std::lock_guard lock(m_mutex);
    m_stats.lastError = why;
    ++m_stats.failures;
    m_stats.state = State::Retrying;
    m_retrying = true;
    m_retryingSince = clock_t_::now();
}

void StreamOutput::run()
{
    pthread_setname_np(pthread_self(), "brs-encoder");
    std::vector<float> pcm(size_t(kChunkFrames) * 2);
    std::vector<uint8_t> out;
    out.reserve(64 * 1024);

    size_t attempt = 0;
    auto nextAttempt = clock_t_::now();
    auto lastData = clock_t_::now();
    auto silenceAnchor = lastData;
    uint64_t silenceSinceAnchor = 0;
    bool stalled = false;
    auto idleSince = clock_t_::now();
    bool idle = false;
    bool standby = false;

    // Medição de taxa real.
    auto rateWindow = clock_t_::now();
    uint64_t rateBytes = 0;

    while (!m_stop.load()) {
        const auto now = clock_t_::now();

        // Tempo de tolerância com tudo parado (seção 12.0).
        const bool hasSources = m_engine.streamActive();
        if (hasSources) {
            idle = false;
            if (standby) {
                standby = false;
                attempt = 0;
                nextAttempt = now; // reconecta já
            }
        } else if (!idle) {
            idle = true;
            idleSince = now;
        }
        if (!standby && idle && m_standbyTolerance.count() >= 0 && now - idleSince >= m_standbyTolerance) {
            standby = true;
            if (m_sink->isConnected())
                m_sink->disconnect();
            {
                std::lock_guard lock(m_mutex);
                m_stats.state = State::Standby;
                m_retrying = false;
            }
        }

        // Lê o que o motor produziu.
        size_t got = m_ring.read(pcm.data(), pcm.size()) / 2;
        if (got > 0) {
            lastData = now;
            stalled = false;
        } else if (now - lastData > m_stallThreshold) {
            // Motor travado ou reiniciando: silêncio no ritmo do relógio do sistema.
            if (!stalled) {
                stalled = true;
                silenceAnchor = lastData;
                silenceSinceAnchor = 0;
            }
            const double elapsed = std::chrono::duration<double>(now - silenceAnchor).count();
            const uint64_t due = uint64_t(elapsed * m_sampleRate);
            if (due > silenceSinceAnchor) {
                got = size_t(std::min<uint64_t>(due - silenceSinceAnchor, uint64_t(kChunkFrames)));
                std::fill(pcm.begin(), pcm.begin() + ptrdiff_t(got * 2), 0.0f);
                silenceSinceAnchor += got;
                std::lock_guard lock(m_mutex);
                m_stats.silenceFilledFrames += got;
            }
        }

        if (standby) {
            if (got == 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }

        if (!m_sink->isConnected()) {
            if (got > 0) {
                std::lock_guard lock(m_mutex);
                m_stats.droppedFrames += got;
            }
            if (now >= nextAttempt) {
                if (connectNow()) {
                    attempt = 0;
                    m_encoder->close();
                    m_encoder->open(m_sampleRate, 2, m_bitrate);
                } else {
                    const int wait = m_backoff.empty() ? 60 : m_backoff[std::min(attempt, m_backoff.size() - 1)];
                    ++attempt;
                    nextAttempt = clock_t_::now() + std::chrono::seconds(wait);
                }
            } else if (got == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            continue;
        }

        if (got == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }

        out.clear();
        if (!m_encoder->encode(pcm.data(), int(got), out)) {
            // Uma queda ou um travamento do encoder reinicia só este encoder (seção 12.1).
            {
                std::lock_guard lock(m_mutex);
                m_stats.lastError = m_encoder->errorString();
                ++m_stats.encoderRestarts;
            }
            m_encoder->close();
            if (!m_encoder->open(m_sampleRate, 2, m_bitrate))
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            continue;
        }
        if (!out.empty()) {
            if (!m_sink->send(out.data(), out.size())) {
                dropConnection(m_sink->errorString());
                nextAttempt = clock_t_::now() + std::chrono::seconds(m_backoff.empty() ? 2 : m_backoff[0]);
                attempt = 1;
                continue;
            }
            rateBytes += out.size();
            std::lock_guard lock(m_mutex);
            m_stats.bytesSent += out.size();
        }

        // Metadados pelo canal próprio, sem tocar no fluxo de áudio.
        QString meta;
        {
            std::lock_guard lock(m_mutex);
            if (m_metaDirty) {
                meta = m_pendingMeta;
                m_metaDirty = false;
            }
        }
        if (!meta.isNull()) {
            const bool ok = m_sink->setMetadata(meta);
            std::lock_guard lock(m_mutex);
            if (ok)
                m_stats.metadata = meta;
            else
                m_stats.lastError = m_sink->errorString();
        }

        const double win = std::chrono::duration<double>(now - rateWindow).count();
        if (win >= 2.0) {
            std::lock_guard lock(m_mutex);
            m_stats.kbps = double(rateBytes) * 8.0 / 1000.0 / win;
            rateBytes = 0;
            rateWindow = now;
        }
    }
    // A conexão é fechada na própria thread que a abriu (sockets do Qt).
    if (m_sink->isConnected())
        m_sink->disconnect();
}

} // namespace brs
