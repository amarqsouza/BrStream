// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>

#include <vector>

#include "decode/AudioDecoder.h"
#include "dsp/LoudnessAnalyzer.h"
#include "dsp/SilenceDetector.h"

using namespace brs;

class TestSilence : public QObject {
    Q_OBJECT

    static SilenceDetector run(AudioDecoder &dec, int rate)
    {
        SilenceDetector det(rate);
        dec.open(rate);
        std::vector<float> buf(4096 * 2);
        int n;
        while ((n = dec.decode(buf.data(), 4096)) > 0)
            det.process(buf.data(), n);
        det.finish();
        return det;
    }

private Q_SLOTS:
    void headAndTail()
    {
        // 1,5 s de silêncio no início e 2 s no fim, 10 s no total.
        ToneDecoder dec(440.0, 10000, 0.5f, 1500, 2000);
        SilenceDetector det = run(dec, 48000);
        QCOMPARE(det.totalFrames(), int64_t(480000));
        // Precisão de um bloco (10 ms).
        QVERIFY(std::abs(det.firstSoundFrame() - 72000) <= 480);
        QVERIFY(std::abs(det.soundEndFrame() - 384000) <= 480);
        QVERIFY(det.peak() > 0.49f);
    }

    void allSilence()
    {
        ToneDecoder dec(440.0, 1000, 0.0f);
        SilenceDetector det = run(dec, 44100);
        QCOMPARE(det.firstSoundFrame(), int64_t(-1));
        QCOMPARE(det.soundEndFrame(), int64_t(-1));
    }

    void quietButAboveThreshold()
    {
        // -40 dBFS está acima do limiar padrão de -45 dBFS.
        ToneDecoder dec(440.0, 1000, 0.01f);
        SilenceDetector det = run(dec, 48000);
        QCOMPARE(det.firstSoundFrame(), int64_t(0));
        QVERIFY(det.soundEndFrame() >= 47520);
    }

    // BS.1770: seno de 1 kHz a -20 dBFS nos dois canais = -20 LUFS.
    void loudnessReference()
    {
        for (int rate : {22050, 44100, 48000}) {
            ToneDecoder dec(1000.0, 10000, 0.1f);
            dec.open(rate);
            LoudnessAnalyzer la(rate);
            std::vector<float> buf(4096 * 2);
            int n;
            while ((n = dec.decode(buf.data(), 4096)) > 0)
                la.process(buf.data(), n);
            QVERIFY2(std::fabs(la.integratedLufs() + 20.0) < 0.15, qPrintable(QString::number(la.integratedLufs())));
        }
        // Silêncio fica abaixo do gate absoluto.
        ToneDecoder quiet(1000.0, 3000, 0.0f);
        quiet.open(48000);
        LoudnessAnalyzer la(48000);
        std::vector<float> buf(4096 * 2);
        int n;
        while ((n = quiet.decode(buf.data(), 4096)) > 0)
            la.process(buf.data(), n);
        QVERIFY(la.integratedLufs() < -70.0);
    }

    void tailEnergy()
    {
        ToneDecoder dec(440.0, 5000, 0.5f);
        SilenceDetector det = run(dec, 48000);
        // RMS de um seno de amplitude 0,5 ≈ 0,354.
        QVERIFY(std::fabs(det.tailRms(3.0) - 0.3536f) < 0.01f);
    }
};

QTEST_GUILESS_MAIN(TestSilence)
#include "tst_silence.moc"
