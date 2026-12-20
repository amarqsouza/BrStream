// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Aceite do fluxo contínuo (seção 16, Fase 1): Auto DJ, passagens entre players,
// crossfader, mic, vinhetas e trocas de saída na hora, por BRS_FLOW_MINUTES
// (padrão 120). O Icecast não pode registrar desconexão do source e um ouvinte
// conectado o tempo todo não pode cair nem ficar sem dados. Depois: com tudo
// parado, o stream segue em silêncio pela tolerância, desconecta e reconecta
// sozinho ao dar play.
#include <QtTest>

#include <QRandomGenerator>
#include <QStandardPaths>

#include "IcecastFixture.h"
#include "app/Station.h"
#include "decode/TrackStream.h"
#include "media/DefaultMedia.h"

using namespace brs;
using namespace std::chrono_literals;

namespace {

bool makeTrack(const QString &path, int seconds, int hz, const QString &title, const QString &artist)
{
    if (QFileInfo::exists(path))
        return true;
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QString e = QStringLiteral("if(between(t,0.3,%1),0.25*sin(2*PI*%2*t)+0.1*sin(2*PI*%3*t),0)")
                          .arg(seconds - 0.4)
                          .arg(hz)
                          .arg(hz * 3 / 2);
    QProcess p;
    p.start(QStringLiteral("ffmpeg"),
            {QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"), QStringLiteral("-y"),
             QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
             QStringLiteral("aevalsrc='%1|%1':s=44100:d=%2").arg(e).arg(seconds), QStringLiteral("-c:a"),
             QStringLiteral("libmp3lame"), QStringLiteral("-b:a"), QStringLiteral("160k"), QStringLiteral("-metadata"),
             QStringLiteral("title=") + title, QStringLiteral("-metadata"), QStringLiteral("artist=") + artist, path});
    p.waitForFinished(60000);
    return p.exitCode() == 0;
}

} // namespace

