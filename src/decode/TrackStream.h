// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — fluxo de uma faixa: uma thread decodifica e enche um ring buffer
// bem à frente (≥ 10 s); o callback de áudio só lê dele.
#pragma once

#include <QString>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

#include "decode/AudioDecoder.h"
#include "engine/RingBuffer.h"

namespace brs {

class TrackStream {
public:
    enum class Status : uint8_t { Idle, Opening, Buffering, Ready, Finished, Failed };

    // bufferSeconds: quanto áudio manter decodificado à frente.
    TrackStream(std::unique_ptr<AudioDecoder> decoder, int sampleRate, double bufferSeconds = 15.0);
    ~TrackStream();

    TrackStream(const TrackStream &) = delete;
    TrackStream &operator=(const TrackStream &) = delete;

    // Inicia a thread: abre, posiciona em startMs e decodifica até endMs (-1 = fim).
    void start(int64_t startMs = 0, int64_t endMs = -1);
    // Para a thread (chamado também pelo destrutor).
    void stop();

    // ---- Tempo real (callback de áudio) ----
    // Lê até `frames` quadros estéreo intercalados; devolve quantos leu.
    int pull(float *dst, int frames) noexcept
    {
        return int(m_ring.read(dst, size_t(frames) * 2) / 2);
    }
    size_t bufferedFrames() const noexcept { return m_ring.readAvailable() / 2; }
    // A decodificação terminou (fim do arquivo, endMs ou erro).
    bool decodeDone() const noexcept { return m_decodeDone.load(std::memory_order_acquire); }
    // Terminou e não sobrou nada no buffer.
    bool finished() const noexcept { return decodeDone() && bufferedFrames() == 0; }
    bool failed() const noexcept { return m_status.load(std::memory_order_acquire) == Status::Failed; }

    // ---- Controle ----
    Status status() const noexcept { return m_status.load(std::memory_order_acquire); }
    // Tem pelo menos `seconds` de áudio pronto (ou já decodificou tudo).
    bool prebuffered(double seconds) const noexcept;
    // Espera o pré-buffer (até timeoutMs). Devolve false se falhou ou estourou o tempo.
    bool waitPrebuffer(double seconds, int timeoutMs) const;
    int64_t durationMs() const noexcept { return m_durationMs.load(std::memory_order_acquire); }
    QString errorString() const;
    int sampleRate() const noexcept { return m_sampleRate; }

    // Intervalo de espera da thread quando o buffer está cheio. Menor no modo offline.
    static void setPollIntervalMicros(int us);

private:
    void run(int64_t startMs, int64_t endMs);
    void fail(const QString &msg);

    std::unique_ptr<AudioDecoder> m_decoder;
    const int m_sampleRate;
    RingBuffer<float> m_ring;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_decodeDone{false};
    std::atomic<Status> m_status{Status::Idle};
    std::atomic<int64_t> m_durationMs{-1};
    mutable std::mutex m_errorMutex;
    QString m_error;
};

} // namespace brs
