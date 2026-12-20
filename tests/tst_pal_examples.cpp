// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Aceite da Fase 3: os scripts de referência (scripts/examples) rodam na
// estação de verdade. O único ajuste é o das constantes de horário, trocadas
// por "daqui a 1 segundo" para o teste não esperar a hora cheia.
#include <QtTest>

#include "UiRig.h"
#include "app/ScriptHost.h"
#include "automation/PlaylistIO.h"
#include "decode/TrackStream.h"
#include "pal/PalAst.h"

using namespace brs;
using namespace brs::test;
using State = pal::PalRuntime::State;

namespace {

QString examplesDir() { return qEnvironmentVariable("BRS_SOURCE_DIR") + QStringLiteral("/scripts/examples"); }

QString example(const QString &name, const QList<QPair<QString, QString>> &changes = {})
{
    QFile f(examplesDir() + QLatin1Char('/') + name);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QString s = QString::fromUtf8(f.readAll());
    for (const auto &[from, to] : changes) {
        if (!s.contains(from))
            qWarning("ajuste não encontrado em %s: %s", qPrintable(name), qPrintable(from));
        s.replace(from, to);
    }
    return s;
}

struct World {
    UiRig rig{false};
    Station &s = *rig.station;
    QStringList log;
    QStringList started;
    World()
    {
        QObject::connect(&s.scripts(), &ScriptHost::output, &s, [this](const QString &, const QString &l) { log << l; });
        QObject::connect(&s, &Station::message, &s, [](const QString &lvl, const QString &m) {
            if (lvl != QLatin1String("info"))
                qInfo("estação [%s] %s", qPrintable(lvl), qPrintable(m));
        });
        QObject::connect(&s, &Station::trackStarted, &s, [this](int p, const QueueEntry &e) {
            if (p == 0)
                started << e.title;
        });
    }
    int64_t category(const QString &name, int n, int ms, const QString &prefix)
    {
        CategoryRecord c;
        c.name = name;
        s.library().addCategory(c);
        for (int i = 0; i < n; ++i) {
            TrackRecord t;
            t.path = rig.wav(QStringLiteral("%1/%2.wav").arg(name).arg(i), 300 + i * 40, ms, 0.3f);
            t.title = QStringLiteral("%1 %2").arg(prefix).arg(i + 1);
            t.artist = QStringLiteral("Artista %1 %2").arg(prefix).arg(i + 1);
            t.durationMs = t.cueOutMs = ms;
            s.library().addOrUpdateTrack(t);
            s.library().addToCategory(t.id, c.id);
        }
        return c.id;
    }
    int run(const QString &src)
    {
        QString err;
        const int id = s.scripts().runSource(QStringLiteral("ref"), src, &err);
        if (!id)
            qWarning("%s", qPrintable(err));
        return id;
    }
    bool stopAndCheck(int id)
    {
        const State st = s.scripts().runtime().state(id);
        if (st == State::Error)
            qWarning("erro: %s", qPrintable(s.scripts().runtime().errorText(id)));
        s.scripts().runtime().stop(id);
        return st != State::Error;
    }
};

} // namespace

