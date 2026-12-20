// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>

#include "TestUtil.h"
#include "dsp/Curves.h"

using namespace brs;

class TestCurves : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void fadeEndpoints_data()
    {
        QTest::addColumn<int>("curve");
        QTest::newRow("linear") << int(FadeCurve::Linear);
        QTest::newRow("log") << int(FadeCurve::Log);
        QTest::newRow("s") << int(FadeCurve::SCurve);
    }

    void fadeEndpoints()
    {
        QFETCH(int, curve);
        const auto c = FadeCurve(curve);
        QCOMPARE(fadeInGain(c, 0.0f), 0.0f);
        QVERIFY(std::fabs(fadeInGain(c, 1.0f) - 1.0f) < 1e-6f);
        QVERIFY(std::fabs(fadeOutGain(c, 0.0f) - 1.0f) < 1e-6f);
        QCOMPARE(fadeOutGain(c, 1.0f), 0.0f);
        // Monotônicas.
        float prevIn = -1.0f, prevOut = 2.0f;
        for (int i = 0; i <= 1000; ++i) {
            const float t = float(i) / 1000.0f;
            const float in = fadeInGain(c, t), out = fadeOutGain(c, t);
            QVERIFY2(in >= prevIn - 1e-7f, qPrintable(QString::number(t)));
            QVERIFY2(out <= prevOut + 1e-7f, qPrintable(QString::number(t)));
            prevIn = in;
            prevOut = out;
        }
    }

    void logFadeIsLinearInDb()
    {
        // No meio do fade log, -24 dB (faixa de 48 dB).
        QVERIFY(std::fabs(test::dbOf(fadeOutGain(FadeCurve::Log, 0.5f)) + 24.0f) < 0.01f);
        QVERIFY(std::fabs(test::dbOf(fadeOutGain(FadeCurve::Log, 0.25f)) + 12.0f) < 0.01f);
    }

    // Seção 5.4.1: no centro os dois em 100%; o lado ativo nunca desce.
    void crossfaderCenter()
    {
        for (auto curve : {CrossfaderCurve::Linear, CrossfaderCurve::Smooth, CrossfaderCurve::FastCut}) {
            const auto g = crossfaderGains(0.0f, curve);
            QCOMPARE(g.player1, 1.0f);
            QCOMPARE(g.player2, 1.0f);
            for (float x = -1.0f; x <= 0.0f; x += 0.05f)
                QCOMPARE(crossfaderGains(x, curve).player1, 1.0f);
            for (float x = 0.0f; x <= 1.0f; x += 0.05f)
                QCOMPARE(crossfaderGains(x, curve).player2, 1.0f);
        }
    }

    // Aceite: na metade do caminho, o outro player fica em -6 dB (linear) e mudo na ponta.
    void crossfaderLinearHalfway()
    {
        const auto half = crossfaderGains(-0.5f, CrossfaderCurve::Linear);
        QCOMPARE(half.player1, 1.0f);
        QVERIFY(std::fabs(test::dbOf(half.player2) + 6.02f) < 0.01f);
        const auto end = crossfaderGains(-1.0f, CrossfaderCurve::Linear);
        QCOMPARE(end.player1, 1.0f);
        QCOMPARE(end.player2, 0.0f);
        const auto other = crossfaderGains(1.0f, CrossfaderCurve::Linear);
        QCOMPARE(other.player1, 0.0f);
        QCOMPARE(other.player2, 1.0f);
    }

    void crossfaderSmoothAndFastCut()
    {
        // Suave: cai devagar no início (acima do linear no meio).
        QVERIFY(crossfaderGains(-0.5f, CrossfaderCurve::Smooth).player2 > 0.5f);
        QVERIFY(crossfaderGains(-0.1f, CrossfaderCurve::Smooth).player2 > 0.98f);
        // Corte rápido: mudo a partir de 20% do curso.
        QCOMPARE(crossfaderGains(-0.2f, CrossfaderCurve::FastCut).player2, 0.0f);
        QCOMPARE(crossfaderGains(-0.5f, CrossfaderCurve::FastCut).player2, 0.0f);
        QVERIFY(crossfaderGains(-0.1f, CrossfaderCurve::FastCut).player2 > 0.4f);
    }

    void smoothedGainRamp()
    {
        SmoothedGain g;
        g.reset(0.0f);
        g.setTarget(1.0f, 100);
        float v = 0.0f;
        for (int i = 0; i < 50; ++i)
            v = g.next();
        QVERIFY(std::fabs(v - 0.5f) < 1e-4f);
        for (int i = 0; i < 50; ++i)
            v = g.next();
        QCOMPARE(v, 1.0f);
        QVERIFY(!g.ramping());
        QCOMPARE(g.next(), 1.0f);
    }

    void dbConversions()
    {
        QVERIFY(std::fabs(dbToGain(-6.0206f) - 0.5f) < 1e-4f);
        QCOMPARE(dbToGain(-200.0f), 0.0f);
        QVERIFY(std::fabs(gainToDb(1.0f)) < 1e-6f);
    }
};

QTEST_GUILESS_MAIN(TestCurves)
#include "tst_curves.moc"
