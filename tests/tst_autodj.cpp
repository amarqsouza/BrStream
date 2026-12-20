// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Auto DJ (seções 7.2–7.4). Inclui o aceite da Fase 1: 72 h de Auto DJ com 3
// categorias sem nenhuma repetição que viole as regras (relógio simulado).
#include <QtTest>

#include <QTemporaryDir>

#include <map>
#include <set>

#include "automation/QueueManager.h"
#include "automation/Rotation.h"
#include "automation/Schedule.h"
#include "engine/AudioEngine.h"
#include "library/Database.h"
#include "library/Library.h"

using namespace brs;

namespace {

struct World {
    QTemporaryDir dir;
    Database db;
    std::unique_ptr<Library> lib;
    int64_t catA = -1, catB = -1, catJ = -1, catEmerg = -1;

    World()
    {
        db.openSqlite(dir.filePath(QStringLiteral("t.db")));
        lib = std::make_unique<Library>(db);
    }
    int64_t category(const QString &name, bool noFade = false, const QString &kind = QStringLiteral("music"))
    {
        CategoryRecord c;
        c.name = name;
        c.noFade = noFade;
        c.kind = kind;
        return lib->addCategory(c);
    }
    int64_t track(int64_t cat, const QString &title, const QString &artist, const QString &album, int64_t ms,
                  double weight = 1.0)
    {
        TrackRecord t;
        t.path = dir.filePath(QStringLiteral("%1-%2.mp3").arg(cat).arg(title));
        t.title = title;
        t.artist = artist;
        t.album = album;
        t.durationMs = ms;
        t.cueOutMs = ms;
        t.weight = weight;
        lib->addOrUpdateTrack(t);
        lib->addToCategory(t.id, cat);
        return t.id;
    }
};

std::vector<PlayMark> plannedMarks(const QueueManager &q, int64_t now, int64_t xf)
{
    std::vector<PlayMark> out;
    const auto rows = predictSchedule(q.entries(), now, xf);
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto &e = q.entries()[i];
        if (!e.isSeparator())
            out.push_back(PlayMark{e.trackId, e.title, e.artist, e.album, rows[i].startMs});
    }
    return out;
}

} // namespace

