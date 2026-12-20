// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — curvas de crossfade, do crossfader e conversões de dB.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace brs {

inline constexpr float kSilenceDb = -150.0f;

inline float dbToGain(float db) noexcept
{
    return db <= kSilenceDb ? 0.0f : std::pow(10.0f, db / 20.0f);
}

inline float gainToDb(float gain) noexcept
{
    return gain <= 1e-8f ? kSilenceDb : 20.0f * std::log10(gain);
}

// Curvas do crossfade entre faixas (seção 5.5).
enum class FadeCurve : uint8_t {
    None = 0,    // sem rampa: ganho 1 (entrada) ou corte no fim (saída)
    Linear = 1,
    Log = 2,     // linear em dB: cai rápido no começo e devagar no fim
    SCurve = 3,  // cosseno
};

// Faixa dinâmica da curva logarítmica.
inline constexpr float kLogFadeRangeDb = 48.0f;

// Ganho de entrada (fade-in) na fração t ∈ [0, 1] do fade.
inline float fadeInGain(FadeCurve curve, float t) noexcept
{
    t = std::clamp(t, 0.0f, 1.0f);
    switch (curve) {
    case FadeCurve::None:
        return 1.0f;
    case FadeCurve::Linear:
        return t;
    case FadeCurve::Log:
        // Espelho do fade-out log: sobe devagar e acelera no fim. Começa em 0.
        if (t <= 0.0f)
            return 0.0f;
        return std::pow(10.0f, -kLogFadeRangeDb * (1.0f - t) / 20.0f) * std::min(1.0f, t * 20.0f);
    case FadeCurve::SCurve:
        return 0.5f - 0.5f * std::cos(float(M_PI) * t);
    }
    return t;
}

// Ganho de saída (fade-out) na fração t ∈ [0, 1] do fade. Termina em 0.
inline float fadeOutGain(FadeCurve curve, float t) noexcept
{
    t = std::clamp(t, 0.0f, 1.0f);
    switch (curve) {
    case FadeCurve::None:
        return t < 1.0f ? 1.0f : 0.0f;
    case FadeCurve::Linear:
        return 1.0f - t;
    case FadeCurve::Log:
        if (t >= 1.0f)
            return 0.0f;
        // Linear em dB até -48 dB, com uma rampa final curta até zero absoluto.
        return std::pow(10.0f, -kLogFadeRangeDb * t / 20.0f) * std::min(1.0f, (1.0f - t) * 20.0f);
    case FadeCurve::SCurve:
        return 0.5f + 0.5f * std::cos(float(M_PI) * t);
    }
    return 1.0f - t;
}

// Curva do crossfader entre os players (seção 5.4.1).
enum class CrossfaderCurve : uint8_t {
    Linear = 0,  // metade do caminho = metade da amplitude (-6 dB)
    Smooth = 1,  // "suave": cai devagar no início e rápido no fim
    FastCut = 2, // "corte rápido": some nos primeiros 20% do curso
};

// curva(v), com v = 1 no centro e v = 0 na ponta oposta.
inline float crossfaderCurve(CrossfaderCurve curve, float v) noexcept
{
    v = std::clamp(v, 0.0f, 1.0f);
    switch (curve) {
    case CrossfaderCurve::Linear:
        return v;
    case CrossfaderCurve::Smooth:
        return std::sin(v * float(M_PI) * 0.5f);
    case CrossfaderCurve::FastCut:
        return std::clamp((v - 0.8f) / 0.2f, 0.0f, 1.0f);
    }
    return v;
}

struct CrossfaderGains {
    float player1 = 1.0f;
    float player2 = 1.0f;
};

// x de -1 (só Player 1) passando por 0 (centro) até +1 (só Player 2).
inline CrossfaderGains crossfaderGains(float x, CrossfaderCurve curve) noexcept
{
    x = std::clamp(x, -1.0f, 1.0f);
    CrossfaderGains g;
    g.player1 = x <= 0.0f ? 1.0f : crossfaderCurve(curve, 1.0f - x);
    g.player2 = x >= 0.0f ? 1.0f : crossfaderCurve(curve, 1.0f + x);
    return g;
}

// Rampa linear de ganho para evitar estalos ao mudar um valor.
class SmoothedGain {
public:
    void reset(float value) noexcept
    {
        m_current = m_target = value;
        m_step = 0.0f;
        m_remaining = 0;
    }

    void setTarget(float target, int rampFrames) noexcept
    {
        if (target == m_target && m_remaining == 0)
            return;
        m_target = target;
        if (rampFrames <= 0) {
            m_current = target;
            m_remaining = 0;
            m_step = 0.0f;
            return;
        }
        m_remaining = rampFrames;
        m_step = (m_target - m_current) / float(rampFrames);
    }

    float target() const noexcept { return m_target; }
    float current() const noexcept { return m_current; }
    bool ramping() const noexcept { return m_remaining > 0; }

    // Avança um frame e devolve o ganho desse frame.
    float next() noexcept
    {
        if (m_remaining > 0) {
            m_current += m_step;
            if (--m_remaining == 0)
                m_current = m_target;
        }
        return m_current;
    }

private:
    float m_current = 1.0f;
    float m_target = 1.0f;
    float m_step = 0.0f;
    int m_remaining = 0;
};

} // namespace brs
