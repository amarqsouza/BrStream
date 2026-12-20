// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — cadeia DSP do ar (seção 5.7), nesta ordem:
//   1. equalizador de 5 bandas paramétricas;
//   2. AGC (alvo -18 LUFS de curto prazo, ganho máximo +12 dB, liberação 3–10 s);
//   3. compressor multibanda (3 a 5 bandas, crossover Linkwitz-Riley de 4ª ordem);
//   4. limitador final (look-ahead de 5 ms, teto em dBTP com sobreamostragem 4×).
// Cada bloco tem bypass. A latência é fixa (o look-ahead), com ou sem bypass, para
// o fluxo do ar nunca dar um salto ao ligar/desligar um bloco.
#pragma once

#include <QJsonObject>
#include <QString>

#include <array>
#include <cstdint>
#include <vector>

#include "dsp/Biquad.h"

namespace brs {

struct DspParams {
    static constexpr int kEqBands = 5;
    static constexpr int kMaxBands = 5;

    struct EqBand {
        bool enabled = false;
        int type = 0; // 0 = peak, 1 = low shelf, 2 = high shelf
        float freq = 1000.0f;
        float gainDb = 0.0f;
        float q = 1.0f;
    };
    struct CompBand {
        float thresholdDb = -18.0f;
        float ratio = 3.0f;
        float attackMs = 10.0f;
        float releaseMs = 150.0f;
        float makeupDb = 0.0f;
    };

    bool eqOn = false;
    std::array<EqBand, kEqBands> eq{};
    bool agcOn = false;
    float agcTargetLufs = -18.0f;
    float agcMaxGainDb = 12.0f;
    float agcReleaseSec = 6.0f; // 3..10 s
    float agcGateLufs = -45.0f; // abaixo disto o AGC congela (silêncio não sobe)
    bool compOn = false;
    int bands = 3;
    std::array<float, kMaxBands - 1> crossovers{200.0f, 2000.0f, 6000.0f, 12000.0f};
    std::array<CompBand, kMaxBands> comp{};
    bool limiterOn = false;
    float ceilingDbtp = -1.0f;
    float limiterReleaseMs = 80.0f;

    QJsonObject toJson() const;
    static DspParams fromJson(const QJsonObject &o);
    // Presets incluídos: "neutral", "light", "loud".
    static DspParams preset(const QString &name);
};

// Redução de ganho atual (dB, ≥ 0) para os medidores.
struct DspMeters {
    float agcGainDb = 0.0f;
    std::array<float, DspParams::kMaxBands> bandGrDb{};
    float limiterGrDb = 0.0f;
};

class DspChain {
public:
    void prepare(int sampleRate, int maxFrames);
    // Aplica parâmetros novos (pode ser chamado no callback: não aloca).
    void setParams(const DspParams &p);
    const DspParams &params() const { return m_p; }
    // Processa n quadros estéreo intercalados, no lugar.
    void process(float *interleaved, int n) noexcept;
    const DspMeters &meters() const { return m_meters; }
    int latencyFrames() const { return m_lookahead; }
    void reset();

private:
    void processEq(float *buf, int n) noexcept;
    void processAgc(float *buf, int n) noexcept;
    void processComp(float *buf, int n) noexcept;
    void processLimiter(float *buf, int n) noexcept;
    float truePeak(float l, float r) noexcept;

    int m_rate = 48000;
    DspParams m_p;
    DspMeters m_meters;

    // EQ
    std::array<Biquad, DspParams::kEqBands> m_eq{};
    // AGC: cadeia de ponderação K no sidechain e envelope de curto prazo.
    Biquad m_kShelf, m_kHp;
    double m_agcMs = 0.0;   // média quadrática de ~3 s
    double m_agcGainDb = 0.0;
    // Multibanda
    std::array<LR4, DspParams::kMaxBands - 1> m_xo{};
    // passa-tudos de compensação: banda b precisa dos crossovers b+1..n-2
    std::array<std::array<LR4AllPass, DspParams::kMaxBands - 1>, DspParams::kMaxBands> m_ap{};
    std::array<float, DspParams::kMaxBands> m_env{};
    std::array<float, DspParams::kMaxBands> m_grDb{};
    // Limitador
    int m_lookahead = 240;
    std::vector<float> m_delay;   // estéreo intercalado, anel de m_lookahead quadros
    int m_delayPos = 0;
    std::vector<float> m_minRing; // ganho requerido por quadro
    std::vector<int64_t> m_dequeIdx; // mínimo deslizante (deque monotônico em anel)
    std::vector<float> m_dequeVal;
    int m_dqHead = 0, m_dqTail = 0;
    int64_t m_frameIndex = 0;
    std::vector<float> m_boxRing; // média móvel do mínimo
    double m_boxSum = 0.0;
    int m_boxPos = 0;
    float m_limGain = 1.0f;
    // Sobreamostragem 4× (polifásica) para o pico real.
    static constexpr int kTaps = 24;
    std::array<std::array<float, kTaps>, 4> m_poly{};
    std::array<std::array<float, kTaps>, 2> m_hist{};
    int m_histPos = 0;
};

} // namespace brs
