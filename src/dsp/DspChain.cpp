// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp/DspChain.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace brs {

namespace {

constexpr int kAgcBlock = 64;
constexpr int kGroupDelay = 12; // atraso do interpolador 4× (≈ (4·24−1)/8)

float dbToLin(float db) { return std::pow(10.0f, db / 20.0f); }

void kWeighting(double rate, Biquad &shelf, Biquad &hp)
{
    double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
    double K = std::tan(M_PI * f0 / rate);
    const double Vh = std::pow(10.0, G / 20.0), Vb = std::pow(Vh, 0.4996667741545416);
    double a0 = 1.0 + K / Q + K * K;
    shelf.c = BiquadCoefs{(Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                          2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0};
    f0 = 38.13547087602444;
    Q = 0.5003270373238773;
    K = std::tan(M_PI * f0 / rate);
    a0 = 1.0 + K / Q + K * K;
    hp.c = BiquadCoefs{1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0};
}

} // namespace

// ---- Parâmetros e presets ----------------------------------------------------

QJsonObject DspParams::toJson() const
{
    QJsonArray eqArr;
    for (const auto &b : eq)
        eqArr.append(QJsonObject{{"on", b.enabled}, {"type", b.type}, {"freq", b.freq}, {"gain", b.gainDb}, {"q", b.q}});
    QJsonArray xo;
    for (float f : crossovers)
        xo.append(f);
    QJsonArray compArr;
    for (const auto &c : comp)
        compArr.append(QJsonObject{{"threshold", c.thresholdDb},
                                   {"ratio", c.ratio},
                                   {"attack", c.attackMs},
                                   {"release", c.releaseMs},
                                   {"makeup", c.makeupDb}});
    return QJsonObject{{"eq_on", eqOn},
                       {"eq", eqArr},
                       {"agc_on", agcOn},
                       {"agc_target", agcTargetLufs},
                       {"agc_max_gain", agcMaxGainDb},
                       {"agc_release", agcReleaseSec},
                       {"agc_gate", agcGateLufs},
                       {"comp_on", compOn},
                       {"bands", bands},
                       {"crossovers", xo},
                       {"comp", compArr},
                       {"limiter_on", limiterOn},
                       {"ceiling", ceilingDbtp},
                       {"limiter_release", limiterReleaseMs}};
}

DspParams DspParams::fromJson(const QJsonObject &o)
{
    DspParams p;
    p.eqOn = o.value(QStringLiteral("eq_on")).toBool();
    const QJsonArray eqArr = o.value(QStringLiteral("eq")).toArray();
    for (int i = 0; i < kEqBands && i < eqArr.size(); ++i) {
        const QJsonObject b = eqArr[i].toObject();
        p.eq[size_t(i)] = EqBand{b.value(QStringLiteral("on")).toBool(), b.value(QStringLiteral("type")).toInt(),
                                 float(b.value(QStringLiteral("freq")).toDouble(1000)),
                                 float(b.value(QStringLiteral("gain")).toDouble()), float(b.value(QStringLiteral("q")).toDouble(1))};
    }
    p.agcOn = o.value(QStringLiteral("agc_on")).toBool();
    p.agcTargetLufs = float(o.value(QStringLiteral("agc_target")).toDouble(-18));
    p.agcMaxGainDb = float(o.value(QStringLiteral("agc_max_gain")).toDouble(12));
    p.agcReleaseSec = float(std::clamp(o.value(QStringLiteral("agc_release")).toDouble(6), 3.0, 10.0));
    p.agcGateLufs = float(o.value(QStringLiteral("agc_gate")).toDouble(-45));
    p.compOn = o.value(QStringLiteral("comp_on")).toBool();
    p.bands = std::clamp(o.value(QStringLiteral("bands")).toInt(3), 3, kMaxBands);
    const QJsonArray xo = o.value(QStringLiteral("crossovers")).toArray();
    for (int i = 0; i < kMaxBands - 1 && i < xo.size(); ++i)
        p.crossovers[size_t(i)] = float(xo[i].toDouble());
    const QJsonArray compArr = o.value(QStringLiteral("comp")).toArray();
    for (int i = 0; i < kMaxBands && i < compArr.size(); ++i) {
        const QJsonObject c = compArr[i].toObject();
        p.comp[size_t(i)] = CompBand{float(c.value(QStringLiteral("threshold")).toDouble(-18)),
                                     float(c.value(QStringLiteral("ratio")).toDouble(3)),
                                     float(c.value(QStringLiteral("attack")).toDouble(10)),
                                     float(c.value(QStringLiteral("release")).toDouble(150)),
                                     float(c.value(QStringLiteral("makeup")).toDouble(0))};
    }
    p.limiterOn = o.value(QStringLiteral("limiter_on")).toBool();
    p.ceilingDbtp = float(std::min(0.0, o.value(QStringLiteral("ceiling")).toDouble(-1)));
    p.limiterReleaseMs = float(o.value(QStringLiteral("limiter_release")).toDouble(80));
    return p;
}

DspParams DspParams::preset(const QString &name)
{
    DspParams p;
    p.limiterOn = true; // até o "Neutro" protege o encoder contra saturação
    p.ceilingDbtp = -1.0f;
    if (name == QLatin1String("light")) {
        p.agcOn = true;
        p.agcMaxGainDb = 9.0f;
        p.agcReleaseSec = 8.0f;
        p.compOn = true;
        p.bands = 3;
        p.crossovers = {200.0f, 3000.0f, 8000.0f, 14000.0f};
        for (auto &c : p.comp)
            c = {-20.0f, 2.0f, 20.0f, 250.0f, 2.0f};
    } else if (name == QLatin1String("loud")) {
        p.eqOn = true;
        p.eq[0] = {true, 1, 100.0f, 3.0f, 1.0f};
        p.eq[1] = {true, 0, 3000.0f, 2.0f, 1.0f};
        p.eq[2] = {true, 2, 10000.0f, 2.0f, 1.0f};
        p.agcOn = true;
        p.agcTargetLufs = -16.0f;
        p.agcReleaseSec = 5.0f;
        p.compOn = true;
        p.bands = 5;
        p.crossovers = {120.0f, 500.0f, 2000.0f, 6000.0f};
        const float att[5] = {15, 12, 8, 5, 5}, rel[5] = {200, 160, 120, 100, 100};
        for (int i = 0; i < 5; ++i)
            p.comp[size_t(i)] = {-24.0f, 4.0f, att[i], rel[i], 5.0f};
        p.limiterReleaseMs = 50.0f;
    }
    return p;
}

// ---- Cadeia -------------------------------------------------------------------

void DspChain::prepare(int sampleRate, int maxFrames)
{
    (void)maxFrames;
    m_rate = sampleRate;
    const int L = std::max(1, sampleRate * 5 / 1000); // 5 ms de look-ahead
    const int D = L - 1 + kGroupDelay;
    m_lookahead = D;
    m_delay.assign(size_t(D) * 2, 0.0f);
    m_minRing.assign(size_t(L), 1.0f);
    m_dequeIdx.assign(size_t(L) + 1, 0);
    m_dequeVal.assign(size_t(L) + 1, 1.0f);
    m_boxRing.assign(size_t(L), 1.0f);
    // Interpolador 4×: sinc com janela de Kaiser (β = 8), 96 taps (24 por fase).
    constexpr int N = 4 * kTaps;
    auto bessel0 = [](double x) {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 30; ++k) {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }
        return sum;
    };
    constexpr double beta = 8.0;
    double h[N];
    double sum = 0;
    for (int k = 0; k < N; ++k) {
        const double x = (k - (N - 1) / 2.0) / 4.0;
        const double sinc = std::abs(x) < 1e-9 ? 1.0 : std::sin(M_PI * x) / (M_PI * x);
        const double r = 2.0 * k / (N - 1) - 1.0;
        const double w = bessel0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / bessel0(beta);
        h[k] = sinc * w;
        sum += h[k];
    }
    for (int p = 0; p < 4; ++p)
        for (int j = 0; j < kTaps; ++j)
            m_poly[size_t(p)][size_t(j)] = float(h[p + 4 * j] * 4.0 / sum);
    kWeighting(sampleRate, m_kShelf, m_kHp);
    setParams(m_p);
    reset();
}

