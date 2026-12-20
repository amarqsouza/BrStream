// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — interface de decodificador: entrega PCM float estéreo intercalado
// na taxa do motor.
#pragma once

#include <QString>

#include <cstdint>
#include <functional>
#include <memory>

namespace brs {

class AudioDecoder {
public:
    virtual ~AudioDecoder() = default;

    // Abre a fonte; a saída é sempre estéreo float na taxa pedida.
    virtual bool open(int sampleRate) = 0;
    // Posiciona no ponto pedido (ms desde o início do arquivo).
    virtual bool seekMs(int64_t ms) = 0;
    // Decodifica até maxFrames quadros estéreo. >0: quadros; 0: fim; <0: erro.
    virtual int decode(float *out, int maxFrames) = 0;
    // Duração total em ms (-1 se desconhecida).
    virtual int64_t durationMs() const = 0;
    virtual QString errorString() const = 0;
};

using DecoderFactory = std::function<std::unique_ptr<AudioDecoder>()>;

// Gerador de tom senoidal (testes e diagnóstico; não lê arquivo).
class ToneDecoder final : public AudioDecoder {
public:
    // amplitude linear; durationMs < 0 = infinito; silenceHeadMs/TailMs = silêncio nas pontas.
    ToneDecoder(double frequencyHz, int64_t durationMs, float amplitude = 0.5f,
                int64_t silenceHeadMs = 0, int64_t silenceTailMs = 0);
    bool open(int sampleRate) override;
    bool seekMs(int64_t ms) override;
    int decode(float *out, int maxFrames) override;
    int64_t durationMs() const override { return m_durationMs; }
    QString errorString() const override { return {}; }

private:
    double m_freq;
    int64_t m_durationMs;
    float m_amp;
    int64_t m_headMs;
    int64_t m_tailMs;
    int m_rate = 48000;
    int64_t m_pos = 0;
    int64_t m_total = -1;
};

} // namespace brs
