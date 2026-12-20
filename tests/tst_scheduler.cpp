// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Event Scheduler (seção 10), gravação em arquivo (12.2) e log com rotação (14).
#include <QtTest>

#include <QFile>
#include <QTemporaryDir>

#include "app/Logger.h"
#include "automation/EventScheduler.h"
#include "encode/WavWriter.h"
#include "library/Database.h"
#include "library/Library.h"
#include "stream/FileSink.h"

using namespace brs;

class TestScheduler : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void nextAfter()
    {
        ScheduledEvent d;
        d.time = QTime(12, 0);
        const QDateTime mon(QDate(2026, 12, 21), QTime(11, 59, 59)); // segunda
        QCOMPARE(d.nextAfter(mon), QDateTime(QDate(2026, 12, 21), QTime(12, 0)));
        QCOMPARE(d.nextAfter(QDateTime(QDate(2026, 12, 21), QTime(12, 0))), QDateTime(QDate(2026, 12, 22), QTime(12, 0)));
        ScheduledEvent w = d;
        w.repeat = ScheduledEvent::Repeat::Weekdays;
        w.weekdays = 1 << 5; // só sábado
        QCOMPARE(w.nextAfter(mon), QDateTime(QDate(2026, 12, 26), QTime(12, 0)));
        ScheduledEvent once = d;
        once.repeat = ScheduledEvent::Repeat::Once;
        once.date = QDate(2026, 12, 25);
        QCOMPARE(once.nextAfter(mon), QDateTime(QDate(2026, 12, 25), QTime(12, 0)));
        QVERIFY(!once.nextAfter(QDateTime(QDate(2026, 12, 26), QTime(0, 0))).isValid());
        ScheduledEvent every;
        every.repeat = ScheduledEvent::Repeat::EveryMinutes;
        every.everyMinutes = 15;
        QCOMPARE(every.nextAfter(QDateTime(QDate(2026, 12, 21), QTime(10, 7))), QDateTime(QDate(2026, 12, 21), QTime(10, 15)));
    }

    // Todas as ações da seção 10 sobrevivem à ida e volta pelo banco (JSON).
    void actionsRoundTrip()
    {
        for (ScheduledEvent::Action a : ScheduledEvent::allActions()) {
            ScheduledEvent e;
            e.name = QStringLiteral("x");
            e.action = a;
            e.player = 1;
            e.path = QStringLiteral("/tmp/a b.m3u8");
            e.replace = true;
            e.playNow = true;
            e.interrupt = true;
            e.refId = 42;
            e.minutes = 15;
            const ScheduledEvent r = ScheduledEvent::fromJson(1, e.name, true, e.triggerJson(), e.actionJson());
            QCOMPARE(int(r.action), int(a));
            QCOMPARE(r.player, 1);
            QCOMPARE(r.path, e.path);
            QVERIFY(r.interrupt && r.replace && r.playNow);
            QCOMPARE(r.refId, int64_t(42));
            QCOMPARE(r.minutes, 15);
        }
        // Eventos antigos (sem os campos novos) continuam válidos.
        const ScheduledEvent old = ScheduledEvent::fromJson(2, QStringLiteral("y"), true, QJsonObject{{"repeat", "daily"}},
                                                            QJsonObject{{"action", "autodj_on"}});
        QCOMPARE(int(old.action), int(ScheduledEvent::Action::StartAutoDj));
        QCOMPARE(old.refId, int64_t(-1));
        QCOMPARE(old.minutes, 60);
    }

    void firesOnceAndRunIfMissed()
    {
        QTemporaryDir tmp;
        Database db;
        QVERIFY(db.openSqlite(tmp.filePath(QStringLiteral("e.db"))));
        Library lib(db);
        EventScheduler sch(lib);
        ScheduledEvent e;
        e.name = QStringLiteral("Bloco das 12");
        e.time = QTime(12, 0);
        e.player = 1;
        e.path = QStringLiteral("/tmp/x.m3u8");
        e.playNow = true;
        QVERIFY(sch.save(e) > 0);
        ScheduledEvent missed;
        missed.name = QStringLiteral("Perdido");
        missed.time = QTime(6, 0);
        missed.runIfMissed = true;
        sch.save(missed);
        ScheduledEvent notMissed;
        notMissed.name = QStringLiteral("Não recupera");
        notMissed.time = QTime(7, 0);
        sch.save(notMissed);
        QCOMPARE(int(sch.events().size()), 3);
        QCOMPARE(sch.events()[0].player, 1);

        QStringList fired;
        sch.onFire = [&](const ScheduledEvent &ev) { fired << ev.name; };
        QDateTime now(QDate(2026, 12, 21), QTime(11, 59, 58));
        sch.clock = [&] { return now; };
        // Programa fechado desde as 05:00: só o "executar se perdido" roda ao abrir.
        sch.start(QDateTime(QDate(2026, 12, 21), QTime(5, 0)));
        QCOMPARE(fired, QStringList{"Perdido"});
        fired.clear();
        for (int i = 0; i < 25; ++i) { // 5 s em passos de 200 ms
            now = now.addMSecs(200);
            sch.check(now);
        }
        QCOMPARE(fired, QStringList{"Bloco das 12"}); // uma vez só
        sch.stop();
    }

    // Gravação: WAV com cabeçalho certo e divisão por hora.
    void fileSinkSplitsHourly()
    {
        QTemporaryDir tmp;
        FileSink sink(tmp.path(), QStringLiteral("'rec-'HH-mm"), QStringLiteral("wav"), 48000, true);
        QDateTime fake(QDate(2026, 12, 21), QTime(9, 59, 0));
        sink.setClock([&] { return fake; });
        QVERIFY(sink.connect());
        const QByteArray pcm(4800 * 4, '\1');
        QVERIFY(sink.send(reinterpret_cast<const uint8_t *>(pcm.constData()), size_t(pcm.size())));
        fake = QDateTime(QDate(2026, 12, 21), QTime(10, 0, 1));
        QVERIFY(sink.send(reinterpret_cast<const uint8_t *>(pcm.constData()), size_t(pcm.size())));
        sink.disconnect();
        QCOMPARE(sink.filesWritten().size(), 2);
        std::vector<float> data;
        int rate = 0, ch = 0;
        QVERIFY(WavWriter::read(sink.filesWritten()[0], data, rate, ch));
        QCOMPARE(rate, 48000);
        QCOMPARE(ch, 2);
        QCOMPARE(int(data.size()), 4800 * 2);
        QVERIFY(sink.filesWritten()[1].endsWith(QStringLiteral("rec-10-00.wav")));
    }

    // Log: rotação diária e 14 dias guardados.
    void loggerRotation()
    {
        QTemporaryDir tmp;
        Logger log(tmp.path(), 14);
        log.setToday(QDate(2026, 12, 1));
        log.log(QStringLiteral("info"), QStringLiteral("dia 1"));
        for (int d = 2; d <= 20; ++d) {
            log.setToday(QDate(2026, 12, d));
            log.log(QStringLiteral("info"), QStringLiteral("dia %1").arg(d));
        }
        QFile cur(log.filePath());
        QVERIFY(cur.open(QIODevice::ReadOnly));
        QVERIFY(cur.readAll().contains("dia 20"));
        const QStringList old = QDir(tmp.path()).entryList({QStringLiteral("brstream.log.*")});
        QVERIFY(old.contains(QStringLiteral("brstream.log.2026-12-19")));
        QVERIFY(!old.contains(QStringLiteral("brstream.log.2026-12-01"))); // mais de 14 dias
        QVERIFY(old.size() <= 15);
    }
};

QTEST_GUILESS_MAIN(TestScheduler)
#include "tst_scheduler.moc"
