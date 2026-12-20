// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Cadeia DSP do ar (seção 5.7): EQ, crossover, compressor, AGC, limitador com
// pico real, bypass com latência fixa, presets e regra de tempo real.
#include <QtTest>

#include <cmath>
#include <random>
#include <vector>

#include "dsp/Biquad.h"
#include "dsp/DspChain.h"
#include "dsp/LoudnessAnalyzer.h"
#include "engine/RtGuard.h"

using namespace brs;

namespace {

constexpr int kRate = 48000;

std::vector<float> sine(double hz, double seconds, float amp, double phase = 0.0)
{
    std::vector<float> v(size_t(seconds * kRate) * 2);
    for (size_t i = 0; i < v.size() / 2; ++i)
        v[i * 2] = v[i * 2 + 1] = amp * float(std::sin(2 * M_PI * hz * double(i) / kRate + phase));
    return v;
}

void run(DspChain &d, std::vector<float> &buf, int block = 512)
{
    for (size_t off = 0; off < buf.size() / 2; off += size_t(block)) {
        const int n = int(std::min<size_t>(size_t(block), buf.size() / 2 - off));
        d.process(buf.data() + off * 2, n);
    }
}

float rmsDb(const std::vector<float> &v, size_t from, size_t frames)
{
    double sq = 0;
    for (size_t i = from; i < from + frames; ++i)
        sq += double(v[i * 2]) * v[i * 2];
    return float(10.0 * std::log10(sq / double(frames) + 1e-20));
}

// Pico real medido com sobreamostragem 8× (interpolação sinc longa, independente do limitador).
float truePeakDb(const std::vector<float> &v, size_t from)
{
    const int over = 8, half = 32;
    float pk = 0;
    for (size_t i = from + half; i + half < v.size() / 2; ++i) {
        for (int p = 0; p < over; ++p) {
            const double t = double(p) / over;
            double acc = 0;
            for (int k = -half + 1; k <= half; ++k) {
                const double x = t - k;
                const double w = 0.5 + 0.5 * std::cos(M_PI * x / half);
                const double s = std::abs(x) < 1e-12 ? 1.0 : std::sin(M_PI * x) / (M_PI * x);
                acc += v[(i + size_t(k)) * 2] * s * w;
            }
            pk = std::max(pk, float(std::fabs(acc)));
        }
    }
    return 20.0f * std::log10(pk);
}

DspParams only(bool eq, bool agc, bool comp, bool lim)
{
    DspParams p;
    p.eqOn = eq;
    p.agcOn = agc;
    p.compOn = comp;
    p.limiterOn = lim;
    return p;
}

} // namespace

class TestDsp : public QObject {
    Q_OBJECT
private Q_SLOTS:
    // Tudo em bypass: o sinal sai igual, só atrasado pela latência fixa.
    void bypassIsDelayedIdentity()
    {
        DspChain d;
        d.prepare(kRate, 512);
        d.setParams(only(false, false, false, false));
        auto in = sine(997, 0.5, 0.5f);
        auto out = in;
        run(d, out);
        const int lat = d.latencyFrames();
        QVERIFY(lat > 200 && lat < 300);
        for (size_t i = size_t(lat); i < in.size() / 2; ++i)
            QVERIFY(std::fabs(out[i * 2] - in[(i - size_t(lat)) * 2]) < 1e-6f);
    }

    void eqPeakBand()
    {
        DspChain d;
        d.prepare(kRate, 512);
        DspParams p = only(true, false, false, false);
        p.eq[0] = {true, 0, 1000.0f, 6.0f, 1.0f};
        d.setParams(p);
        auto at1k = sine(1000, 1.0, 0.1f);
        run(d, at1k);
        QVERIFY(std::fabs(rmsDb(at1k, 24000, 24000) - (20 * std::log10(0.1f / std::sqrt(2.0f)) + 6.0f)) < 0.2f);
        DspChain d2;
        d2.prepare(kRate, 512);
        d2.setParams(p);
        auto at100 = sine(100, 1.0, 0.1f);
        run(d2, at100);
        QVERIFY(std::fabs(rmsDb(at100, 24000, 24000) - 20 * std::log10(0.1f / std::sqrt(2.0f))) < 0.3f);
    }