void DspChain::reset()
{
    for (auto &b : m_eq)
        b.reset();
    m_kShelf.reset();
    m_kHp.reset();
    for (auto &x : m_xo)
        x.reset();
    for (auto &row : m_ap)
        for (auto &a : row)
            a.reset();
    m_env.fill(0.0f);
    m_grDb.fill(0.0f);
    std::fill(m_delay.begin(), m_delay.end(), 0.0f);
    std::fill(m_minRing.begin(), m_minRing.end(), 1.0f);
    std::fill(m_boxRing.begin(), m_boxRing.end(), 1.0f);
    m_boxSum = double(m_boxRing.size());
    m_boxPos = 0;
    m_delayPos = 0;
    m_dqHead = m_dqTail = 0;
    m_frameIndex = 0;
    m_limGain = 1.0f;
    for (auto &h : m_hist)
        h.fill(0.0f);
    m_histPos = 0;
    m_agcMs = 0.0;
    m_agcGainDb = 0.0;
}

void DspChain::setParams(const DspParams &p)
{
    const bool topologyChanged = p.bands != m_p.bands || p.crossovers != m_p.crossovers;
    m_p = p;
    m_p.bands = std::clamp(m_p.bands, 3, DspParams::kMaxBands);
    for (int i = 0; i < DspParams::kEqBands; ++i) {
        const auto &b = m_p.eq[size_t(i)];
        const auto type = b.type == 1   ? BiquadCoefs::Type::LowShelf
                          : b.type == 2 ? BiquadCoefs::Type::HighShelf
                                        : BiquadCoefs::Type::Peak;
        m_eq[size_t(i)].c = BiquadCoefs::make(type, m_rate, b.freq, b.q, b.gainDb);
    }
    // Crossovers em ordem crescente.
    std::array<float, DspParams::kMaxBands - 1> xo = m_p.crossovers;
    const size_t nxo = std::min(xo.size(), size_t(m_p.bands - 1));
    for (size_t i = 1; i < nxo; ++i) // inserção: no máximo 4 valores
        for (size_t j = i; j > 0 && xo[j] < xo[j - 1]; --j)
            std::swap(xo[j], xo[j - 1]);
    for (int k = 0; k < m_p.bands - 1; ++k) {
        m_xo[size_t(k)].setup(m_rate, xo[size_t(k)]);
        for (int b = 0; b < DspParams::kMaxBands; ++b)
            m_ap[size_t(b)][size_t(k)].setup(m_rate, xo[size_t(k)]);
    }
    if (topologyChanged) {
        for (auto &x : m_xo)
            x.reset();
        for (auto &row : m_ap)
            for (auto &a : row)
                a.reset();
    }
}

