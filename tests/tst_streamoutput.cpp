// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Envio (seção 12.0): fluxo contínuo, silêncio no ritmo do relógio quando o
// motor trava, reconexão, metadados e espera com tudo parado.
#include <QtTest>

#include <atomic>
#include <mutex>

#include "TestUtil.h"
#include "automation/Playout.h"
#include "decode/TrackStream.h"
#include "engine/AudioBackend.h"
#include "engine/AudioEngine.h"
#include "stream/StreamOutput.h"

using namespace brs;
using namespace brs::test;
using namespace std::chrono_literals;

namespace {

class FakeSink final : public StreamSink {
public:
    std::atomic<bool> connected{false};
    std::atomic<int> connects{0};
    std::atomic<int> disconnects{0};
    std::atomic<uint64_t> bytes{0};
    std::atomic<bool> refuse{false};
    std::atomic<int64_t> dropAfterBytes{-1};
    std::mutex mutex;
    QStringList metadata;

    bool connect() override
    {
        if (refuse.load()) {
            m_error = QStringLiteral("connection refused");
            return false;
        }
        connected = true;
        ++connects;
        return true;
    }
    void disconnect() override
    {
        if (connected.exchange(false))
            ++disconnects;
    }
    bool isConnected() const override { return connected.load(); }
    bool send(const uint8_t *, size_t size) override
    {
        const int64_t limit = dropAfterBytes.load();
        if (limit >= 0 && int64_t(bytes.load() + size) > limit) {
            dropAfterBytes = -1;
            connected = false;
            m_error = QStringLiteral("broken pipe");
            return false;
        }
        bytes += size;
        return true;
    }
    bool setMetadata(const QString &song) override
    {
        std::lock_guard lock(mutex);
        metadata << song;
        return true;
    }
    QString describe() const override { return QStringLiteral("fake"); }
    QStringList metas()
    {
        std::lock_guard lock(mutex);
        return metadata;
    }
};

struct Rig {
    AudioEngine engine;
    NullBackend backend{NullBackend::Mode::Realtime, 48000, 480};
    Playout playout{engine, nullptr};
    FakeSink *sink = nullptr;
    std::unique_ptr<StreamOutput> out;

    explicit Rig(std::chrono::milliseconds standby = -1ms)
    {
        backend.start(&engine);
        auto s = std::make_unique<FakeSink>();
        sink = s.get();
        out = std::make_unique<StreamOutput>(engine, std::make_unique<PcmEncoder>(), std::move(s), 1536);
        out->setBackoff({1});
        out->setStandbyTolerance(standby);
    }
    ~Rig()
    {
        out->stop();
        backend.stop();
    }
    // Roda o laço de controle por `ms` de tempo real.
    void pump(int ms)
    {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            playout.poll();
            QTest::qWait(5);
        }
    }
    void addTrack(float v, int64_t ms)
    {
        QueueEntry e;
        e.title = QString::number(v);
        e.decoder = constTrack(v, ms);
        playout.player(0).append(e);
    }
};

constexpr double kBytesPerSec = 48000.0 * 2 * 2; // PCM s16 estéreo

} // namespace

class TestStreamOutput : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { TrackStream::setPollIntervalMicros(1000); }

    // Trocas de faixa e de player não reconectam: um só fluxo contínuo.
    void continuousAcrossTracks()
    {
        Rig r;
        for (int i = 0; i < 4; ++i)
            r.addTrack(0.1f * float(i + 1), 400);
        QVERIFY(r.out->start());
        r.playout.player(0).play();
        r.pump(2000);
        QCOMPARE(r.sink->connects.load(), 1);
        QCOMPARE(r.sink->disconnects.load(), 0);
        const double secs = double(r.sink->bytes.load()) / kBytesPerSec;
        QVERIFY2(secs > 1.6 && secs < 2.2, qPrintable(QString::number(secs)));
        QCOMPARE(r.out->stats().state, StreamOutput::State::Connected);
    }

    // Motor travado: o envio completa com silêncio no ritmo do relógio e não cai.
    void engineStallKeepsConnection()
    {
        Rig r;
        r.addTrack(0.5f, 10000);
        QVERIFY(r.out->start());
        r.playout.player(0).play();
        r.pump(500);
        const uint64_t before = r.sink->bytes.load();
        r.backend.setStalled(true);
        r.pump(1500);
        r.backend.setStalled(false);
        r.pump(300);
        const auto st = r.out->stats();
        QCOMPARE(r.sink->connects.load(), 1);
        QVERIFY2(st.silenceFilledFrames > 48000, qPrintable(QString::number(st.silenceFilledFrames)));
        const double secs = double(r.sink->bytes.load() - before) / kBytesPerSec;
        QVERIFY2(secs > 1.4 && secs < 2.2, qPrintable(QString::number(secs)));
    }

    void reconnectsAfterDrop()
    {
        Rig r;
        QVERIFY(r.out->start());
        r.pump(300);
        r.sink->dropAfterBytes = int64_t(r.sink->bytes.load() + 10000);
        r.pump(300);
        QVERIFY(r.out->stats().state == StreamOutput::State::Retrying);
        r.pump(1500); // backoff de 1 s nos testes
        QCOMPARE(r.sink->connects.load(), 2);
        QCOMPARE(r.out->stats().state, StreamOutput::State::Connected);
        QVERIFY(r.out->stats().failures >= 1);
    }

    void retriesWhileServerRefuses()
    {
        Rig r;
        r.sink->refuse = true;
        QVERIFY(r.out->start());
        r.pump(2500);
        QCOMPARE(r.sink->connects.load(), 0);
        QVERIFY(r.out->stats().failures >= 2);
        QVERIFY(r.out->stats().retryingForMs > 1500);
        r.sink->refuse = false;
        r.pump(1500);
        QCOMPARE(r.sink->connects.load(), 1);
    }

    void metadataWithoutReconnect()
    {
        Rig r;
        QVERIFY(r.out->start());
        r.pump(200);
        r.out->setMetadata(QStringLiteral("Artista - Título"));
        r.pump(200);
        QCOMPARE(r.sink->metas(), QStringList{"Artista - Título"});
        QCOMPARE(r.sink->connects.load(), 1);
        // Depois de uma queda, o título atual é reenviado.
        r.sink->dropAfterBytes = int64_t(r.sink->bytes.load() + 1000);
        r.pump(1800);
        QCOMPARE(r.sink->connects.load(), 2);
        QCOMPARE(r.sink->metas().size(), 2);
    }

    // Com tudo parado, mantém o silêncio pelo tempo de tolerância, desconecta e
    // reconecta sozinho ao dar play.
    void standbyAfterTolerance()
    {
        Rig r(700ms);
        r.addTrack(0.5f, 2000);
        r.addTrack(0.5f, 3000);
        QVERIFY(r.out->start());
        r.playout.player(0).play();
        r.pump(200);
        r.playout.player(0).stop();
        r.pump(400);
        QVERIFY(r.sink->isConnected()); // ainda dentro da tolerância
        r.pump(800);
        QCOMPARE(r.out->stats().state, StreamOutput::State::Standby);
        QVERIFY(!r.sink->isConnected());
        r.playout.player(0).play();
        r.pump(300);
        QVERIFY(r.sink->isConnected());
        QCOMPARE(r.sink->connects.load(), 2);
    }
};

QTEST_GUILESS_MAIN(TestStreamOutput)
#include "tst_streamoutput.moc"
