// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Aceite da Fase 0, acelerado: 24 h de programação (padrão) renderizadas pelo
// backend nulo mais rápido que o tempo real. Confere que não há silêncio no ar,
// estalos, underruns nem crescimento de memória (< 50 MB).
//
// BRS_SOAK_HOURS muda a duração (ex.: 0.5 para uma checagem rápida).
#include <QtTest>

#include <QFile>
#include <QRandomGenerator>

#include <cmath>
#include <unistd.h>

#include "TestUtil.h"
#include "automation/Playout.h"
#include "decode/TrackStream.h"
#include "engine/AudioBackend.h"
#include "engine/AudioEngine.h"

using namespace brs;
using namespace brs::test;

namespace {

constexpr int kRate = 48000;
constexpr int kPeriod = 1024;

int64_t rssBytes()
{
    QFile f(QStringLiteral("/proc/self/statm"));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const QList<QByteArray> parts = f.readAll().split(' ');
    return parts.size() > 1 ? parts[1].toLongLong() * sysconf(_SC_PAGESIZE) : 0;
}

struct TrackSpec {
    QString title;
    double hz;
    int64_t ms;
    int64_t headMs;
    int64_t tailMs;
    bool jingle;
};

// Analisa o ar ciclo a ciclo: janelas de 100 ms e degraus entre amostras.
struct AirMonitor {
    int64_t frames = 0;
    int64_t windowFrames = kRate / 10;
    int64_t inWindow = 0;
    float windowPeak = 0.0f;
    int64_t silentWindows = 0;
    int64_t clicks = 0;
    float maxStep = 0.0f;
    float last = 0.0f;
    bool started = false;

    void feed(const float *st, int n)
    {
        for (int i = 0; i < n; ++i) {
            const float v = st[i * 2];
            const float a = std::fabs(v);
            if (!started && a > 0.0f)
                started = true;
            if (started) {
                const float step = std::fabs(v - last);
                maxStep = std::max(maxStep, step);
                if (step > 0.25f)
                    ++clicks;
                windowPeak = std::max(windowPeak, a);
                if (++inWindow == windowFrames) {
                    if (windowPeak < 0.0056f) // -45 dBFS
                        ++silentWindows;
                    inWindow = 0;
                    windowPeak = 0.0f;
                }
            }
            last = v;
        }
        frames += n;
    }
};

} // namespace

class TestSoakOffline : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void twentyFourHours()
    {
        const double hours = qEnvironmentVariableIsSet("BRS_SOAK_HOURS")
                                 ? qEnvironmentVariable("BRS_SOAK_HOURS").toDouble()
                                 : 24.0;
        const uint64_t totalFrames = uint64_t(hours * 3600.0 * kRate);
        TrackStream::setPollIntervalMicros(100);

        // "Pasta" de 200 faixas: músicas de 2,5 a 5 min com silêncio nas pontas
        // e vinhetas curtas sem fade.
        QRandomGenerator rng(20261219);
        std::vector<TrackSpec> folder;
        for (int i = 0; i < 200; ++i) {
            TrackSpec t;
            t.jingle = (i % 8) == 7;
            t.title = QStringLiteral("%1 %2").arg(t.jingle ? "vinheta" : "musica").arg(i);
            t.hz = 110.0 + rng.bounded(770);
            t.ms = t.jingle ? 3000 + rng.bounded(12000) : 150000 + rng.bounded(150000);
            t.headMs = rng.bounded(t.jingle ? 200 : 1500);
            t.tailMs = rng.bounded(t.jingle ? 300 : 3000);
            folder.push_back(t);
        }

        AudioEngine engine;
        NullBackend backend(NullBackend::Mode::Manual, kRate, kPeriod);
        AirMonitor air;
        backend.setCapture([&](const float *st, const float *, int n) { air.feed(st, n); });
        backend.start(&engine);
        Playout playout(engine, nullptr);
        QueueManager &q = playout.player(0);
        q.setBlockingPreload(true);
        int64_t started = 0, failed = 0, underrunEvents = 0;
        q.onTrackStarted = [&](const QueueEntry &) { ++started; };
        q.onTrackFailed = [&](const QueueEntry &, const QString &) { ++failed; };
        playout.onEvent = [&](const EngineEvent &ev) { underrunEvents += ev.type == EventType::Underrun; };

        Command xf;
        xf.type = CommandType::SetCrossfade;
        xf.a = 4 * kRate; // padrão: 4 s, fade-out log, fade-in linear
        xf.curveA = uint8_t(FadeCurve::Log);
        xf.curveB = uint8_t(FadeCurve::Linear);
        engine.post(xf);

        size_t nextTrack = 0;
        auto refill = [&] {
            while (q.entries().size() < 3) {
                const TrackSpec &t = folder[nextTrack++ % folder.size()];
                QueueEntry e;
                e.title = t.title;
                e.durationMs = t.ms;
                // Gap Killer: pontos de cue nas bordas do silêncio.
                e.cueInMs = t.headMs;
                e.cueOutMs = t.ms - t.tailMs;
                e.noFade = t.jingle;
                e.decoder = toneTrack(t.hz, t.ms, 0.5f, t.headMs, t.tailMs);
                q.append(e);
            }
        };
        refill();
        q.play();

        int64_t rssAfterWarmup = 0, rssMax = 0;
        QElapsedTimer wall;
        wall.start();
        uint64_t cycle = 0;
        while (backend.framesProcessed() < totalFrames) {
            if (cycle % 8 == 0) {
                playout.poll();
                refill();
            }
            QVERIFY2(backend.processCycle(), "decodificador não acompanhou (offline)");
            ++cycle;
            if (cycle % 200000 == 0) {
                const int64_t rss = rssBytes();
                if (rssAfterWarmup == 0 && backend.framesProcessed() > uint64_t(kRate) * 1800)
                    rssAfterWarmup = rss;
                rssMax = std::max(rssMax, rss);
            }
        }
        playout.poll();
        const int64_t rssEnd = rssBytes();
        if (rssAfterWarmup == 0)
            rssAfterWarmup = rssEnd;
        rssMax = std::max(rssMax, rssEnd);

        engine.updateSnapshot();
        const double simulated = double(air.frames) / kRate / 3600.0;
        qInfo("simulado: %.2f h em %.1f s (%.0fx); faixas: %lld; silêncios: %lld; estalos: %lld (maior degrau %.4f); "
              "underruns: %llu; RSS após aquecimento %.1f MB, máximo %.1f MB",
              simulated, wall.elapsed() / 1000.0, simulated * 3600.0 * 1000.0 / double(wall.elapsed()),
              (long long)started, (long long)air.silentWindows, (long long)air.clicks, air.maxStep,
              (unsigned long long)engine.snapshot().underruns, rssAfterWarmup / 1048576.0, rssMax / 1048576.0);

        QVERIFY(simulated >= hours * 0.999);
        QCOMPARE(failed, int64_t(0));
        QCOMPARE(air.silentWindows, int64_t(0));
        QCOMPARE(air.clicks, int64_t(0));
        QCOMPARE(engine.snapshot().underruns, uint64_t(0));
        QCOMPARE(underrunEvents, int64_t(0));
        QVERIFY2(rssMax - rssAfterWarmup < 50 * 1048576, "memória cresceu mais de 50 MB");
        backend.stop();
    }
};

QTEST_GUILESS_MAIN(TestSoakOffline)
#include "tst_soak_offline.moc"