void DspChain::process(float *buf, int n) noexcept
{
    m_meters.bandGrDb.fill(0.0f);
    m_meters.limiterGrDb = 0.0f;
    if (m_p.eqOn)
        processEq(buf, n);
    if (m_p.agcOn)
        processAgc(buf, n);
    else
        m_meters.agcGainDb = 0.0f;
    if (m_p.compOn)
        processComp(buf, n);
    processLimiter(buf, n); // sempre: latência fixa
}

void DspChain::processEq(float *buf, int n) noexcept
{
    for (int i = 0; i < DspParams::kEqBands; ++i) {
        if (!m_p.eq[size_t(i)].enabled)
            continue;
        Biquad &bq = m_eq[size_t(i)];
        for (int f = 0; f < n; ++f) {
            buf[f * 2] = bq.run(buf[f * 2], 0);
            buf[f * 2 + 1] = bq.run(buf[f * 2 + 1], 1);
        }
    }
}

// AGC: mede o loudness de curto prazo (ponderação K, janela de ~3 s) e corrige o
// ganho devagar (liberação de 3–10 s para subir; ~1 s para descer). Abaixo do gate
// (silêncio entre faixas) o ganho fica parado, para não subir o ruído.
void DspChain::processAgc(float *buf, int n) noexcept
{
    const double aMs = 1.0 - std::exp(-1.0 / (3.0 * m_rate));
    for (int start = 0; start < n; start += kAgcBlock) {
        const int len = std::min(kAgcBlock, n - start);
        for (int f = start; f < start + len; ++f) {
            const double l = m_kHp.run(m_kShelf.run(buf[f * 2], 0), 0);
            const double r = m_kHp.run(m_kShelf.run(buf[f * 2 + 1], 1), 1);
            m_agcMs += aMs * (l * l + r * r - m_agcMs);
        }
        const double lufs = m_agcMs > 1e-12 ? -0.691 + 10.0 * std::log10(m_agcMs) : -150.0;
        const double before = m_agcGainDb;
        if (lufs > m_p.agcGateLufs) {
            const double desired = std::clamp(double(m_p.agcTargetLufs) - lufs, -12.0, double(m_p.agcMaxGainDb));
            const double tau = desired > m_agcGainDb ? double(m_p.agcReleaseSec) : 1.0;
            m_agcGainDb += (desired - m_agcGainDb) * (1.0 - std::exp(-double(len) / (tau * m_rate)));
        }
        // Rampa linear de ganho dentro do bloco (sem degrau).
        const float g0 = dbToLin(float(before)), g1 = dbToLin(float(m_agcGainDb));
        for (int f = start, k = 0; f < start + len; ++f, ++k) {
            const float g = g0 + (g1 - g0) * float(k + 1) / float(len);
            buf[f * 2] *= g;
            buf[f * 2 + 1] *= g;
        }
    }
    m_meters.agcGainDb = float(m_agcGainDb);
}

