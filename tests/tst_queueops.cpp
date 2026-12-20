// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Fase 1, filas (seção 7.1): reordenar, mover vários, desfazer/refazer,
// separadores, itens ausentes, loop, hora prevista e aceite da reordenação.
#include <QtTest>

#include <vector>

#include "TestUtil.h"
#include "automation/Playout.h"
#include "automation/Schedule.h"
#include "decode/TrackStream.h"
#include "engine/AudioBackend.h"
#include "engine/AudioEngine.h"

using namespace brs;
using namespace brs::test;

namespace {
constexpr int kRate = 48000;

QueueEntry track(const QString &name, int64_t ms = 2000, float v = 0.2f)
{
    QueueEntry e;
    e.title = name;
    e.durationMs = ms;
    e.decoder = constTrack(v, ms);
    return e;
}

QueueEntry separator(const QString &label, QTime at = {})
{
    QueueEntry e;
    e.kind = QueueEntry::Kind::Separator;
    e.title = label;
    e.scheduled = at;
    return e;
}

QStringList titles(const QueueManager &q)
{
    QStringList out;
    for (const auto &e : q.entries())
        out << e.title;
    return out;
}

struct Rig {
    AudioEngine engine;
    NullBackend backend{NullBackend::Mode::Manual, kRate, 480};
    Playout playout{engine, nullptr};
    QStringList started, failed;
    int drained = 0, playerStarted = 0;
    Rig()
    {
        backend.start(&engine);
        auto &q = playout.player(0);
        q.setBlockingPreload(true);
        q.onTrackStarted = [this](const QueueEntry &e) { started << e.title; };
        q.onTrackFailed = [this](const QueueEntry &e, const QString &) { failed << e.title; };
        q.onQueueDrained = [this] { ++drained; };
        q.onPlayerStarted = [this] { ++playerStarted; };
        Command c;
        c.type = CommandType::SetCrossfade;
        c.a = kRate / 2;
        c.curveA = c.curveB = uint8_t(FadeCurve::Linear);
        engine.post(c);
    }
    ~Rig() { backend.stop(); }
    QueueManager &q() { return playout.player(0); }
    void run(int cycles)
    {
        for (int i = 0; i < cycles; ++i) {
            playout.poll();
            backend.processCycle();
        }
        playout.poll();
    }
};
} // namespace