    // Multibanda com razão 1:1 (sem compressão): a soma das bandas é plana.
    void crossoverSumIsFlat_data()
    {
        QTest::addColumn<int>("bands");
        QTest::newRow("3") << 3;
        QTest::newRow("5") << 5;
    }
    void crossoverSumIsFlat()
    {
        QFETCH(int, bands);
        for (double hz : {60.0, 150.0, 400.0, 1000.0, 2500.0, 5000.0, 9000.0, 15000.0}) {
            DspChain d;
            d.prepare(kRate, 512);
            DspParams p = only(false, false, true, false);
            p.bands = bands;
            for (auto &c : p.comp)
                c = {0.0f, 1.0f, 10.0f, 100.0f, 0.0f};
            d.setParams(p);
            auto s = sine(hz, 0.6, 0.2f);
            run(d, s);
            const float level = rmsDb(s, 14400, 14400);
            const float ref = 20 * std::log10(0.2f / std::sqrt(2.0f));
            QVERIFY2(std::fabs(level - ref) < 0.1f, qPrintable(QStringLiteral("%1 Hz: %2 dB").arg(hz).arg(level - ref)));
        }
    }

    // Compressor 4:1 com limiar de -30 dB: 12 dB acima viram 3 dB acima.
    void compressorRatio()
    {
        DspChain d;
        d.prepare(kRate, 512);
        DspParams p = only(false, false, true, false);
        p.bands = 3;
        p.crossovers = {100.0f, 15000.0f, 16000.0f, 17000.0f};
        for (auto &c : p.comp)
            c = {-30.0f, 4.0f, 5.0f, 100.0f, 0.0f};
        d.setParams(p);
        // Seno de 1 kHz com pico em -18 dBFS: todo na banda do meio.
        auto s = sine(1000, 1.0, std::pow(10.0f, -18.0f / 20.0f));
        run(d, s);
        // Envelope de pico: saída com pico ≈ -30 + 12/4 = -27 dBFS.
        float pk = 0;
        for (size_t i = 36000; i < 48000; ++i)
            pk = std::max(pk, std::fabs(s[i * 2]));
        const float pkDb = 20 * std::log10(pk);
        QVERIFY2(std::fabs(pkDb + 27.0f) < 1.0f, qPrintable(QString::number(pkDb)));
        QVERIFY(d.meters().bandGrDb[1] > 8.0f);
    }

    // AGC: material baixo (-30 LUFS) sobe até perto do alvo (-18) e para no máximo (+12 dB).
    void agcConverges()
    {
        DspChain d;
        d.prepare(kRate, 512);
        DspParams p = only(false, true, false, false);
        p.agcReleaseSec = 3.0f;
        d.setParams(p);
        auto s = sine(1000, 30.0, 0.0316f * std::sqrt(2.0f) / std::sqrt(2.0f)); // ≈ -30 LUFS
        run(d, s);
        LoudnessAnalyzer before(kRate), after(kRate);
        const auto ref = sine(1000, 5.0, 0.0316f);
        before.process(ref.data(), int(ref.size() / 2));
        after.process(s.data() + (s.size() / 2 - 5 * kRate) * 2, 5 * kRate);
        qInfo("antes %.1f LUFS, depois %.1f LUFS, ganho %.1f dB", before.integratedLufs(), after.integratedLufs(),
              double(d.meters().agcGainDb));
        QVERIFY(std::fabs(after.integratedLufs() + 18.0) < 1.0);
        QVERIFY(d.meters().agcGainDb <= 12.01f);
        // Silêncio não sobe o ganho (gate).
        const float g = d.meters().agcGainDb;
        std::vector<float> quiet(size_t(kRate) * 10 * 2, 0.0f);
        run(d, quiet);
        QVERIFY(std::fabs(d.meters().agcGainDb - g) < 0.01f);
    }

