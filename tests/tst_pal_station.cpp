// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// PAL ligado à estação (seção 11.3): os objetos mexem no programa de verdade e
// as funções de espera acordam na hora certa.
#include <QtTest>

#include "UiRig.h"
#include "app/ScriptHost.h"
#include "decode/TrackStream.h"

using namespace brs;
using namespace brs::test;
using State = pal::PalRuntime::State;

namespace {

struct Script {
    QStringList lines;
    QString error;
    int id = 0;
    Station &s;
    Script(Station &st, const QString &src) : s(st)
    {
        QObject::connect(&s.scripts(), &ScriptHost::output, &s, [this](const QString &, const QString &l) { lines << l; });
        id = s.scripts().runSource(QStringLiteral("teste"), src, &error);
    }
    State state() const { return s.scripts().runtime().state(id); }
    bool waitDone(UiRig &rig, int ms = 5000)
    {
        const bool ok =
            rig.waitFor([&] { return state() == State::Finished || state() == State::Error || state() == State::Stopped; }, ms);
        rig.wait(50); // as últimas linhas ainda na fila de eventos
        return ok;
    }
};

} // namespace

class TestPalStation : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { TrackStream::setPollIntervalMicros(2000); }

    void queueAndPlayers()
    {
        UiRig rig(false);
        Station &s = *rig.station;
        const QString a = rig.wav(QStringLiteral("a.wav"), 440, 3000), b = rig.wav(QStringLiteral("b.wav"), 550, 2000),
                      c = rig.wav(QStringLiteral("c.wav"), 660, 2000);
        Script sc(s, QStringLiteral(R"(
            Player1.Queue.AddFile('%1', ipBottom);
            Player1.Queue.AddFile('%2', ipBottom);
            Player1.Queue.AddFile('%3', ipTop);
            WriteLn(Player1.Queue.Count, ' ', Player1.Queue[0].Title, ' ', Player1.Queue.Duration div 1000);
            Player1.Queue.Delete(2);
            WriteLn(Player1.Queue.Count);
            Player1.Volume := 50;
            Player1.Output := opStream;
            Player1.LoopMode := 0;
            Player1.Play;
            Sleep(400);
            WriteLn(Player1.CurTrack.Title, ' ', Player1.IsPlaying, ' ', Player1.Volume, ' ', Player1.Output);
            WriteLn(AutoPlayer.Index, ' ', OtherPlayer.Index, ' ', ActivePlayer.Index);
        )").arg(a, b, c));
        QVERIFY2(sc.id, qPrintable(sc.error));
        QVERIFY(sc.waitDone(rig));
        QCOMPARE(sc.state(), State::Finished);
        QCOMPARE(sc.lines, (QStringList{"3 c 7", "2", "c True 50 stream", "1 2 1"}));
        QCOMPARE(s.playerConfig(0).output, QString("stream"));
        QVERIFY(std::abs(s.fader(Source::Player1) - 0.5) < 1e-6);
    }

    void categoryMixerEncodersAutoDj()
    {
        UiRig rig(false);
        Station &s = *rig.station;
        CategoryRecord cat;
        cat.name = QStringLiteral("Promos");
        s.library().addCategory(cat);
        for (int i = 0; i < 3; ++i) {
            TrackRecord t;
            t.path = rig.wav(QStringLiteral("p%1.wav").arg(i), 300 + i * 100, 2000);
            t.title = QStringLiteral("Promo %1").arg(i);
            t.durationMs = t.cueOutMs = 2000;
            s.library().addOrUpdateTrack(t);
            s.library().addToCategory(t.id, cat.id);
        }
        EncoderConfig enc;
        enc.name = QStringLiteral("Principal");
        enc.target.host = QStringLiteral("127.0.0.1");
        s.saveEncoder(enc);
        Script sc(s, QStringLiteral(R"(
            WriteLn(Cat['promos'].Count);
            Cat['Promos'].QueueBottom(smOrder, NoRules);
            Cat['Promos'].QueueTop(smLRP, EnforceRules);
            WriteLn(Queue.Count);
            Mixer.Crossfader := -0.5;
            Mixer.Master := 80;
            Mixer.Mic := 70;
            WriteLn(Mixer.Crossfader, ' ', Mixer.Master, ' ', Mixer.Mic);
            WriteLn(Encoders.Count, ' ', Encoders.StartAll);
            Sleep(300);
            WriteLn(Encoders[0].Name, ' ', Encoders[0].Connected);
            Encoders[0].Stop;
            WriteLn(Encoders[0].Running);
            AutoDJ.Enabled := True;
            WriteLn(AutoDJ.Enabled);
            Cat['Não existe'].QueueTop;
            WriteLn('não chega aqui');
        )"));
        QVERIFY2(sc.id, qPrintable(sc.error));
        QVERIFY(sc.waitDone(rig));
        QCOMPARE(sc.state(), State::Error);
        QCOMPARE(sc.lines.mid(0, 7), (QStringList{"3", "2", "-0.5 80 70", "1 1", "Principal True", "False", "True"}));
        qInfo("erro: %s", qPrintable(s.scripts().runtime().errorText(sc.id)));
        QVERIFY(s.scripts().runtime().errorText(sc.id).startsWith(QStringLiteral("17:13 ")));
        QVERIFY(s.scripts().runtime().errorText(sc.id).contains(QStringLiteral("category not found")));
        // Ligar o Auto DJ pôs o player para tocar: uma das duas já saiu da fila.
        QVERIFY(!s.player(0).entries().empty());
        QCOMPARE(s.player(0).entries()[0].addedBy, QString("script"));
        QVERIFY(std::abs(s.crossfader() + 0.5f) < 1e-6);
        QVERIFY(std::abs(s.master() - 0.8) < 1e-6);
        QVERIFY(s.autoDjEnabled());
    }

    // As esperas: por faixas tocadas, pela fila e pelo relógio.
    void waits()
    {
        UiRig rig(false);
        Station &s = *rig.station;
        Script sc(s, QStringLiteral(R"(
            var t : DateTime;
            PAL.WaitForPlayCount(2);
            WriteLn('duas tocaram');
            PAL.WaitForQueue(0);
            WriteLn('fila vazia');
            t := Now;
            PAL.WaitForTime('+00:00:01');
            WriteLn(Round((Now - t) * 86400 * 10));
            PAL.WaitForTime(Now + 1/86400);
            WriteLn('mais um segundo');
            PAL.WaitForTime('XX:XX:' + FormatDateTime('ss', Now + 2/86400));
            WriteLn('padrão XX');
        )"));
        QVERIFY2(sc.id, qPrintable(sc.error));
        rig.wait(300);
        QCOMPARE(sc.state(), State::Waiting);
        QVERIFY(sc.lines.isEmpty());
        s.dropOnQueue(0, {rig.wav(QStringLiteral("w1.wav"), 440, 600), rig.wav(QStringLiteral("w2.wav"), 550, 600),
                          rig.wav(QStringLiteral("w3.wav"), 660, 600)},
                      -1);
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return sc.lines.size() >= 1; }, 5000));
        QCOMPARE(s.tracksPlayed() >= 2, true);
        QVERIFY(rig.waitFor([&] { return sc.lines.size() >= 2; }, 5000));
        QVERIFY(s.player(0).pendingTracks() == 0);
        QElapsedTimer t;
        t.start();
        QVERIFY(sc.waitDone(rig, 8000));
        QCOMPARE(sc.state(), State::Finished);
        QCOMPARE(sc.lines.value(2), QString("10")); // 1,0 s
        QCOMPARE(sc.lines.mid(3), (QStringList{"mais um segundo", "padrão XX"}));
        qInfo("esperas de tempo: %lld ms (1 s + 1 s + ~2 s)", t.elapsed());
    }

    // Evento da agenda que roda um script do disco; a lista de scripts no banco.
    void scheduledScriptAndList()
    {
        UiRig rig(false);
        Station &s = *rig.station;
        const QString file = s.scripts().scriptsDir() + QStringLiteral("/ola.pal");
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("WriteLn('olá da agenda');\nAutoDJ.Enabled := True;\n");
        f.close();
        QStringList got;
        connect(&s.scripts(), &ScriptHost::output, this, [&](const QString &name, const QString &l) { got << name + QStringLiteral(": ") + l; });
        ScheduledEvent e;
        e.name = QStringLiteral("Script");
        e.action = ScheduledEvent::Action::RunScript;
        e.path = file;
        s.scheduler().onFire(e);
        QVERIFY(rig.waitFor([&] { return s.autoDjEnabled(); }, 3000));
        QCOMPARE(got, QStringList{"ola: olá da agenda"});
        ScriptHost::Record r;
        r.name = QStringLiteral("Olá");
        r.path = file;
        r.autostart = true;
        QVERIFY(s.scripts().save(r) > 0);
        QCOMPARE(s.scripts().scripts().size(), size_t(1));
        s.setAutoDjEnabled(false);
        QVERIFY(s.scripts().run(r.id));
        QVERIFY(rig.waitFor([&] { return s.autoDjEnabled(); }, 3000));
        QVERIFY(!s.scripts().running(r.id) || rig.waitFor([&] { return !s.scripts().running(r.id); }, 2000));
        QVERIFY(s.scripts().remove(r.id));
        QVERIFY(s.scripts().scripts().empty());
    }
};

QTEST_MAIN(TestPalStation)
#include "tst_pal_station.moc"
