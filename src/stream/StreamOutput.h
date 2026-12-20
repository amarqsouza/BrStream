// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — um encoder no ar: lê o barramento de streaming, codifica e envia.
//
// Seção 12.0: recebe um fluxo PCM contínuo e não sabe nada do que acontece
// antes dele. Se o motor parar, completa com silêncio no ritmo do relógio do
// sistema, e a conexão se mantém. A rede nunca afeta o áudio: roda na sua
// própria thread, e a tomada do motor só descarta amostras se ela atrasar.
#pragma once

#include <QString>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "encode/Encoder.h"
#include "engine/RingBuffer.h"
#include "stream/StreamSink.h"

namespace brs {

class AudioEngine;

class StreamOutput {
public:
    enum class State { Stopped, Connecting, Connected, Retrying, Standby };

    struct Stats {
        State state = State::Stopped;
        uint64_t bytesSent = 0;
        double kbps = 0.0;            // taxa real medida
        int64_t connectedForMs = 0;   // tempo desde a última conexão
        int64_t retryingForMs = 0;    // tempo tentando reconectar
        int connects = 0;
        int failures = 0;
        int encoderRestarts = 0;    // o encoder caiu/travou e foi reiniciado (só ele)
        uint64_t silenceFilledFrames = 0;
        uint64_t droppedFrames = 0;   // descartados enquanto desconectado
        QString lastError;
        QString target;
        QString metadata;
    };

    StreamOutput(AudioEngine &engine, std::unique_ptr<Encoder> encoder, std::unique_ptr<StreamSink> sink,
                 int bitrateKbps);
    ~StreamOutput();

    StreamOutput(const StreamOutput &) = delete;
    StreamOutput &operator=(const StreamOutput &) = delete;

    bool start();
    void stop();
    bool isStarted() const { return m_thread.joinable(); }

    // Troca o "Artista - Título" (thread de controle).
    void setMetadata(const QString &song);
    Stats stats() const;

    // Intervalos entre tentativas, em segundos; o último se repete (seção 12.4).
    void setBackoff(std::vector<int> seconds) { m_backoff = std::move(seconds); }
    // Tempo de tolerância com tudo parado antes de desconectar (seção 12.0).
    // < 0 = nunca desconectar; 0 = desconecta logo.
    void setStandbyTolerance(std::chrono::milliseconds ms) { m_standbyTolerance = ms; }
    // Sem dados do motor por mais que isto = motor travado: completa com silêncio.
    void setStallThreshold(std::chrono::milliseconds ms) { m_stallThreshold = ms; }

private:
    void run();
    void setState(State s);
    bool connectNow();
    void dropConnection(const QString &why);

    AudioEngine &m_engine;
    std::unique_ptr<Encoder> m_encoder;
    std::unique_ptr<StreamSink> m_sink;
    int m_bitrate;
    int m_sampleRate = 48000;
    RingBuffer<float> m_ring;
    int m_tap = -1;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};

    std::vector<int> m_backoff{2, 5, 10, 30, 60};
    std::chrono::milliseconds m_standbyTolerance{std::chrono::minutes(5)};
    std::chrono::milliseconds m_stallThreshold{300};

    mutable std::mutex m_mutex; // protege m_stats e m_pendingMeta
    Stats m_stats;
    QString m_pendingMeta;
    bool m_metaDirty = false;
    std::chrono::steady_clock::time_point m_connectedAt{};
    std::chrono::steady_clock::time_point m_retryingSince{};
    bool m_retrying = false;
};

} // namespace brs