class TestPalExamples : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { TrackStream::setPollIntervalMicros(2000); }

    void allParse()
    {
        const QStringList files = QDir(examplesDir()).entryList({QStringLiteral("*.pal")});
        QVERIFY(files.size() >= 8);
        for (const QString &f : files) {
            pal::ScriptError e;
            QVERIFY2(pal::parse(example(f), &e), qPrintable(QStringLiteral("%1 %2:%3 %4").arg(f).arg(e.pos.line).arg(e.pos.col).arg(e.message)));
        }
    }

    void jingleEveryThreeSongs()
    {
        World w;
        const int64_t music = w.category(QStringLiteral("Músicas"), 5, 1200, QStringLiteral("Música"));
        w.category(QStringLiteral("Vinhetas"), 2, 600, QStringLiteral("Vinheta"));
        const int id = w.run(example(QStringLiteral("vinheta-a-cada-3.pal")));
        QVERIFY(id);
        for (int i = 0; i < 4; ++i)
            w.s.queueFromCategory(0, music, SelectionMethod::InOrder, false, false);
        w.s.player(0).play();
        QVERIFY2(w.rig.waitFor([&] { return w.started.size() >= 4; }, 15000),
                 qPrintable(w.started.join(QLatin1Char(',')) + QStringLiteral(" | state %1 %2")
                                .arg(int(w.s.scripts().runtime().state(id)))
                                .arg(w.s.scripts().runtime().errorText(id))));
        // Depois da 3ª música, a próxima a tocar é a vinheta.
        QVERIFY2(w.started.value(3).startsWith(QStringLiteral("Vinheta")), qPrintable(w.started.join(QLatin1Char(','))));
        QVERIFY(w.stopAndCheck(id));
    }

    void minimumQueue()
    {
        World w;
        w.category(QStringLiteral("Músicas"), 8, 60000, QStringLiteral("Música"));
        const int id = w.run(example(QStringLiteral("fila-minima.pal")));
        QVERIFY(w.rig.waitFor([&] { return w.s.player(0).pendingTracks() >= 5; }, 3000));
        QVERIFY(w.rig.waitFor([&] { return w.s.scripts().runtime().state(id) == State::Waiting; }, 2000));
        // Tirar uma faixa: o script repõe.
        w.s.player(0).remove(w.s.player(0).entries().back().id);
        QVERIFY(w.rig.waitFor([&] { return w.s.player(0).pendingTracks() >= 5; }, 3000));
        QVERIFY(w.stopAndCheck(id));
    }

    void topOfHour()
    {
        World w;
        w.category(QStringLiteral("Hora Certa"), 1, 1500, QStringLiteral("Hora"));
        w.s.dropOnQueue(0, {w.rig.wav(QStringLiteral("longa.wav"), 440, 30000)}, -1);
        w.s.player(0).play();
        QVERIFY(w.rig.waitFor([&] { return w.s.player(0).isPlaying(); }));
        const int id = w.run(example(QStringLiteral("hora-certa.pal"), {{QStringLiteral("'XX:00:00'"), QStringLiteral("'+00:00:01'")}}));
        QVERIFY(w.rig.waitFor([&] { return w.started.contains(QStringLiteral("Hora 1")); }, 5000));
        QVERIFY(w.log.value(0).startsWith(QStringLiteral("Hora certa: ")));
        QVERIFY(w.stopAndCheck(id));
    }

    void commercialBreak()
    {
        World w;
        w.category(QStringLiteral("Comerciais"), 4, 30000, QStringLiteral("Comercial"));
        w.s.dropOnQueue(0, {w.rig.wav(QStringLiteral("m.wav"), 440, 30000)}, -1);
        const int id = w.run(example(QStringLiteral("bloco-comercial.pal"), {{QStringLiteral("'XX:30:00'"), QStringLiteral("'+00:00:01'")}}));
        QVERIFY(w.rig.waitFor([&] { return w.log.size() >= 1; }, 4000));
        QCOMPARE(w.log.value(0), QString("Bloco comercial com 3 inserções"));
        const auto &q = w.s.player(0).entries();
        QVERIFY(q.size() >= 4);
        QSet<QString> top;
        for (size_t i = 0; i < 3; ++i)
            top.insert(q[i].title);
        QCOMPARE(top.size(), 3); // três comerciais diferentes no topo
        for (const QString &t : top)
            QVERIFY(t.startsWith(QStringLiteral("Comercial")));
        QVERIFY(w.stopAndCheck(id));
    }

    void encodersOnSchedule()
    {
        World w;
        EncoderConfig e;
        e.name = QStringLiteral("E");
        e.target.host = QStringLiteral("127.0.0.1");
        w.s.saveEncoder(e);
        const int id = w.run(example(QStringLiteral("encoders-horario.pal"),
                                     {{QStringLiteral("'06:00:00'"), QStringLiteral("'+00:00:01'")},
                                      {QStringLiteral("'00:00:00'"), QStringLiteral("'+00:00:02'")}}));
        QVERIFY(w.rig.waitFor([&] { return w.s.encoderRunning(e.id); }, 3000));
        QVERIFY(w.rig.waitFor([&] { return !w.s.encoderRunning(e.id); }, 4000));
        QVERIFY(w.rig.waitFor([&] { return w.log.size() >= 2; }, 2000));
        QCOMPARE(w.log.mid(0, 2), (QStringList{"Encoders ligados", "Encoders desligados"}));
        QVERIFY(w.stopAndCheck(id));
    }

    void liveShow()
    {
        World w;
        w.s.setAutoDjEnabled(true);
        w.s.dropOnQueue(1, {w.rig.wav(QStringLiteral("abertura.wav"), 660, 20000)}, -1);
        w.s.setPlayerOutput(1, QStringLiteral("main"), true);
        const int id = w.run(example(QStringLiteral("programa-ao-vivo.pal"),
                                     {{QStringLiteral("'19:00:00'"), QStringLiteral("'+00:00:01'")},
                                      {QStringLiteral("DuracaoMin = 60"), QStringLiteral("DuracaoMin = 0.05")}}));
        QVERIFY(w.rig.waitFor([&] { return !w.s.autoDjEnabled(); }, 3000));
        QVERIFY(w.rig.waitFor([&] { return w.s.player(1).isPlaying(); }, 3000));
        QCOMPARE(w.s.playerConfig(1).output, QString("main_stream"));
        QVERIFY(w.rig.waitFor([&] { return w.s.crossfader() > 0.99f; }, 5000));
        QVERIFY(w.rig.waitFor([&] { return w.s.autoDjEnabled(); }, 6000)); // 3 s depois, o Auto DJ volta
        QVERIFY(w.rig.waitFor([&] { return w.s.crossfader() < 0.01f; }, 5000));
        QVERIFY(w.rig.waitFor([&] { return w.log.size() >= 2; }, 2000));
        QVERIFY(w.log.value(0).startsWith(QStringLiteral("No ar: programa ao vivo até ")));
        QCOMPARE(w.log.value(1), QString("Auto DJ de volta"));
        QVERIFY(w.stopAndCheck(id));
    }

    void songLog()
    {
        World w;
        const int64_t music = w.category(QStringLiteral("Músicas"), 3, 1000, QStringLiteral("Música"));
        const int id = w.run(example(QStringLiteral("registro-de-musicas.pal")));
        for (int i = 0; i < 2; ++i)
            w.s.queueFromCategory(0, music, SelectionMethod::InOrder, false, false);
        w.s.player(0).play();
        QVERIFY2(w.rig.waitFor([&] { return w.log.size() >= 2; }, 8000),
                 qPrintable(w.started.join(QLatin1Char(',')) + QStringLiteral(" | log ") + w.log.join(QLatin1Char(';'))
                            + QStringLiteral(" | state %1 %2 | auto %3").arg(int(w.s.scripts().runtime().state(id)))
                                  .arg(w.s.scripts().runtime().errorText(id)).arg(w.s.autoDjPlayer())));
        QVERIFY2(w.log[0].contains(QStringLiteral(" | Artista Música 1 - Música 1 | 1 s")), qPrintable(w.log[0]));
        QVERIFY2(w.log[1].contains(QStringLiteral("Música 2")), qPrintable(w.log[1]));
        QVERIFY(w.stopAndCheck(id));
    }

    void nightPlaylist()
    {
        World w;
        std::vector<QueueEntry> pl(3);
        for (int i = 0; i < 3; ++i)
            pl[size_t(i)].path = w.rig.wav(QStringLiteral("noite/%1.wav").arg(i), 400 + i * 50, 5000);
        const QString file = w.rig.dir.filePath(QStringLiteral("noite/madrugada.m3u8"));
        QVERIFY(savePlaylistEntries(file, pl));
        w.s.dropOnQueue(0, {w.rig.wav(QStringLiteral("velha.wav"), 300, 5000)}, -1);
        const int id = w.run(example(QStringLiteral("playlist-noturna.pal"),
                                     {{QStringLiteral("'00:00:00'"), QStringLiteral("'+00:00:01'")},
                                      {QStringLiteral("/home/radio/playlists/madrugada.m3u8"), file}}));
        QVERIFY(w.rig.waitFor([&] { return w.log.size() >= 1; }, 4000));
        QCOMPARE(w.log.value(0), QString("Playlist da madrugada carregada: 3 faixas"));
        QCOMPARE(w.s.player(0).entries().size(), size_t(3));
        QVERIFY(w.stopAndCheck(id));
    }
};

QTEST_MAIN(TestPalExamples)
#include "tst_pal_examples.moc"
