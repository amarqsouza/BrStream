// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/AudioBackend.h"

#include <pthread.h>

namespace brs {

NullBackend::NullBackend(Mode mode, int sampleRate, int periodFrames)
    : m_mode(mode), m_rate(sampleRate), m_period(periodFrames)
{
}

NullBackend::~NullBackend() { stop(); }

bool NullBackend::start(AudioEngine *engine)
{
    if (m_running.load())
        return true;
    m_engine = engine;
    m_engine->prepare(m_rate, m_period);
    m_ports.assign(size_t(m_period) * 4, 0.0f);
    m_interleaved.assign(size_t(m_period) * 4, 0.0f);
    m_stopFlag.store(false);
    m_running.store(true);
    m_engine->setRunning(true);
    if (m_mode != Mode::Manual)
        m_thread = std::thread([this] { run(); });
    return true;
}

void NullBackend::stop()
{
    m_stopFlag.store(true);
    if (m_thread.joinable())
        m_thread.join();
    if (m_engine)
        m_engine->setRunning(false);
    m_running.store(false);
}

bool NullBackend::processCycle()
{
    if (m_mode != Mode::Realtime) {
        // Offline e manual: espera os decodificadores (render determinístico).
        m_engine->drainCommands();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        bool waited = false;
        while (!m_engine->offlineReady(m_period)) {
            if (m_stopFlag.load() || std::chrono::steady_clock::now() > deadline)
                return false;
            waited = true;
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        if (waited)
            m_waits.fetch_add(1);
    }
    AudioEngine::Io io;
    io.nframes = m_period;
    float *streamL = m_ports.data();
    float *streamR = streamL + m_period;
    float *mainL = streamR + m_period;
    float *mainR = mainL + m_period;
    io.streamL = streamL;
    io.streamR = streamR;
    io.mainL = mainL;
    io.mainR = mainR;
    m_engine->process(io);
    if (m_capture) {
        float *st = m_interleaved.data();
        float *mn = st + size_t(m_period) * 2;
        for (int i = 0; i < m_period; ++i) {
            st[i * 2] = streamL[i];
            st[i * 2 + 1] = streamR[i];
            mn[i * 2] = mainL[i];
            mn[i * 2 + 1] = mainR[i];
        }
        m_capture(st, mn, m_period);
    }
    m_frames.fetch_add(uint64_t(m_period));
    return true;
}

void NullBackend::run()
{
    pthread_setname_np(pthread_self(), "brs-null-audio");
    using clock = std::chrono::steady_clock;
    const auto period = std::chrono::duration<double>(double(m_period) / double(m_rate));
    auto next = clock::now();
    while (!m_stopFlag.load()) {
        if (m_frameLimit && m_frames.load() >= m_frameLimit)
            break;
        if (m_stalled.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            next = clock::now();
            continue;
        }
        if (m_mode == Mode::Realtime) {
            next += std::chrono::duration_cast<clock::duration>(period);
            std::this_thread::sleep_until(next);
        }
        if (!processCycle() && m_mode == Mode::Offline)
            continue;
    }
    m_engine->setRunning(false);
    m_running.store(false);
}

} // namespace brs