void DspChain::processComp(float *buf, int n) noexcept
{
    const int nb = m_p.bands;
    float aA[DspParams::kMaxBands], aR[DspParams::kMaxBands], thr[DspParams::kMaxBands], slope[DspParams::kMaxBands],
        mk[DspParams::kMaxBands];
    for (int b = 0; b < nb; ++b) {
        const auto &c = m_p.comp[size_t(b)];
        aA[b] = 1.0f - std::exp(-1.0f / (std::max(0.1f, c.attackMs) * 0.001f * m_rate));
        aR[b] = 1.0f - std::exp(-1.0f / (std::max(1.0f, c.releaseMs) * 0.001f * m_rate));
        thr[b] = c.thresholdDb;
        slope[b] = 1.0f / std::max(1.0f, c.ratio) - 1.0f;
        mk[b] = c.makeupDb;
    }
    constexpr float knee = 6.0f;
    float band[DspParams::kMaxBands][2];
    for (int f = 0; f < n; ++f) {
        for (int ch = 0; ch < 2; ++ch) {
            float rest = buf[f * 2 + ch];
            for (int k = 0; k < nb - 1; ++k) {
                float low, high;
                m_xo[size_t(k)].split(rest, ch, low, high);
                band[k][ch] = low;
                rest = high;
            }
            band[nb - 1][ch] = rest;
            // Compensação de fase: a banda k passa pelos crossovers acima dela.
            for (int k = 0; k < nb - 1; ++k)
                for (int j = k + 1; j < nb - 1; ++j)
                    band[k][ch] = m_ap[size_t(k)][size_t(j)].run(band[k][ch], ch);
        }
        float outL = 0, outR = 0;
        for (int b = 0; b < nb; ++b) {
            const float e = std::max(std::fabs(band[b][0]), std::fabs(band[b][1]));
            float &env = m_env[size_t(b)];
            env += (e > env ? aA[b] : aR[b]) * (e - env);
            const float level = env > 1e-9f ? 20.0f * std::log10(env) : -180.0f;
            const float over = level - thr[b];
            float gr = 0.0f;
            if (over >= knee / 2)
                gr = slope[b] * over;
            else if (over > -knee / 2)
                gr = slope[b] * (over + knee / 2) * (over + knee / 2) / (2 * knee);
            m_meters.bandGrDb[size_t(b)] = std::max(m_meters.bandGrDb[size_t(b)], -gr);
            const float g = dbToLin(gr + mk[b]);
            outL += band[b][0] * g;
            outR += band[b][1] * g;
        }
        buf[f * 2] = outL;
        buf[f * 2 + 1] = outR;
    }
}

