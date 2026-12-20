// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Fila + pré-carga dos decks: ordem, emendas sem buraco, reordenar, falhas.
#include <QtTest>

#include <cmath>
#include <vector>

#include "TestUtil.h"
#include "automation/Playout.h"
#include "decode/TrackStream.h"
#include "engine/AudioBackend.h"
#include "engine/AudioEngine.h"

using namespace brs;
using namespace brs::test;

namespace {
constexpr int kRate = 48000;
constexpr int kPeriod = 480;

// Cada amostra vale a própria posição na faixa (0 → 1): o som prova onde o deck está.
class PositionDecoder final : public AudioDecoder {
public:
    explicit PositionDecoder(int64_t ms) : m_ms(ms) {}
    bool open(int rate) override
    {
        m_rate = rate;
        m_total = m_ms * rate / 1000;
        return true;
    }
    bool seekMs(int64_t ms) override
    {
        m_pos = ms * m_rate / 1000;
        return true;
    }
    int decode(float *out, int maxFrames) override
    {
        const int n = int(std::min<int64_t>(maxFrames, m_total - m_pos));
        for (int i = 0; i < n; ++i)
            out[i * 2] = out[i * 2 + 1] = float(double(m_pos + i) / double(m_total));
        m_pos += std::max(0, n);
        return std::max(0, n);
    }
    int64_t durationMs() const override { return m_ms; }
    QString errorString() const override { return {}; }

private:
    int64_t m_ms, m_total = 0, m_pos = 0;
    int m_rate = 48000;
};

QueueEntry entry(const QString &name, float value, int64_t ms, bool noFade = false)
{
    QueueEntry e;
    e.title = name;
    e.durationMs = ms;
    e.noFade = noFade;
    e.decoder = constTrack(value, ms);
    return e;
}

struct Rig {
    AudioEngine engine;
    NullBackend backend{NullBackend::Mode::Manual, kRate, kPeriod};
    Playout playout{engine, nullptr};
    std::vector<float> stream;
    QStringList started;
    QStringList failed;
    int idle = 0;

    Rig()
    {
        backend.setCapture([this](const float *st, const float *, int n) { stream.insert(stream.end(), st, st + n * 2); });
        backend.start(&engine);
        auto &q = playout.player(0);
        q.setBlockingPreload(true);
        q.onTrackStarted = [this](const QueueEntry &e) { started << e.title; };
        q.onTrackFailed = [this](const QueueEntry &e, const QString &) { failed << e.title; };
        q.onIdle = [this] { ++idle; };
        Command c;
        c.type = CommandType::SetCrossfade;
        c.a = kRate / 2; // 500 ms
        c.curveA = uint8_t(FadeCurve::Linear);
        c.curveB = uint8_t(FadeCurve::Linear);
        engine.post(c);
    }
    ~Rig() { backend.stop(); }

    QueueManager &q() { return playout.player(0); }

    void run(int cycles)
    {
        for (int i = 0; i < cycles; ++i) {
            playout.poll();
            QVERIFY(backend.processCycle());
        }
        playout.poll();
    }
    // Quadros entre o primeiro som e o último sem nenhum zero no meio?
    int64_t silentFramesInside() const
    {
        int64_t first = -1, last = -1;
        for (size_t f = 0; f < stream.size() / 2; ++f)
            if (stream[f * 2] != 0.0f) {
                if (first < 0)
                    first = int64_t(f);
                last = int64_t(f);
            }
        int64_t zeros = 0;
        for (int64_t f = first; f >= 0 && f <= last; ++f)
            zeros += stream[size_t(f) * 2] == 0.0f;
        return zeros;
    }
};
} // namespace