class TestQueueOps : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { TrackStream::setPollIntervalMicros(200); }

    void moveManyKeepsOrder()
    {
        Rig r;
        std::vector<QueueEntry> items;
        for (const char *n : {"A", "B", "C", "D", "E", "F"})
            items.push_back(track(n));
        const auto ids = r.q().insertMany(0, items);
        // Seleciona B, D e E e solta antes de A (linha 0).
        QVERIFY(r.q().moveMany({ids[3], ids[1], ids[4]}, 0));
        QCOMPARE(titles(r.q()), (QStringList{"B", "D", "E", "A", "C", "F"}));
        // Solta B e A no fim.
        QVERIFY(r.q().moveMany({ids[0], ids[1]}, 6));
        QCOMPARE(titles(r.q()), (QStringList{"D", "E", "C", "F", "B", "A"}));
        QVERIFY(r.q().undo());
        QCOMPARE(titles(r.q()), (QStringList{"B", "D", "E", "A", "C", "F"}));
        QVERIFY(r.q().undo());
        QCOMPARE(titles(r.q()), (QStringList{"A", "B", "C", "D", "E", "F"}));
        QVERIFY(r.q().redo());
        QCOMPARE(titles(r.q()), (QStringList{"B", "D", "E", "A", "C", "F"}));
    }

    void undoInsertRemoveFiftySteps()
    {
        Rig r;
        r.q().setUndoLimit(60);
        for (int i = 0; i < 55; ++i)
            r.q().append(track(QString::number(i)));
        const QStringList full = titles(r.q());
        r.q().removeMany({r.q().entries()[3].id, r.q().entries()[10].id});
        QCOMPARE(r.q().entries().size(), size_t(53));
        QVERIFY(r.q().undo());
        QCOMPARE(titles(r.q()), full);
        for (int i = 0; i < 50; ++i)
            QVERIFY(r.q().undo());
        QCOMPARE(r.q().entries().size(), size_t(5));
        for (int i = 0; i < 50; ++i)
            QVERIFY(r.q().redo());
        QCOMPARE(titles(r.q()), full);
        QVERIFY(r.q().redo()); // e a remoção de novo
        QCOMPARE(r.q().entries().size(), size_t(53));
        QVERIFY(!r.q().redo());
    }

    // Aceite da reordenação (seção 16, Fase 1): numa fila de 200, levar a faixa
    // da posição 3 para a 150, mover 5 juntas e desfazer, sem tocar na que está no ar.
    void reorderAcceptance()
    {
        Rig r;
        std::vector<QueueEntry> items;
        for (int i = 0; i < 200; ++i)
            items.push_back(track(QStringLiteral("F%1").arg(i), 3000));
        r.q().insertMany(0, items);
        r.q().play();
        r.run(20);
        QCOMPARE(r.started, QStringList{"F0"});
        QCOMPARE(r.q().entries().size(), size_t(199)); // F0 está no ar, fora da fila
        const QStringList before = titles(r.q());
        const uint64_t third = r.q().entries()[3].id; // F4
        QVERIFY(r.q().move(third, 150));
        QCOMPARE(r.q().entries()[150].title, QString("F4"));
        std::vector<uint64_t> five;
        for (int i : {10, 11, 20, 30, 31})
            five.push_back(r.q().entries()[size_t(i)].id);
        QVERIFY(r.q().moveMany(five, 100));
        const int at = r.q().indexOf(five[0]);
        for (int k = 1; k < 5; ++k)
            QCOMPARE(r.q().indexOf(five[size_t(k)]), at + k);
        QVERIFY(r.q().undo());
        QVERIFY(r.q().undo());
        QCOMPARE(titles(r.q()), before);
        // O áudio seguiu: F0 continua no ar, nada mais começou.
        r.run(20);
        QCOMPARE(r.started, QStringList{"F0"});
        r.engine.updateSnapshot();
        QCOMPARE(r.engine.snapshot().decks[0][r.engine.snapshot().currentDeck[0]].state, DeckState::Playing);
    }

    // A próxima faixa já carregada com a transição iminente fica travada.
    void pinnedDuringTransition()
    {
        Rig r;
        r.q().append(track("A", 3000));
        const uint64_t b = r.q().append(track("B"));
        const uint64_t c = r.q().append(track("C"));
        r.q().play();
        r.run(10);
        QVERIFY(r.q().isLoaded(b));
        r.q().setTransitionImminent(true);
        QVERIFY(r.q().isPinned(b));
        QVERIFY(!r.q().moveMany({b}, 2));
        QVERIFY(!r.q().remove(b));
        // Nada entra na frente dela.
        r.q().moveMany({c}, 0);
        QCOMPARE(titles(r.q()), (QStringList{"B", "C"}));
        r.q().insert(0, track("X"));
        QCOMPARE(r.q().entries()[0].title, QString("B"));
        r.q().setTransitionImminent(false);
        QVERIFY(r.q().moveMany({c}, 0));
        QCOMPARE(r.q().entries()[0].title, QString("C"));
    }

    void separatorsAreSkippedAndConsumed()
    {
        Rig r;
        r.q().append(separator("Bloco 1"));
        r.q().append(track("A"));
        r.q().append(separator("12:00 — Hora certa", QTime(12, 0)));
        r.q().append(track("B"));
        r.q().play();
        r.run(20);
        QCOMPARE(r.started, QStringList{"A"});
        QCOMPARE(titles(r.q()), (QStringList{"12:00 — Hora certa", "B"}));
        r.run(400);
        QCOMPARE(r.started, (QStringList{"A", "B"}));
        QVERIFY(r.q().entries().empty());
        QCOMPARE(r.drained, 1);
        QCOMPARE(r.playerStarted, 1);
    }

    void missingItemsSkipped()
    {
        Rig r;
        r.q().append(track("A"));
        QueueEntry gone = track("sumiu");
        gone.missing = true;
        r.q().append(gone);
        r.q().append(track("B"));
        r.q().play();
        r.run(400);
        QCOMPARE(r.started, (QStringList{"A", "B"}));
        QCOMPARE(r.failed, QStringList{"sumiu"});
    }

    // Loop de faixa: a mesma faixa recomeça no deck livre com crossfade; loop de fila.
    void loopModes()
    {
        Rig r;
        r.q().append(track("BG", 1500));
        r.q().setLoopMode(LoopMode::Track);
        r.q().play();
        r.run(500); // 5 s: o BG de 1,5 s recomeçou várias vezes
        QVERIFY(r.started.size() >= 4);
        for (const auto &t : r.started)
            QCOMPARE(t, QString("BG"));
        r.q().setLoopMode(LoopMode::Off);
        r.run(300);
        const int n = int(r.started.size());
        r.run(300);
        QCOMPARE(int(r.started.size()), n); // parou de repetir

        Rig q;
        q.q().append(track("1", 1000));
        q.q().append(track("2", 1000));
        q.q().setLoopMode(LoopMode::Queue);
        q.q().play();
        q.run(450);
        QVERIFY(q.started.size() >= 5);
        QCOMPARE(q.started.mid(0, 4), (QStringList{"1", "2", "1", "2"}));
    }

    void schedulePrediction()
    {
        std::vector<QueueEntry> q;
        QueueEntry a = track("A", 10000);
        a.cueInMs = 500;
        a.cueOutMs = 9500; // 9 s úteis
        q.push_back(a);
        q.push_back(separator("Bloco"));
        q.push_back(track("B", 6000));
        QueueEntry j = track("vinheta", 2000);
        j.noFade = true;
        q.push_back(j);
        QueueEntry c = track("C", 20000);
        c.fadeOutMs = 15000;
        q.push_back(c);
        q.push_back(track("D", 5000));
        const auto rows = predictSchedule(q, 1000000, 4000);
        QCOMPARE(rows[0].startMs, int64_t(1000000));
        QCOMPARE(rows[2].startMs, int64_t(1000000 + 5000)); // 9 s - 4 s de crossfade
        QCOMPARE(rows[1].startMs, rows[2].startMs);          // o separador mostra a hora da próxima
        QCOMPARE(rows[3].startMs, rows[2].startMs + 6000);   // corte seco antes da vinheta
        QCOMPARE(rows[4].startMs, rows[3].startMs + 2000);
        QCOMPARE(rows[5].startMs, rows[4].startMs + 15000);  // fade_out definido
        QCOMPARE(predictedEnd(q, 1000000, 4000), rows[5].startMs + 5000);
        // Duração desconhecida: dali em diante não há previsão.
        q[2].durationMs = -1;
        q[2].decoder = nullptr;
        QCOMPARE(predictSchedule(q, 1000000, 4000)[3].startMs, int64_t(-1));
    }

    void stopWithFadeForHandover()
    {
        Rig r;
        r.q().append(track("A", 10000, 0.5f));
        r.q().play();
        r.run(20);
        r.q().stop(1000);
        r.run(50);
        r.engine.updateSnapshot();
        QCOMPARE(r.engine.snapshot().decks[0][r.engine.snapshot().currentDeck[0]].state, DeckState::Fading);
        r.run(60);
        QVERIFY(!r.q().isPlaying());
    }
};

QTEST_GUILESS_MAIN(TestQueueOps)
#include "tst_queueops.moc"
