// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Aceite da Fase 2 (seção 16): locutor operando ao vivo por BRS_LIVE_MINUTES
// (padrão 120) — microfone abrindo e fechando com ducking, quadro de vinhetas,
// fila manual (soltar faixas, arrastar, remover, pular) e BG no Player 2 — com o
// Auto DJ desligado. Transmite em MP3 e AAC ao mesmo tempo, com um ouvinte em
// cada um. Depois o Auto DJ é religado e tem de retomar sozinho, sem silêncio.
#include <QtTest>

#include <QRandomGenerator>
#include <QStandardPaths>

#include "IcecastFixture.h"
#include "app/Station.h"
#include "decode/TrackStream.h"
#include "media/DefaultMedia.h"

using namespace brs;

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

class TestLive : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void livePresenterThenAutoDj()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("icecast2")).isEmpty())
            QSKIP("icecast2 não instalado");
        const int minutes = qEnvironmentVariableIsSet("BRS_LIVE_MINUTES") ? qEnvironmentVariableIntValue("BRS_LIVE_MINUTES") : 120;
        TrackStream::setPollIntervalMicros(5000);

        // As mesmas músicas de teste do fluxo (cache em build/testdata/flow).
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
        s.settings().setValue(QStringLiteral("audio/auto_connect"), false); // nada nas caixas do estúdio
        s.settings().setValue(QStringLiteral("audio/confirm_on_air"), false);
        QString err;
        QString backend = QStringLiteral("jack");
        if (!s.startAudio(backend, &err)) {
            qInfo("JACK indisponível (%s): usando o backend nulo", qPrintable(err));
            backend = QStringLiteral("null");
            QVERIFY(s.startAudio(backend, &err));
        }
        qInfo("backend: %s, ao vivo: %d min", qPrintable(backend), minutes);

        CategoryRecord cat;
        cat.name = QStringLiteral("Músicas");
        s.library().addCategory(cat);
        s.importer().importFiles(music, cat.id);
        QVERIFY(s.importer().waitForIdle(120000));
        Clockwheel cw;
        cw.name = QStringLiteral("Programação");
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
        s.setPlayerOutput(1, QStringLiteral("main_stream"), true);
        s.setDuckEnabled(true);
        s.setStopOtherOnStart(1, false, 2000);
        std::vector<SfxPage> pages = SfxBoard::defaultPages();
        pages[0].buttons[0].path = jingle;
        pages[0].buttons[0].label = QStringLiteral("Vinheta");
        s.sfx().setPages(pages);

        // Dois encoders (MP3 e AAC) e um ouvinte em cada.
        ServerConfig cfg;
        cfg.host = QStringLiteral("127.0.0.1");
        cfg.port = ice.port;
        cfg.mount = QStringLiteral("/live");
        cfg.password = ice.password;
        cfg.bitrateKbps = 128;
        QVERIFY(s.startStream(cfg, &err));
        ServerConfig aac = cfg;
        aac.mount = QStringLiteral("/live-aac");
        aac.bitrateKbps = 96;
        const int64_t aacId = s.startAdhocEncoder(QStringLiteral("aac"), aac, &err);
        QVERIFY2(aacId != 0, qPrintable(err));
        const int64_t mp3Id = -1;

        auto pump = [&](int ms) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms) {
                s.tick();
                QTest::qWait(15);
            }
        };
        int64_t maxSilentFrames = 0;
        std::function<void()> onPump;
        // Diagnóstico: as últimas ações e mensagens, para o caso de o player parar.
        QStringList trail;
        auto note = [&](const QString &what) {
            trail << QStringLiteral("%1 %2 (fila %3, tocando %4)")
                         .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz")), what)
                         .arg(s.player(0).pendingTracks())
                         .arg(s.player(0).isPlaying());
            if (trail.size() > 40)
                trail.removeFirst();
        };
        connect(&s, &Station::message, this, [&](const QString &lvl, const QString &m) {
            if (lvl != QLatin1String("info"))
                note(QStringLiteral("[%1] %2").arg(lvl, m));
        });
        connect(&s, &Station::trackStarted, this, [&](int p, const QueueEntry &e) {
            if (p == 0)
                note(QStringLiteral("começou %1").arg(e.title));
        });
        connect(&s, &Station::playerIdle, this, [&](int p) {
            if (p == 0)
                note(QStringLiteral("player 1 parado"));
        });
        auto pumpWatch = [&](int ms) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms) {
                pump(250);
                maxSilentFrames = std::max(maxSilentFrames, s.snapshot().streamSilentFrames);
                if (onPump)
                    onPump();
            }
        };

        // Começa no Auto DJ.
        s.setAutoDjEnabled(true);
        pump(5000);
        QVERIFY(s.player(0).isPlaying());
        QCOMPARE(s.encoderStats(mp3Id).state, StreamOutput::State::Connected);
        QCOMPARE(s.encoderStats(aacId).state, StreamOutput::State::Connected);
        Listener lmp3(ice.port, cfg.mount), laac(ice.port, aac.mount);
        pumpWatch(20000);

        // ---- Ao vivo: o locutor assume (Auto DJ desligado). ----
        s.setAutoDjEnabled(false);
        QRandomGenerator rng(2026);
        QElapsedTimer run;
        run.start();
        const qint64 total = qint64(minutes) * 60000;
        int talks = 0, jingles = 0, drops = 0, moves = 0, removes = 0, skips = 0, beds = 0, eagerSkips = 0;
        // Às vezes o locutor pula logo depois de uma troca automática (ainda no crossfade).
        QElapsedTimer sinceStart;
        bool eagerArmed = false;
        auto eagerConn = connect(&s, &Station::trackStarted, this, [&](int p, const QueueEntry &) {
            if (p == 0 && rng.bounded(3) == 0) {
                eagerArmed = true;
                sinceStart.start();
            }
        });
        float deepestDuck = 1.0f;
        qint64 lastMp3 = 0, lastAac = 0, worstMp3 = INT64_MAX, worstAac = INT64_MAX;
        QElapsedTimer window;
        window.start();
        auto keepQueue = [&] {
            // Fila manual: o locutor solta faixas da biblioteca (no fim ou no meio).
            QueueManager &q = s.player(0);
            while (q.pendingTracks() < 3) {
                const int pos = q.entries().size() > 1 && rng.bounded(2) ? 1 : -1;
                s.dropOnQueue(0, {music[int(rng.bounded(music.size()))]}, pos);
                ++drops;
                note(QStringLiteral("soltou faixa"));
            }
        };
        onPump = [&] {
            // O locutor mantém a fila abastecida o tempo todo.
            if (s.player(0).pendingTracks() < 3)
                keepQueue();
            if (eagerArmed && sinceStart.elapsed() >= 1000) {
                eagerArmed = false;
                if (s.player(0).pendingTracks() >= 2) {
                    note(QStringLiteral("pulo logo após a troca"));
                    s.player(0).next();
                    ++eagerSkips;
                }
            }
        };
        while (run.elapsed() < total) {
            keepQueue();
            QueueManager &q = s.player(0);
            // Mexe na fila: arrasta o último para cima ou remove um item que ainda não carregou.
            const auto &ents = q.entries();
            if (ents.size() >= 3) {
                const uint64_t last = ents.back().id;
                if (rng.bounded(3) == 0 && !q.isPinned(last) && !q.isLoaded(last)) {
                    q.remove(last);
                    ++removes;
                } else if (!q.isPinned(last)) {
                    q.moveMany({last}, 1);
                    ++moves;
                }
            }
            keepQueue();
            // Fala com o BG às vezes no Player 2.
            const bool bed = rng.bounded(3) == 0;
            if (bed) {
                if (s.player(1).entries().empty() && !s.player(1).isPlaying())
                    s.dropOnQueue(1, {bg}, -1, DropImportMode::Transient);
                s.player(1).play();
                ++beds;
            }
            // Abre o mic (o ducking abaixa os players), fala 8–20 s, fecha e solta a vinheta.
            s.setMicOpen(true);
            ++talks;
            const int talk = 8000 + int(rng.bounded(12000));
            QElapsedTimer tt;
            tt.start();
            while (tt.elapsed() < talk) {
                pumpWatch(500);
                deepestDuck = std::min(deepestDuck, s.snapshot().duckGain[int(Source::Player1)]);
            }
            s.setMicOpen(false);
            s.sfx().toggle(0, 0);
            ++jingles;
            if (bed)
                s.player(1).stop(1500);
            // Música rolando entre as falas; às vezes o locutor pula com crossfade.
            pumpWatch(15000 + int(rng.bounded(30000)));
            if (rng.bounded(4) == 0) {
                note(QStringLiteral("pulo"));
                q.next();
                ++skips;
            }
            if (window.elapsed() >= 30000) {
                worstMp3 = std::min(worstMp3, (lmp3.bytes - lastMp3) * 1000 / window.elapsed());
                worstAac = std::min(worstAac, (laac.bytes - lastAac) * 1000 / window.elapsed());
                lastMp3 = lmp3.bytes;
                lastAac = laac.bytes;
                window.restart();
            }
            QVERIFY2(!lmp3.dropped && !laac.dropped, "um ouvinte caiu");
            if (!s.player(0).isPlaying())
                qWarning("%s", qPrintable(QStringLiteral("rastro:\n  ") + trail.join(QStringLiteral("\n  "))));
            QVERIFY2(s.player(0).isPlaying(), "o Player 1 parou durante o ao vivo");
        }
        disconnect(eagerConn);
        onPump = nullptr;
        qInfo("ao vivo: %d falas, %d vinhetas, %d faixas soltas, %d arrastos, %d remoções, %d pulos (%d logo após a troca), "
              "%d BGs; ducking mais fundo %.2f; pior janela MP3 %lld B/s, AAC %lld B/s; faixas %d",
              talks, jingles, drops, moves, removes, skips + eagerSkips, eagerSkips, beds, double(deepestDuck), worstMp3,
              worstAac, s.tracksPlayed());
        QVERIFY(eagerSkips > 0);
        QVERIFY2(deepestDuck < 0.5f, "o ducking não abaixou a música com o mic aberto");

        // ---- O Auto DJ retoma: a fila manual que sobrou sai e o Auto DJ completa. ----
        std::vector<uint64_t> manual;
        for (const QueueEntry &e : s.player(0).entries())
            if (!s.player(0).isPinned(e.id) && !s.player(0).isLoaded(e.id))
                manual.push_back(e.id);
        s.player(0).removeMany(manual);
        s.setAutoDjEnabled(true);
        QElapsedTimer resume;
        resume.start();
        int autoStarted = 0;
        connect(&s, &Station::trackStarted, this, [&](int p, const QueueEntry &e) {
            if (p == 0 && e.addedBy == QLatin1String("auto"))
                ++autoStarted;
        });
        QVERIFY(QTest::qWaitFor(
            [&] {
                s.tick();
                int autoItems = 0;
                for (const QueueEntry &e : s.player(0).entries())
                    autoItems += e.addedBy == QLatin1String("auto");
                return autoItems >= 2;
            },
            15000));
        qInfo("Auto DJ completou a fila em %lld ms", resume.elapsed());
        // Três minutos de Auto DJ sozinho: pelo menos duas faixas dele entram no ar.
        pumpWatch(180000);
        QVERIFY2(autoStarted >= 2, qPrintable(QString::number(autoStarted)));

        const double maxSilent = double(maxSilentFrames) / std::max(1, s.snapshot().sampleRate);
        const auto mp3 = s.encoderStats(mp3Id), aacSt = s.encoderStats(aacId);
        qInfo("faixas do Auto DJ depois: %d; maior silêncio %.2f s; underruns %llu; xruns %llu; conexões MP3 %d, AAC %d; "
              "reinícios do encoder AAC %d",
              autoStarted, maxSilent, (unsigned long long)s.snapshot().underruns, (unsigned long long)s.xruns(), mp3.connects,
              aacSt.connects, aacSt.encoderRestarts);
        QVERIFY2(maxSilent <= 1.0, qPrintable(QString::number(maxSilent)));
        QCOMPARE(s.snapshot().underruns, uint64_t(0));
        QCOMPARE(mp3.connects, 1);
        QCOMPARE(aacSt.connects, 1);
        QCOMPARE(aacSt.encoderRestarts, 0);
        QVERIFY2(worstMp3 >= 12800, qPrintable(QString::number(worstMp3)));
        QVERIFY2(worstAac >= 9600, qPrintable(QString::number(worstAac)));
        QVERIFY(!lmp3.dropped && !laac.dropped);
        s.stopAllEncoders();
        s.stopAudio();
    }
};

QTEST_MAIN(TestLive)
#include "tst_live.moc"