class TestFlow : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void continuousFlow()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("icecast2")).isEmpty())
            QSKIP("icecast2 não instalado");
        const int minutes = qEnvironmentVariableIsSet("BRS_FLOW_MINUTES") ? qEnvironmentVariableIntValue("BRS_FLOW_MINUTES") : 120;
        TrackStream::setPollIntervalMicros(5000);

        // Músicas de teste (cache em build/testdata/flow).
        const QString data = qEnvironmentVariable("BRS_TEST_DATA", QDir::tempPath()) + QStringLiteral("/flow");
        QStringList music;
        for (int i = 0; i < 16; ++i) {
            const QString f = data + QStringLiteral("/m%1.mp3").arg(i, 2, 10, QLatin1Char('0'));
            QVERIFY(makeTrack(f, 45 + (i * 7) % 35, 180 + i * 37, QStringLiteral("Música %1").arg(i),
                              QStringLiteral("Artista %1").arg(i)));
            music << f;
        }
        const QString bg = data + QStringLiteral("/bg.mp3");
        const QString jingle = data + QStringLiteral("/vinheta.mp3");
        QVERIFY(makeTrack(bg, 20, 110, QStringLiteral("BG"), QString()));
        QVERIFY(makeTrack(jingle, 3, 990, QStringLiteral("Vinheta"), QString()));

        Icecast ice;
        QVERIFY(ice.start());
        QTemporaryDir dir;
        StationPaths paths;
        paths.dataDir = dir.filePath(QStringLiteral("data"));
        paths.dbPath = paths.dataDir + QStringLiteral("/b.db");
        paths.cacheDir = dir.filePath(QStringLiteral("cache"));
        paths.settingsFile = dir.filePath(QStringLiteral("b.conf"));
        DefaultMedia media;
        Station s(media, paths);
        QVERIFY(s.open());
        s.settings().setValue(QStringLiteral("audio/auto_connect"), false); // nada nas caixas
        s.settings().setValue(QStringLiteral("audio/confirm_on_air"), false);
        QString err;
        QString backend = QStringLiteral("jack");
        if (!s.startAudio(backend, &err)) {
            qInfo("JACK indisponível (%s): usando o backend nulo", qPrintable(err));
            backend = QStringLiteral("null");
            QVERIFY(s.startAudio(backend, &err));
        }
        qInfo("backend: %s, duração: %d min", qPrintable(backend), minutes);

        // Biblioteca e Auto DJ no Player 1 (sem regras: poucas faixas de teste).
        CategoryRecord cat;
        cat.name = QStringLiteral("Teste");
        s.library().addCategory(cat);
        s.importer().importFiles(music, cat.id);
        QVERIFY(s.importer().waitForIdle(120000));
        Clockwheel cw;
        cw.name = QStringLiteral("Fluxo");
        ClockSlot slot;
        slot.categoryId = cat.id;
        slot.method = SelectionMethod::Random;
        SeparationRules none;
        none.enforce = false;
        slot.rules = none;
        cw.slots = {slot};
        s.clockwheels().save(cw);
        s.library().setSetting(QStringLiteral("autodj.default_clockwheel"), qlonglong(cw.id));
        s.setAutoDjPlayer(0);
        s.setPlayerOutput(0, QStringLiteral("main_stream"), true);
        // Player 2: BG em loop, entra e sai do ar.
        s.setLoopMode(1, LoopMode::Track);
        s.setStopOtherOnStart(1, false, 2000);
        // Vinheta no quadro.
        std::vector<SfxPage> pages = SfxBoard::defaultPages();
        pages[0].buttons[0].path = jingle;
        pages[0].buttons[0].label = QStringLiteral("Vinheta");
        s.sfx().setPages(pages);

        ServerConfig cfg;
        cfg.host = QStringLiteral("127.0.0.1");
        cfg.port = ice.port;
        cfg.mount = QStringLiteral("/flow");
        cfg.password = ice.password;
        cfg.bitrateKbps = 128;
        s.setStandbyTolerance(20); // fase final: 20 s de tolerância
        s.setAutoDjEnabled(true);
        QVERIFY(s.startStream(cfg, &err));

        auto pump = [&](int ms) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms) {
                s.tick();
                QTest::qWait(15);
            }
        };
        pump(4000);
        QCOMPARE(s.streamStats().state, StreamOutput::State::Connected);
        Listener listener(ice.port, cfg.mount);

        // Ações aleatórias na hora, a cada ~6 s.
        QRandomGenerator rng(4242);
        QElapsedTimer run;
        run.start();
        qint64 lastBytes = 0, worstWindow = INT64_MAX;
        int actions = 0;
        QElapsedTimer window;
        window.start();
        int64_t maxSilentFrames = 0;
        const qint64 total = qint64(minutes) * 60000;
        while (run.elapsed() < total) {
            pump(6000);
            maxSilentFrames = std::max(maxSilentFrames, s.snapshot().streamSilentFrames);
            switch (rng.bounded(7)) {
            case 0: // passagem: P2 (BG) entra e sai do ar
                if (s.player(1).entries().empty() && !s.player(1).isPlaying())
                    s.dropOnQueue(1, {bg}, -1, DropImportMode::Transient);
                if (s.player(1).isPlaying())
                    s.player(1).stop(1500);
                else
                    s.player(1).play();
                break;
            case 1: s.setCrossfader(float(rng.bounded(200) - 100) / 100.0f, 300); break;
            case 2: s.setMicOpen(!s.micOpen()); break;
            case 3: { // troca de saída do Player 2 na hora
                static const char *outs[] = {"main", "main_stream", "stream", "none"};
                s.setPlayerOutput(1, QString::fromLatin1(outs[rng.bounded(4)]), true);
                break;
            }
            case 4: s.sfx().toggle(0, 0); break;
            case 5: s.player(0).next(); break; // crossfade manual
            case 6: s.setCrossfader(0.0f, 200); break;
            }
            ++actions;
            if (window.elapsed() >= 30000) {
                // Ouvinte recebeu pelo menos 80% de 128 kbps na janela.
                const qint64 got = listener.bytes - lastBytes;
                worstWindow = std::min(worstWindow, got * 1000 / window.elapsed());
                lastBytes = listener.bytes;
                window.restart();
            }
            QVERIFY2(!listener.dropped, "o ouvinte caiu");
        }
        const auto st = s.streamStats();
        qInfo("%d ações em %d min; ouvinte: %lld bytes, pior janela %lld B/s; conexões: %d; faixas: %d; "
              "maior silêncio %.2f s; underruns %llu; xruns %llu",
              actions, minutes, listener.bytes, worstWindow, st.connects, s.tracksPlayed(),
              double(maxSilentFrames) / std::max(1, s.snapshot().sampleRate), (unsigned long long)s.snapshot().underruns,
              (unsigned long long)s.xruns());
        QCOMPARE(st.connects, 1);
        QVERIFY(!ice.errorLog().contains(QStringLiteral("exiting")));
        QVERIFY2(worstWindow >= 12800, qPrintable(QString::number(worstWindow)));
        QCOMPARE(s.snapshot().underruns, uint64_t(0));

        // Tudo parado: silêncio pela tolerância, depois "em espera", e volta ao dar play.
        s.setAutoDjEnabled(false);
        s.setMicOpen(false);
        s.sfx().stopAll();
        s.player(0).stop();
        s.player(1).stop();
        s.player(0).clear();
        pump(8000);
        QCOMPARE(s.streamStats().state, StreamOutput::State::Connected); // ainda na tolerância
        pump(20000);
        QCOMPARE(s.streamStats().state, StreamOutput::State::Standby);
        QVERIFY(ice.errorLog().contains(QStringLiteral("exiting"))); // desconectou de forma limpa
        s.dropOnQueue(0, {music[0]}, -1, DropImportMode::Transient);
        s.player(0).play();
        QElapsedTimer back;
        back.start();
        while (s.streamStats().state != StreamOutput::State::Connected && back.elapsed() < 10000)
            pump(100);
        QCOMPARE(s.streamStats().state, StreamOutput::State::Connected);
        QCOMPARE(s.streamStats().connects, 2);
        qInfo("reconectou %lld ms depois do play", back.elapsed());
        s.stopStream();
        s.stopAudio();
    }
};

QTEST_MAIN(TestFlow)
#include "tst_flow.moc"
