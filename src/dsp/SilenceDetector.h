// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — detecção de silêncio no início e no fim (Gap Killer, seção 5.5).
#pragma once

#include <cstdint>
#include <vector>

namespace brs {

class SilenceDetector {
public:
    // thresholdDb: limiar de pico (padrão -45 dBFS); blocos de 10 ms.
    explicit SilenceDetector(int sampleRate, float thresholdDb = -45.0f);

    // Alimenta quadros estéreo intercalados, em ordem.
    void process(const float *interleaved, int frames);
    // Fecha o último bloco parcial. Chamar ao fim do arquivo.
    void finish();

    // Primeiro quadro com som (-1 se tudo foi silêncio).
    int64_t firstSoundFrame() const { return m_first; }
    // Quadro logo depois do último bloco com som (-1 se tudo foi silêncio).
    int64_t soundEndFrame() const { return m_last; }
    int64_t totalFrames() const { return m_total; }
    // Pico máximo visto (linear).
    float peak() const { return m_peak; }

    // RMS de cada bloco de 10 ms (para a energia no fim da faixa e a forma de onda).
    const std::vector<float> &blockRms() const { return m_blockRms; }
    int blockFrames() const { return m_blockFrames; }
    // RMS médio (linear) dos `seconds` que terminam em soundEndFrame.
    float tailRms(double seconds) const;

private:
    void closeBlock();

    int m_rate;
    float m_threshold;
    int m_blockFrames;
    int m_inBlock = 0;
    float m_blockPeak = 0.0f;
    double m_blockSq = 0.0;
    int64_t m_blockStart = 0;
    int64_t m_total = 0;
    int64_t m_first = -1;
    int64_t m_last = -1;
    float m_peak = 0.0f;
    std::vector<float> m_blockRms;
};

} // namespace brs
