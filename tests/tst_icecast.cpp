// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Encoder MP3 → Icecast local (instância própria em 127.0.0.1): metadados,
// ouvinte contínuo durante as transições e reconexão após reiniciar o servidor.
#include <QtTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <csignal>

#include "IcecastFixture.h"
#include "TestUtil.h"
#include "automation/Playout.h"
#include "decode/TrackStream.h"
#include "encode/LameEncoder.h"
#include "engine/AudioBackend.h"
#include "engine/AudioEngine.h"
#include "stream/ShoutSink.h"
#include "stream/StreamOutput.h"

using namespace brs;
using namespace brs::test;

namespace {

} // namespace

class TestIcecast : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void streamMetadataAndReconnect()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("icecast2")).isEmpty())
            QSKIP("icecast2 não instalado");
        TrackStream::setPollIntervalMicros(2000);
        // Regressão: com o SIGPIPE no padrão, a queda do servidor não pode matar o processo.
        std::signal(SIGPIPE, SIG_DFL);
        Icecast ice;
        QVERIFY2(ice.start(), qPrintable(ice.proc.readAll()));

        AudioEngine engine;
        NullBackend backend(NullBackend::Mode::Realtime, 48000, 1024);
        backend.start(&engine);
        Playout playout(engine, nullptr);
        Command xf;
        xf.type = CommandType::SetCrossfade;
        xf.a = 48000; // 1 s
        xf.curveA = uint8_t(FadeCurve::Log);
        xf.curveB = uint8_t(FadeCurve::Linear);
        engine.post(xf);

        ServerConfig cfg;
        cfg.host = QStringLiteral("127.0.0.1");
        cfg.port = ice.port;
        cfg.mount = QStringLiteral("/live");
        cfg.password = ice.password;
        cfg.name = QStringLiteral("BrStream teste");
        cfg.bitrateKbps = 128;
        StreamOutput out(engine, std::make_unique<LameEncoder>(), std::make_unique<ShoutSink>(cfg, 48000, 2), 128);
        out.setBackoff({1});
        out.setStandbyTolerance(std::chrono::milliseconds(-1));

        QueueManager &q = playout.player(0);
        QStringList titles;
        q.onTrackStarted = [&](const QueueEntry &e) {
            const QString meta = e.artist + QStringLiteral(" - ") + e.title;
            titles << meta;
            out.setMetadata(meta);
        };
        for (int i = 0; i < 6; ++i) {
            QueueEntry e;
            e.artist = QStringLiteral("Artista %1").arg(i);
            e.title = QStringLiteral("Canção nº %1").arg(i);
            e.decoder = toneTrack(220.0 + 110.0 * i, 3000, 0.4f, 100, 100);
            q.append(e);
        }
        QVERIFY(out.start());
        q.play();

        auto pump = [&](int ms) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms) {
                playout.poll();
                QTest::qWait(10);
            }
        };
        pump(1500);
        QCOMPARE(out.stats().state, StreamOutput::State::Connected);

        // Ouvinte conectado durante todas as transições.
        Listener listener(ice.port, cfg.mount);
        pump(9000);
        QVERIFY(!listener.dropped);
        // 9 s a 128 kbps ≈ 144 KB (mais o burst inicial).
        QVERIFY2(listener.bytes > 120000, qPrintable(QString::number(listener.bytes)));
        QVERIFY(titles.size() >= 4);
        QCOMPARE(out.stats().connects, 1);

        // Metadados no servidor = faixa atual.
        const QJsonObject src = sourceObject(statusJson(ice.port));
        QCOMPARE(src.value(QStringLiteral("title")).toString(), titles.last());
        QCOMPARE(src.value(QStringLiteral("server_name")).toString(), QStringLiteral("BrStream teste"));
        QVERIFY(!ice.errorLog().contains(QStringLiteral("Source exiting")));

        // Reinicia o Icecast: o encoder reconecta sozinho.
        ice.stop();
        pump(1500);
        QVERIFY(out.stats().state != StreamOutput::State::Connected);
        QVERIFY(ice.start());
        for (int i = 0; i < 60 && out.stats().state != StreamOutput::State::Connected; ++i)
            pump(100);
        QCOMPARE(out.stats().state, StreamOutput::State::Connected);
        QCOMPARE(out.stats().connects, 2);
        pump(1000);
        // O título atual foi reenviado após a reconexão.
        QCOMPARE(sourceObject(statusJson(ice.port)).value(QStringLiteral("title")).toString(), titles.last());

        out.stop();
        backend.stop();
    }
};

QTEST_GUILESS_MAIN(TestIcecast)
#include "tst_icecast.moc"