class TestAutoDj : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void acceptance72Hours()
    {
        World w;
        w.catA = w.category(QStringLiteral("Pop"));
        w.catB = w.category(QStringLiteral("MPB"));
        w.catJ = w.category(QStringLiteral("Vinhetas"), true, QStringLiteral("jingle"));
        QRandomGenerator rng(1234);
        for (int i = 0; i < 40; ++i)
            w.track(w.catA, QStringLiteral("Pop %1").arg(i), QStringLiteral("Artista P%1").arg(i % 20),
                    QStringLiteral("Disco P%1").arg(i % 10), 180000 + rng.bounded(120000));
        for (int i = 0; i < 40; ++i)
            w.track(w.catB, QStringLiteral("MPB %1").arg(i), QStringLiteral("Artista M%1").arg(i % 20),
                    QStringLiteral("Disco M%1").arg(i % 10), 180000 + rng.bounded(120000));
        for (int i = 0; i < 10; ++i)
            w.track(w.catJ, QStringLiteral("Vinheta %1").arg(i), QString(), QString(), 8000 + rng.bounded(12000));

        ClockwheelStore clocks(*w.lib);
        Clockwheel cw;
        cw.name = QStringLiteral("Padrão");
        SeparationRules none;
        none.enforce = false;
        auto slot = [](int64_t cat, SelectionMethod m, std::optional<SeparationRules> r = std::nullopt) {
            ClockSlot s;
            s.categoryId = cat;
            s.method = m;
            s.rules = r;
            return s;
        };
        cw.slots = {slot(w.catA, SelectionMethod::LeastRecentlyPlayed), slot(w.catB, SelectionMethod::Random),
                    slot(w.catJ, SelectionMethod::CategoryQueue, none), slot(w.catA, SelectionMethod::Weighted),
                    slot(w.catB, SelectionMethod::LeastRecentlyPlayed), slot(w.catA, SelectionMethod::CategoryQueue),
                    slot(w.catJ, SelectionMethod::Random, none), slot(w.catB, SelectionMethod::InOrder)};
        QVERIFY(clocks.save(cw) > 0);
        w.lib->setSetting(QStringLiteral("autodj.default_clockwheel"), qlonglong(cw.id));

        RotationEngine rotation(*w.lib, 99);
        AutoDj dj(*w.lib, rotation, clocks);
        dj.setEnabled(true);
        AudioEngine engine;
        engine.prepare(48000, 512);
        QueueManager q(engine, 0, nullptr);

        const int64_t xf = 4000;
        const int64_t start = QDateTime(QDate(2026, 12, 21), QTime(0, 0)).toMSecsSinceEpoch();
        int64_t now = start;
        struct Played {
            PlayMark mark;
            bool rules;
        };
        std::vector<Played> played;
        std::map<int64_t, int> perCategory;
        QStringList logs;
        while (now < start + 72LL * 3600 * 1000) {
            const int64_t end = predictedEnd(q.entries(), now, xf);
            dj.fill(q, end >= 0 ? end : now, plannedMarks(q, now, xf), xf);
            logs << dj.takeLog();
            QVERIFY(!q.entries().empty());
            const QueueEntry e = q.entries().front();
            const QueueEntry *next = q.entries().size() > 1 ? &q.entries()[1] : nullptr;
            const int64_t offset = transitionOffsetMs(e, next, xf);
            q.remove(e.id);
            HistoryRecord h;
            h.trackId = e.trackId;
            h.title = e.title;
            h.artist = e.artist;
            h.album = e.album;
            h.startedAt = now;
            h.source = QStringLiteral("auto");
            w.lib->addHistory(h);
            w.lib->markPlayed(e.trackId, now);
            played.push_back({PlayMark{e.trackId, e.title, e.artist, e.album, now}, !e.noFade});
            ++perCategory[w.lib->categoriesOf(e.trackId).front()];
            now += offset;
        }
        // Nenhuma repetição que viole as regras nas músicas (as vinhetas não têm regras).
        SeparationRules rules;
        int violations = 0;
        for (size_t i = 0; i < played.size(); ++i) {
            if (!played[i].rules)
                continue;
            std::vector<PlayMark> before;
            for (size_t j = 0; j < i; ++j)
                if (played[i].mark.atMs - played[j].mark.atMs < 180LL * 60000)
                    before.push_back(played[j].mark);
            if (RotationEngine::violates(played[i].mark, before, rules))
                ++violations;
        }
        qInfo("72 h: %d execuções (Pop %d, MPB %d, vinhetas %d), %d avisos no log", int(played.size()),
              perCategory[w.catA], perCategory[w.catB], perCategory[w.catJ], int(logs.size()));
        QCOMPARE(violations, 0);
        QVERIFY2(logs.isEmpty(), qPrintable(logs.join(QStringLiteral("; "))));
        QVERIFY(perCategory[w.catA] > 300 && perCategory[w.catB] > 300 && perCategory[w.catJ] > 150);
    }

    // Sem saída possível: relaxa álbum → artista → título e registra no log.
    void relaxesInOrder()
    {
        World w;
        const int64_t cat = w.category(QStringLiteral("Pouca"));
        w.track(cat, QStringLiteral("Um"), QStringLiteral("Mesmo"), QStringLiteral("Disco"), 200000);
        w.track(cat, QStringLiteral("Dois"), QStringLiteral("Mesmo"), QStringLiteral("Disco"), 200000);
        RotationEngine rot(*w.lib, 1);
        const int64_t t0 = 10'000'000;
        std::vector<PlayMark> planned{{-1, QStringLiteral("Um"), QStringLiteral("Mesmo"), QStringLiteral("Disco"), t0}};
        auto p = rot.pick(cat, SelectionMethod::Random, SeparationRules{}, t0 + 60000, planned);
        QVERIFY(p.track);
        QCOMPARE(p.track->title, QString("Dois")); // título ainda respeitado
        QCOMPARE(p.relaxed, 2);                      // álbum e artista relaxados
        QVERIFY(p.log.contains(QStringLiteral("artista")));
        planned.push_back({-1, QStringLiteral("Dois"), QStringLiteral("Mesmo"), QStringLiteral("Disco"), t0 + 60000});
        p = rot.pick(cat, SelectionMethod::Random, SeparationRules{}, t0 + 120000, planned);
        QVERIFY(p.track);
        QCOMPARE(p.relaxed, 3);
    }

    void selectionMethods()
    {
        World w;
        const int64_t cat = w.category(QStringLiteral("C"));
        std::vector<int64_t> ids;
        for (int i = 0; i < 5; ++i)
            ids.push_back(w.track(cat, QStringLiteral("T%1").arg(i), QStringLiteral("A%1").arg(i), QString(), 200000,
                                  i == 4 ? 0.0 : 1.0));
        RotationEngine rot(*w.lib, 7);
        SeparationRules off;
        off.enforce = false;
        // Em ordem: percorre por id e volta ao começo.
        QStringList order;
        for (int i = 0; i < 7; ++i)
            order << rot.pick(cat, SelectionMethod::InOrder, off, 0, {}).track->title;
        QCOMPARE(order, (QStringList{"T0", "T1", "T2", "T3", "T4", "T0", "T1"}));
        // Fila da categoria: toca todas antes de repetir.
        std::set<QString> seen;
        for (int i = 0; i < 5; ++i)
            seen.insert(rot.pick(cat, SelectionMethod::CategoryQueue, off, 0, {}).track->title);
        QCOMPARE(int(seen.size()), 5);
        // Ponderado: peso 0 nunca sai.
        for (int i = 0; i < 200; ++i)
            QVERIFY(rot.pick(cat, SelectionMethod::Weighted, off, 0, {}).track->title != QLatin1String("T4"));
        // LRP: a nunca tocada primeiro.
        for (int i = 0; i < 4; ++i)
            w.lib->markPlayed(ids[size_t(i)], 1000 + i);
        QCOMPARE(rot.pick(cat, SelectionMethod::LeastRecentlyPlayed, off, 0, {}).track->title, QString("T4"));
        w.lib->markPlayed(ids[4], 5000);
        QCOMPARE(rot.pick(cat, SelectionMethod::LeastRecentlyPlayed, off, 0, {}).track->title, QString("T0"));
    }

    // Categoria de emergência quando a rotação não tem o que tocar (só com Auto DJ ligado).
    void emergencyAndGrid()
    {
        World w;
        const int64_t empty = w.category(QStringLiteral("Vazia"));
        const int64_t emerg = w.category(QStringLiteral("Emergência"));
        w.track(emerg, QStringLiteral("Socorro"), QString(), QString(), 120000);
        ClockwheelStore clocks(*w.lib);
        Clockwheel cw;
        cw.name = QStringLiteral("Só vazia");
        ClockSlot s;
        s.categoryId = empty;
        cw.slots = {s};
        clocks.save(cw);
        RotationEngine rot(*w.lib, 3);
        AutoDj dj(*w.lib, rot, clocks);
        dj.setDefaultClockwheel(cw);
        AudioEngine engine;
        engine.prepare(48000, 512);
        QueueManager q(engine, 0, nullptr);
        QCOMPARE(dj.fill(q, 0, {}, 4000), 0); // desligado: não mexe
        dj.setEnabled(true);
        QCOMPARE(dj.fill(q, 0, {}, 4000), 0); // sem emergência configurada
        dj.setEmergencyCategory(emerg);
        QCOMPARE(dj.fill(q, 0, {}, 4000), 3);
        QCOMPARE(q.entries()[0].title, QString("Socorro"));
        QCOMPARE(q.entries()[0].addedBy, QString("emergency"));

        // Grade semanal: segunda 14 h usa outro clockwheel.
        Clockwheel other;
        other.name = QStringLiteral("Tarde");
        clocks.save(other);
        QVERIFY(clocks.setSchedule(1, 14, other.id));
        QCOMPARE(clocks.forTime(QDateTime(QDate(2026, 12, 21), QTime(14, 30)))->name, QString("Tarde"));
        QVERIFY(!clocks.forTime(QDateTime(QDate(2026, 12, 21), QTime(15, 0))).has_value());
        w.lib->setSetting(QStringLiteral("autodj.default_clockwheel"), qlonglong(cw.id));
        QCOMPARE(clocks.forTime(QDateTime(QDate(2026, 12, 21), QTime(15, 0)))->name, QString("Só vazia"));
        QCOMPARE(clocks.byId(cw.id)->slots.size(), size_t(1));
    }

    // "Simular hora" (seção 7.4): gera a fila da hora sem tocar e sem mexer no Auto DJ.
    void simulateHourAndOverride()
    {
        World w;
        const int64_t music = w.category(QStringLiteral("Músicas"));
        const int64_t jingles = w.category(QStringLiteral("Vinhetas"), true, QStringLiteral("jingle"));
        for (int i = 0; i < 40; ++i)
            w.track(music, QStringLiteral("M%1").arg(i), QStringLiteral("Artista %1").arg(i), QStringLiteral("Álbum %1").arg(i), 200000);
        for (int i = 0; i < 5; ++i)
            w.track(jingles, QStringLiteral("V%1").arg(i), QString(), QString(), 8000);
        ClockwheelStore clocks(*w.lib);
        Clockwheel cw;
        cw.name = QStringLiteral("Padrão");
        ClockSlot sj;
        sj.categoryId = jingles;
        ClockSlot sm;
        sm.categoryId = music;
        cw.slots = {sj, sm, sm, sm};
        clocks.save(cw);
        Clockwheel alt;
        alt.name = QStringLiteral("Só vinhetas");
        alt.slots = {sj};
        clocks.save(alt);
        RotationEngine rot(*w.lib, 5);
        AutoDj dj(*w.lib, rot, clocks);
        dj.setDefaultClockwheel(cw);
        dj.setEnabled(true);

        const int64_t start = QDateTime(QDate(2026, 12, 21), QTime(10, 0)).toMSecsSinceEpoch();
        const auto rows = dj.simulate(cw, start, start + 3600000, 4000);
        // Ciclo de 596 s (vinheta 8 s + 3 músicas de 196 s): ~26 itens na hora.
        QVERIFY2(rows.size() >= 24 && rows.size() <= 28, qPrintable(QString::number(rows.size())));
        // Segue a ordem dos slots: vinheta, música, música, música, vinheta…
        for (size_t i = 0; i < rows.size(); ++i)
            QCOMPARE(rows[i].slot, i % 4 == 0 ? QString("Vinhetas") : QString("Músicas"));
        QVERIFY(rows.back().startMs < start + 3600000);
        QVERIFY(rows[1].startMs - rows[0].startMs == 8000); // vinheta sem crossfade (categoria noFade)
        // Sem repetir artista dentro da hora (regras globais valem na simulação).
        QSet<QString> artists;
        for (const auto &r : rows) {
            if (r.entry.artist.isEmpty())
                continue;
            QVERIFY2(!artists.contains(r.entry.artist), qPrintable(r.entry.artist));
            artists.insert(r.entry.artist);
        }
        // O Auto DJ de verdade continua do começo do clockwheel (a simulação não mexeu nele).
        AudioEngine engine;
        engine.prepare(48000, 512);
        QueueManager q(engine, 0, nullptr);
        dj.setMinQueue(2);
        QCOMPARE(dj.fill(q, start, {}, 4000), 2);
        QCOMPARE(q.entries()[0].category, QString("Vinhetas"));

        // Clockwheel forçado com prazo; depois volta para o padrão.
        dj.setOverride(alt, start + 600000);
        QCOMPARE(dj.clockFor(start + 1000)->name, QString("Só vinhetas"));
        QCOMPARE(dj.clockFor(start + 600000)->name, QString("Padrão"));
        dj.setOverride(std::nullopt);
        QCOMPARE(dj.clockFor(start + 1000)->name, QString("Padrão"));
        // Evento "inserir categoria".
        auto e = dj.categoryEntry(music, start, {});
        QVERIFY(e && e->category == QStringLiteral("Músicas"));
    }
};

QTEST_GUILESS_MAIN(TestAutoDj)
#include "tst_autodj.moc"