float DspChain::truePeak(float l, float r) noexcept
{
    m_hist[0][size_t(m_histPos)] = l;
    m_hist[1][size_t(m_histPos)] = r;
    float peak = 0.0f;
    for (int ch = 0; ch < 2; ++ch) {
        for (int p = 0; p < 4; ++p) {
            float acc = 0.0f;
            for (int j = 0; j < kTaps; ++j)
                acc += m_poly[size_t(p)][size_t(j)] * m_hist[size_t(ch)][size_t((m_histPos - j + kTaps) % kTaps)];
            peak = std::max(peak, std::fabs(acc));
        }
    }
    m_histPos = (m_histPos + 1) % kTaps;
    return peak;
}

// Limitador com look-ahead: o ganho necessário para cada quadro (pelo pico real)
// passa por um mínimo deslizante e uma média móvel do mesmo comprimento; o áudio
// é atrasado o bastante para o ganho já estar baixo quando o pico sai.
void DspChain::processLimiter(float *buf, int n) noexcept
{
    const int L = int(m_minRing.size());
    const int D = m_lookahead;
    const int cap = L + 1;
    const float ceil = dbToLin(m_p.ceilingDbtp);
    const float rel = 1.0f - std::exp(-1.0f / (std::max(1.0f, m_p.limiterReleaseMs) * 0.001f * m_rate));
    float maxGr = 0.0f;
    for (int f = 0; f < n; ++f) {
        const float inL = buf[f * 2], inR = buf[f * 2 + 1];
        float req = 1.0f;
        const float tp = truePeak(inL, inR);
        if (m_p.limiterOn && tp > ceil)
            req = ceil / tp;
        // Mínimo deslizante (deque monotônico em anel).
        const int64_t i = m_frameIndex++;
        while (m_dqHead != m_dqTail && m_dequeVal[size_t((m_dqTail - 1 + cap) % cap)] >= req)
            m_dqTail = (m_dqTail - 1 + cap) % cap;
        m_dequeIdx[size_t(m_dqTail)] = i;
        m_dequeVal[size_t(m_dqTail)] = req;
        m_dqTail = (m_dqTail + 1) % cap;
        while (m_dqHead != m_dqTail && i - m_dequeIdx[size_t(m_dqHead)] >= L)
            m_dqHead = (m_dqHead + 1) % cap;
        const float mn = m_dequeVal[size_t(m_dqHead)];
        // Média móvel do mínimo.
        m_boxSum += double(mn) - double(m_boxRing[size_t(m_boxPos)]);
        m_boxRing[size_t(m_boxPos)] = mn;
        m_boxPos = (m_boxPos + 1) % L;
        const float boxed = float(m_boxSum / L);
        if (boxed < m_limGain)
            m_limGain = boxed;
        else
            m_limGain += (boxed - m_limGain) * rel;
        // Atraso de D quadros.
        const float dl = m_delay[size_t(m_delayPos) * 2], dr = m_delay[size_t(m_delayPos) * 2 + 1];
        m_delay[size_t(m_delayPos) * 2] = inL;
        m_delay[size_t(m_delayPos) * 2 + 1] = inR;
        m_delayPos = (m_delayPos + 1) % D;
        float oL = dl * m_limGain, oR = dr * m_limGain;
        if (m_p.limiterOn) {
            // Último recurso: o pico de amostra nunca passa do teto.
            oL = std::clamp(oL, -ceil, ceil);
            oR = std::clamp(oR, -ceil, ceil);
        }
        buf[f * 2] = oL;
        buf[f * 2 + 1] = oR;
        maxGr = std::max(maxGr, m_limGain < 1.0f ? -20.0f * std::log10(std::max(1e-6f, m_limGain)) : 0.0f);
    }
    m_meters.limiterGrDb = maxGr;
}

} // namespace brs