class TestQueue : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { TrackStream::setPollIntervalMicros(200); }

    void playsInOrderWithoutGaps()
    {
        Rig r;
        r.q().append(entry("A", 0.1f, 2000));
        r.q().append(entry("B", 0.2f, 2000));
        r.q().append(entry("vinheta", 0.3f, 700, /*noFade*/ true));
        r.q().append(entry("C", 0.4f, 1500));
        r.q().append(entry("D", 0.5f, 3000));
        r.q().play();
        r.run(1000);
        QCOMPARE(r.started, (QStringList{"A", "B", "vinheta", "C", "D"}));
        QCOMPARE(r.silentFramesInside(), int64_t(0));
        QCOMPARE(r.idle, 1);
        QVERIFY(r.q().entries().empty());
        QVERIFY(!r.q().isPlaying());
    }

    void reorderReplacesPreloadedTrack()
    {
        Rig r;
        r.q().append(entry("A", 0.1f, 3000));
        const uint64_t b = r.q().append(entry("B", 0.2f, 2000));
        const uint64_t c = r.q().append(entry("C", 0.3f, 2000));
        r.q().play();
        r.run(20);
        QVERIFY(r.q().isLoaded(b));
        QVERIFY(r.q().move(c, 0)); // C passa à frente de B
        r.run(5);
        QVERIFY(!r.q().isLoaded(b));
        QVERIFY(r.q().isLoaded(c));
        r.run(800);
        QCOMPARE(r.started, (QStringList{"A", "C", "B"}));
        QCOMPARE(r.silentFramesInside(), int64_t(0));
    }

    void removePreloadedTrack()
    {
        Rig r;
        r.q().append(entry("A", 0.1f, 2000));
        const uint64_t b = r.q().append(entry("B", 0.2f, 2000));
        r.q().append(entry("C", 0.3f, 2000));
        r.q().play();
        r.run(20);
        QVERIFY(r.q().remove(b));
        r.run(600);
        QCOMPARE(r.started, (QStringList{"A", "C"}));
    }

    void failedTrackIsSkipped()
    {
        Rig r;
        r.q().append(entry("A", 0.1f, 2000));
        QueueEntry bad;
        bad.title = "quebrada";
        bad.decoder = failingTrack();
        r.q().append(bad);
        r.q().append(entry("B", 0.2f, 2000));
        r.q().play();
        r.run(600);
        QCOMPARE(r.failed, QStringList{"quebrada"});
        QCOMPARE(r.started, (QStringList{"A", "B"}));
        QCOMPARE(r.silentFramesInside(), int64_t(0));
    }

    void playBeforePreloadFinishes()
    {
        Rig r;
        r.q().setBlockingPreload(false);
        r.q().append(entry("A", 0.1f, 1000));
        r.q().play();
        // Sem pré-carga bloqueante, o play fica pendente até a faixa estar pronta.
        for (int i = 0; i < 2000 && r.started.isEmpty(); ++i) {
            r.run(1);
            QTest::qWait(1);
        }
        QCOMPARE(r.started, QStringList{"A"});
    }

    // "Próxima" apertado logo depois de uma troca automática (no meio do
    // crossfade, com a faixa seguinte ainda sem deck): o player não pode parar;
    // a passagem acontece assim que a próxima faixa estiver pronta.
    void nextDuringCrossfadeKeepsPlaying()
    {
        Rig r;
        r.q().append(entry("A", 0.1f, 1500));
        r.q().append(entry("B", 0.2f, 5000));
        r.q().append(entry("C", 0.3f, 5000));
        r.q().play();
        for (int i = 0; i < 400 && !r.started.contains(QStringLiteral("B")); ++i)
            r.run(1);
        QCOMPARE(r.started, (QStringList{"A", "B"}));
        r.run(5); // 50 ms dentro do crossfade de 500 ms
        r.q().next();
        r.run(300); // 3 s
        QVERIFY2(r.q().isPlaying(), "o player parou");
        QCOMPARE(r.started, (QStringList{"A", "B", "C"}));
        QCOMPARE(r.silentFramesInside(), int64_t(0));
        // Sem nada na fila, "Próxima" continua encerrando com fade.
        r.q().next();
        r.run(200);
        QVERIFY(!r.q().isPlaying());
    }

    // Clicar/arrastar na forma de onda (busca): o deck pula para o ponto pedido,
    // continua tocando dali e a faixa seguinte entra no tempo certo.
    void seekMovesPlayback()
    {
        Rig r;
        QueueEntry a;
        a.title = QStringLiteral("A");
        a.durationMs = 10000;
        a.decoder = [] { return std::make_unique<PositionDecoder>(10000); };
        r.q().append(a);
        r.q().append(entry("B", 0.9f, 3000));
        QVERIFY(!r.q().seek(5000)); // nada no ar ainda
        r.q().play();
        r.run(100); // 1 s
        QVERIFY(r.q().seek(6000));
        r.run(10);
        // O que sai agora é da posição 6,1 s (valor ≈ 0,61), e o deck reporta isso.
        const float v = r.stream[r.stream.size() - 2];
        QVERIFY2(v > 0.605f && v < 0.62f, qPrintable(QString::number(v)));
        r.engine.updateSnapshot();
        const auto &snap = r.engine.snapshot();
        const int64_t posMs = snap.decks[0][snap.currentDeck[0]].positionFrames * 1000 / kRate;
        QVERIFY2(posMs >= 6080 && posMs <= 6120, qPrintable(QString::number(posMs)));
        // B entra quando A chega ao fim (crossfade de 0,5 s): ~3,4 s depois, não 8,5 s.
        int cycles = 0;
        while (!r.started.contains(QStringLiteral("B")) && cycles < 1000) {
            r.run(1);
            ++cycles;
        }
        QVERIFY2(cycles >= 330 && cycles <= 360, qPrintable(QString::number(cycles)));
    }

    // Sem estalo: rampa de 5 ms para baixo, troca, 5 ms para cima.
    void seekIsClickFree()
    {
        Rig r;
        QueueEntry t;
        t.title = QStringLiteral("tom");
        t.durationMs = 10000;
        t.decoder = toneTrack(440, 10000, 0.5f);
        r.q().append(t);
        r.q().play();
        r.run(73);
        const size_t before = r.stream.size();
        QVERIFY(r.q().seek(7321));
        r.run(30);
        QVERIFY(r.q().seek(2000)); // para trás também
        r.run(30);
        float worst = 0.0f;
        for (size_t i = before + 2; i < r.stream.size(); i += 2)
            worst = std::max(worst, std::fabs(r.stream[i] - r.stream[i - 2]));
        // Um seno de 440 Hz e amplitude 0,5 varia até 0,029 por amostra; um corte seco daria ~1.
        QVERIFY2(worst < 0.04f, qPrintable(QString::number(worst)));
        QCOMPARE(r.silentFramesInside() < kRate / 20, true); // a troca não abre buraco longo
    }

    void seekWhilePausedAndPastTheEnd()
    {
        Rig r;
        QueueEntry a;
        a.title = QStringLiteral("A");
        a.durationMs = 10000;
        a.decoder = [] { return std::make_unique<PositionDecoder>(10000); };
        r.q().append(a);
        r.q().append(entry("B", 0.9f, 3000));
        r.q().play();
        r.run(50);
        r.q().pause();
        r.run(10);
        QVERIFY(r.q().seek(3000));
        r.run(10);
        r.engine.updateSnapshot();
        const auto &snap = r.engine.snapshot();
        QCOMPARE(snap.decks[0][snap.currentDeck[0]].positionFrames * 1000 / kRate, int64_t(3000));
        r.q().play();
        r.run(10);
        const float v = r.stream[r.stream.size() - 2];
        QVERIFY2(v > 0.30f && v < 0.315f, qPrintable(QString::number(v)));
        // Além do fim: vai para perto do fim e a próxima entra logo.
        QVERIFY(r.q().seek(999999));
        int cycles = 0;
        while (!r.started.contains(QStringLiteral("B")) && cycles < 200) {
            r.run(1);
            ++cycles;
        }
        QVERIFY2(r.started.contains(QStringLiteral("B")), qPrintable(QString::number(cycles)));
    }

    void stopKeepsQueue()
    {
        Rig r;
        r.q().append(entry("A", 0.1f, 5000));
        r.q().append(entry("B", 0.2f, 5000));
        r.q().play();
        r.run(50);
        r.q().stop();
        r.run(50);
        QCOMPARE(r.started, QStringList{"A"});
        QCOMPARE(int(r.q().entries().size()), 1);
        r.q().play();
        r.run(10);
        QCOMPARE(r.started, (QStringList{"A", "B"}));
    }
};

QTEST_GUILESS_MAIN(TestQueue)
#include "tst_queue.moc"
