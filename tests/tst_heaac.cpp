// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// HE-AAC pelo processo fdkaac (seção 12.1): o som nunca para de sair, e um encoder
// travado é percebido e trocado depressa, antes de o servidor derrubar a conexão.
#include <QtTest>

#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>

#include <cmath>
#include <csignal>
#include <functional>
#include <limits>
#include <thread>
#include <vector>

#include "encode/FdkaacProcessEncoder.h"

using namespace brs;

namespace {

constexpr int kRate = 48000;
constexpr int kChunk = 1024;

struct Fed {
    bool ok = true;        // o encoder não falhou
    qint64 failedAtMs = -1; // quando falhou
    qint64 maxGapMs = 0;   // maior tempo sem sair nenhum byte
    size_t bytes = 0;
};

// Manda áudio no ritmo do relógio, como numa transmissão. `sample(t)` com t em segundos.
Fed feed(FdkaacProcessEncoder &enc, double seconds, const std::function<float(double)> &sample)
{
    Fed r;
    std::vector<float> pcm(kChunk * 2);
    std::vector<uint8_t> out;
    QElapsedTimer clock;
    clock.start();
    qint64 lastOut = 0;
    const int chunks = int(seconds * kRate / kChunk);
    for (int c = 0; c < chunks; ++c) {
        for (int i = 0; i < kChunk; ++i)
            pcm[size_t(i) * 2] = pcm[size_t(i) * 2 + 1] = sample(double(c * kChunk + i) / kRate);
        out.clear();
        if (!enc.encode(pcm.data(), kChunk, out)) {
            r.ok = false;
            r.failedAtMs = clock.elapsed();
            return r;
        }
        const qint64 now = clock.elapsed();
        if (!out.empty()) {
            r.maxGapMs = std::max(r.maxGapMs, now - lastOut);
            lastOut = now;
            r.bytes += out.size();
        }
        const qint64 due = qint64(1000.0 * (c + 1) * kChunk / kRate);
        if (due > now)
            QThread::msleep(ulong(due - now));
    }
    r.maxGapMs = std::max(r.maxGapMs, clock.elapsed() - lastOut);
    return r;
}

float tone(double t) { return 0.3f * float(std::sin(2.0 * M_PI * 440.0 * t)); }

} // namespace

class TestHeAac : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        std::signal(SIGPIPE, SIG_IGN);
        if (!FdkaacProcessEncoder::available())
            QSKIP("fdkaac não instalado");
    }

    // Qualquer som sai no ritmo dos blocos do fdkaac (4096 bytes: 0,7 s em 48 kbps, 1,4 s em
    // 24), inclusive o que nunca cruza o zero (uma entrada com desvio constante): o servidor
    // derruba quem fica 10 s calado.
    void neverGoesQuiet_data()
    {
        QTest::addColumn<int>("kbps");
        QTest::addColumn<int>("kind");
        for (int kbps : {48, 24}) {
            QTest::addRow("som %d", kbps) << kbps << 0;
            QTest::addRow("silêncio %d", kbps) << kbps << 1;
            QTest::addRow("valor constante %d", kbps) << kbps << 2;
            QTest::addRow("ruído baixo com desvio %d", kbps) << kbps << 3;
        }
    }
    void neverGoesQuiet()
    {
        QFETCH(int, kbps);
        QFETCH(int, kind);
        FdkaacProcessEncoder enc(false);
        QVERIFY2(enc.open(kRate, 2, kbps), qPrintable(enc.errorString()));
        uint32_t seed = 1;
        const Fed r = feed(enc, 6.0, [&](double t) {
            switch (kind) {
            case 0: return tone(t);
            case 1: return 0.0f;
            case 2: return 0.01f;
            default: seed = seed * 1664525u + 1013904223u; return 0.01f + 0.002f * float(seed >> 16) / 65536.0f;
            }
        });
        qInfo("%d kbps: %zu bytes, maior pausa %lld ms", kbps, r.bytes, (long long)r.maxGapMs);
        QVERIFY2(r.ok, qPrintable(enc.errorString()));
        QVERIFY2(r.maxGapMs <= 4096 * 8 / kbps + 500, qPrintable(QStringLiteral("%1 ms sem sair nada").arg(r.maxGapMs)));
    }

    // Valores inválidos (NaN, infinito) e acima do máximo não derrubam o encoder.
    void badSamplesAreHarmless()
    {
        FdkaacProcessEncoder enc(false);
        QVERIFY(enc.open(kRate, 2, 48));
        int n = 0;
        const Fed r = feed(enc, 3.0, [&](double t) {
            switch (++n % 5) {
            case 0: return std::numeric_limits<float>::quiet_NaN();
            case 1: return std::numeric_limits<float>::infinity();
            case 2: return -7.0f;
            default: return tone(t);
            }
        });
        QVERIFY(r.ok);
        QVERIFY(r.bytes > 0);
    }

    // Processo parado (não lê nem escreve): percebido e encerrado em menos de 2,5 s.
    void frozenProcessIsGivenUpQuickly()
    {
        FdkaacProcessEncoder enc(false);
        QVERIFY(enc.open(kRate, 2, 48));
        QVERIFY(feed(enc, 2.0, tone).ok);
        QCOMPARE(::kill(enc.pid(), SIGSTOP), 0);
        QElapsedTimer t;
        t.start();
        const Fed r = feed(enc, 10.0, tone);
        const qint64 noticed = t.elapsed();
        enc.close();
        const qint64 closed = t.elapsed();
        qInfo("percebeu em %lld ms, encerrou em %lld ms", (long long)noticed, (long long)closed);
        QVERIFY(!r.ok);
        QVERIFY2(closed < 2500, qPrintable(QStringLiteral("%1 ms").arg(closed)));
        QVERIFY(enc.open(kRate, 2, 48));
        QVERIFY(feed(enc, 2.0, tone).bytes > 0);
    }

    // Processo que lê tudo e não devolve nada: também conta como travado.
    void deafProcessIsNoticed()
    {
        QTemporaryDir dir;
        QFile f(dir.filePath(QStringLiteral("fdkaac")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\nexec cat >/dev/null\n");
        f.close();
        f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", dir.path().toLocal8Bit() + ':' + path);
        FdkaacProcessEncoder enc(false);
        const bool opened = enc.open(kRate, 2, 48);
        qputenv("PATH", path);
        QVERIFY(opened);
        const Fed r = feed(enc, 8.0, tone);
        QVERIFY2(!r.ok, "ninguém percebeu, em 8 s, que não sai nada");
        qInfo("percebeu em %lld ms", (long long)r.failedAtMs);
        QVERIFY(r.failedAtMs > 1500 && r.failedAtMs < 4000);
    }

    // Ficar sem mandar áudio (standby) não é travamento.
    void aPauseInTheAudioIsNotAStall()
    {
        FdkaacProcessEncoder enc(false);
        QVERIFY(enc.open(kRate, 2, 24));
        QVERIFY(feed(enc, 1.0, tone).ok);
        QTest::qSleep(5000);
        const Fed r = feed(enc, 4.0, tone);
        QVERIFY2(r.ok, qPrintable(enc.errorString()));
        QVERIFY(r.bytes > 0);
    }
};

QTEST_GUILESS_MAIN(TestHeAac)
#include "tst_heaac.moc"