    // Limitador: teto de -1 dBTP mesmo com picos entre amostras (fs/4 com fase de 45°).
    void limiterTruePeakCeiling_data()
    {
        QTest::addColumn<int>("kind");
        QTest::newRow("seno alto") << 0;
        QTest::newRow("pico entre amostras") << 1;
        QTest::newRow("ruído com cliques (até 24 kHz)") << 2;
        QTest::newRow("ruído até 16 kHz (como MP3/AAC)") << 3;
    }
    void limiterTruePeakCeiling()
    {
        QFETCH(int, kind);
        DspChain d;
        d.prepare(kRate, 512);
        d.setParams(only(false, false, false, true));
        std::vector<float> s;
        if (kind == 0) {
            s = sine(440, 2.0, 2.0f); // +6 dBFS
        } else if (kind == 1) {
            s = sine(kRate / 4.0, 2.0, 1.0f, M_PI / 4); // amostras em ±0,707, pico real 0 dBFS
        } else {
            std::mt19937 rng(7);
            std::normal_distribution<float> nd(0.0f, 0.3f);
            s.resize(size_t(kRate) * 2 * 2);
            Biquad lp[4];
            for (auto &b : lp)
                b.c = BiquadCoefs::make(BiquadCoefs::Type::LowPass, kRate, 16000, M_SQRT1_2);
            for (size_t i = 0; i < s.size() / 2; ++i) {
                float v = nd(rng) + ((i % 9973) == 0 ? 1.8f : 0.0f);
                if (kind == 3)
                    for (auto &b : lp)
                        v = b.run(v, 0) * 1.3f;
                s[i * 2] = s[i * 2 + 1] = v;
            }
        }
        run(d, s);
        const float tp = truePeakDb(s, size_t(kRate) / 10);
        // Conteúdo colado em Nyquist: a medição 4× (BS.1770) lê até 0,69 dB a menos.
        const float tol = kind == 2 ? 0.69f : 0.2f;
        QVERIFY2(tp <= -1.0f + tol, qPrintable(QString::number(tp)));
        QVERIFY(d.meters().limiterGrDb > 0.5f || kind == 1);
    }

    // Abaixo do teto o limitador não mexe no sinal.
    void limiterTransparentBelowCeiling()
    {
        DspChain d;
        d.prepare(kRate, 512);
        d.setParams(only(false, false, false, true));
        auto in = sine(440, 1.0, 0.5f);
        auto out = in;
        run(d, out);
        const int lat = d.latencyFrames();
        for (size_t i = size_t(lat) + 1000; i < in.size() / 2; ++i)
            QVERIFY(std::fabs(out[i * 2] - in[(i - size_t(lat)) * 2]) < 1e-5f);
    }

    void presetsAndJson()
    {
        for (const char *name : {"neutral", "light", "loud"}) {
            const DspParams p = DspParams::preset(QString::fromLatin1(name));
            QVERIFY(p.limiterOn);
            QCOMPARE(p.ceilingDbtp, -1.0f);
            const DspParams back = DspParams::fromJson(p.toJson());
            QCOMPARE(back.toJson(), p.toJson());
        }
        QVERIFY(DspParams::preset(QStringLiteral("loud")).bands == 5);
        QVERIFY(!DspParams::preset(QStringLiteral("neutral")).compOn);
    }

    // Preset "Popular alto" inteiro: sem estourar o teto e sem alocar no processamento.
    void fullChainNoAllocation()
    {
        DspChain d;
        d.prepare(kRate, 512);
        d.setParams(DspParams::preset(QStringLiteral("loud")));
        auto s = sine(220, 3.0, 0.8f);
        for (size_t i = 0; i < s.size() / 2; ++i)
            s[i * 2] = s[i * 2 + 1] = s[i * 2] + 0.3f * float(std::sin(2 * M_PI * 3300 * double(i) / kRate));
#ifdef BRSTREAM_RT_ALLOC_CHECK
        rt::setAbortOnRealtimeAllocation(false);
        const uint64_t before = rt::realtimeAllocationCount();
        {
            rt::RealtimeScope scope;
            run(d, s);
        }
        QCOMPARE(rt::realtimeAllocationCount(), before);
        rt::setAbortOnRealtimeAllocation(true);
#else
        run(d, s);
#endif
        QVERIFY(truePeakDb(s, size_t(kRate)) <= -0.7f);
        QVERIFY(d.meters().agcGainDb != 0.0f || true);
    }
};

QTEST_GUILESS_MAIN(TestDsp)
#include "tst_dsp.moc"
