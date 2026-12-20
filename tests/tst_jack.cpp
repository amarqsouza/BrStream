// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Backend JACK de verdade (pipewire-jack): rodar com `pw-jack`. As portas NÃO são
// ligadas às caixas (nada toca no estúdio). Confere ciclos, xruns, underruns,
// placas listadas e a reconexão do watchdog.
#include <QtTest>

#include <algorithm>
#include <cmath>

#include "TestUtil.h"
#include "automation/Playout.h"
#include "decode/TrackStream.h"
#include "engine/AudioEngine.h"
#include "engine/JackBackend.h"

using namespace brs;
using namespace brs::test;

class TestJack : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void realTimePlayback()
    {
        AudioEngine engine;
        JackBackend jack(QStringLiteral("brstream-test"));
        jack.setAutoConnect(false); // silêncio no estúdio
        if (!jack.start(&engine))
            QSKIP(qPrintable(QStringLiteral("JACK indisponível (rode com pw-jack): %1").arg(jack.errorString())));
        qInfo("JACK: %d Hz, %d quadros por ciclo", jack.sampleRate(), jack.periodFrames());
        const auto devices = jack.playbackDevices();
        for (const auto &d : devices)
            qInfo("placa: %s (%d portas)", qPrintable(d.name), int(d.ports.size()));
        QVERIFY(!devices.isEmpty());

        Playout playout(engine, nullptr);
        for (int i = 0; i < 4; ++i) {
            QueueEntry e;
            e.title = QString::number(i);
            e.decoder = toneTrack(220.0 * (i + 1), 1500, 0.2f);
            playout.player(0).append(e);
        }
        playout.player(0).play();
        const uint64_t c0 = engine.cycles();
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 5000) {
            playout.poll();
            QTest::qWait(20);
        }
        engine.updateSnapshot();
        const EngineSnapshot &s = engine.snapshot();
        const double expected = 5.0 * jack.sampleRate() / jack.periodFrames();
        qInfo("ciclos: %llu (esperado ~%.0f), xruns: %llu, underruns: %llu, CPU do motor: %.1f%%",
              (unsigned long long)(engine.cycles() - c0), expected, (unsigned long long)jack.xruns(),
              (unsigned long long)s.underruns, s.cpuLoad * 100.0);
        QVERIFY(double(engine.cycles() - c0) > expected * 0.8);
        QCOMPARE(s.underruns, uint64_t(0));
        QVERIFY(jack.xruns() <= 2);
        QVERIFY(s.cpuLoad < 0.5f);

        // Placa de monitoramento: registra mon1_out e liga à primeira placa.
        QVERIFY(jack.assignMonitor(0, devices.first().id));
        QVERIFY(jack.assignMonitor(0, QString())); // e desliga

        // Entrada do microfone: lista só as entradas físicas e liga a escolhida a
        // mic_in_L/R (mono nos dois lados). Só o mic é ligado: as saídas seguem
        // soltas, nada toca no estúdio.
        const auto inputs = jack.captureDevices();
        for (const auto &d : inputs) {
            qInfo("entrada: %s (%d portas)", qPrintable(d.name), int(d.ports.size()));
            for (const auto &o : devices)
                for (const auto &p : d.ports)
                    QVERIFY2(!o.ports.contains(p), qPrintable(p)); // nenhuma porta de saída na lista
        }
        if (inputs.isEmpty()) {
            qInfo("sem entrada física: o teste do mic fica de fora");
        } else {
            jack.setAutoConnect(true);
            const AudioDevice &mic = inputs.first();
            QVERIFY(jack.setInputDevice(AudioInput::Mic, mic.id));
            const QStringList conn = jack.inputConnections(AudioInput::Mic);
            qInfo("mic ligado: %s", qPrintable(conn.join(QLatin1String(", "))));
            QCOMPARE(conn.size(), 2);
            QCOMPARE(conn[0], QStringLiteral("L<") + mic.ports.value(0));
            QCOMPARE(conn[1], QStringLiteral("R<") + mic.ports.value(std::min<int>(1, int(mic.ports.size()) - 1)));
            QVERIFY(jack.setInputDevice(AudioInput::Mic, mic.id)); // de novo: nada muda
            QCOMPARE(jack.inputConnections(AudioInput::Mic), conn);
            // O som da entrada chega ao VU do mic (o ruído de fundo basta; só informa,
            // porque um microfone mudo no hardware dá zero de verdade).
            QTest::qWait(500);
            engine.updateSnapshot();
            const float pk = std::max(engine.snapshot().micInput.peak[0], engine.snapshot().micInput.peak[1]);
            qInfo("VU do mic com a entrada ligada: pico %.6f (%.1f dBFS)", double(pk), pk > 0 ? 20.0 * std::log10(double(pk)) : -999.0);
            QVERIFY(!jack.setInputDevice(AudioInput::Mic, QStringLiteral("entrada que não existe")));
            QVERIFY(jack.inputConnections(AudioInput::Mic).isEmpty());
            QVERIFY(jack.setInputDevice(AudioInput::Mic, mic.id));
            QVERIFY(jack.setInputDevice(AudioInput::Mic, QString())); // desliga
            QVERIFY(jack.inputConnections(AudioInput::Mic).isEmpty());
            // A linha usa a mesma lógica, nas portas line_in.
            const AudioDevice &lineDev = inputs.last();
            QVERIFY(jack.setInputDevice(AudioInput::Line, lineDev.id));
            const QStringList lc = jack.inputConnections(AudioInput::Line);
            qInfo("linha ligada: %s", qPrintable(lc.join(QLatin1String(", "))));
            QCOMPARE(lc.size(), 2);
            QCOMPARE(lc[0], QStringLiteral("L<") + lineDev.ports.value(0));
            QVERIFY(jack.inputConnections(AudioInput::Mic).isEmpty()); // o mic não foi tocado
            QVERIFY(jack.setInputDevice(AudioInput::Line, QString()));
            QVERIFY(jack.inputConnections(AudioInput::Line).isEmpty());
            jack.setAutoConnect(false);
        }

        // Reconexão (watchdog): fechar e abrir de novo retoma de onde estava.
        const int64_t pos = s.decks[0][s.currentDeck[0]].positionFrames;
        jack.stop();
        QVERIFY(jack.start(&engine));
        QTest::qWait(300);
        playout.poll();
        engine.updateSnapshot();
        QVERIFY(engine.snapshot().decks[0][engine.snapshot().currentDeck[0]].positionFrames >= pos);
        jack.stop();
    }
};

QTEST_GUILESS_MAIN(TestJack)
#include "tst_jack.moc"
