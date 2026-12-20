// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>

#include <atomic>
#include <thread>

#include "engine/RingBuffer.h"

using namespace brs;

class TestRingBuffer : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void capacityIsPowerOfTwo()
    {
        RingBuffer<float> rb(1000);
        QCOMPARE(rb.capacity(), size_t(1024));
        QCOMPARE(rb.writeAvailable(), size_t(1024));
        QCOMPARE(rb.readAvailable(), size_t(0));
    }

    void writeReadWrapAround()
    {
        RingBuffer<int> rb(8);
        int in[8], out[8];
        for (int round = 0; round < 50; ++round) {
            const int n = 1 + round % 7;
            for (int i = 0; i < n; ++i)
                in[i] = round * 100 + i;
            QCOMPARE(rb.write(in, size_t(n)), size_t(n));
            QCOMPARE(rb.readAvailable(), size_t(n));
            QCOMPARE(rb.read(out, 8), size_t(n));
            for (int i = 0; i < n; ++i)
                QCOMPARE(out[i], in[i]);
        }
    }

    void fullAndEmpty()
    {
        RingBuffer<int> rb(4);
        int v[6] = {1, 2, 3, 4, 5, 6};
        QCOMPARE(rb.write(v, 6), size_t(4)); // só cabe 4
        QCOMPARE(rb.writeAvailable(), size_t(0));
        int out[6];
        QCOMPARE(rb.read(out, 6), size_t(4));
        QCOMPARE(out[3], 4);
        QCOMPARE(rb.read(out, 6), size_t(0));
    }

    void zerosAndSkip()
    {
        RingBuffer<float> rb(16);
        float one[4] = {1, 1, 1, 1};
        rb.write(one, 4);
        rb.writeZeros(4);
        QCOMPARE(rb.skip(2), size_t(2));
        float out[8];
        QCOMPARE(rb.read(out, 8), size_t(6));
        QCOMPARE(out[1], 1.0f);
        QCOMPARE(out[2], 0.0f);
        rb.write(one, 3);
        rb.drain();
        QCOMPARE(rb.readAvailable(), size_t(0));
    }

    // Um produtor e um consumidor em threads diferentes: a sequência chega
    // inteira e na ordem.
    void concurrentSpsc()
    {
        RingBuffer<uint32_t> rb(1024);
        constexpr uint32_t total = 5'000'000;
        std::atomic<bool> ok{true};
        std::thread producer([&] {
            uint32_t next = 0;
            uint32_t buf[97];
            while (next < total) {
                const uint32_t n = std::min<uint32_t>(97, total - next);
                for (uint32_t i = 0; i < n; ++i)
                    buf[i] = next + i;
                size_t done = 0;
                while (done < n)
                    done += rb.write(buf + done, n - done);
                next += n;
            }
        });
        uint32_t expected = 0;
        uint32_t buf[61];
        while (expected < total) {
            const size_t n = rb.read(buf, 61);
            for (size_t i = 0; i < n; ++i) {
                if (buf[i] != expected++)
                    ok = false;
            }
        }
        producer.join();
        QVERIFY(ok.load());
    }

    void spscQueue()
    {
        struct Msg {
            int a;
            double b;
        };
        SpscQueue<Msg> q(4);
        QVERIFY(q.push({1, 1.5}));
        QVERIFY(q.push({2, 2.5}));
        Msg m{};
        QVERIFY(q.pop(m));
        QCOMPARE(m.a, 1);
        QVERIFY(q.pop(m));
        QCOMPARE(m.b, 2.5);
        QVERIFY(!q.pop(m));
    }

    // O leitor nunca vê um estado montado pela metade.
    void tripleBufferConsistency()
    {
        struct State {
            uint64_t a = 0;
            uint64_t data[32]{};
            uint64_t b = 0;
        };
        TripleBuffer<State> tb;
        std::atomic<bool> stop{false};
        std::thread writer([&] {
            for (uint64_t i = 1; !stop.load(); ++i) {
                State &s = tb.writeBuffer();
                s.a = i;
                for (auto &d : s.data)
                    d = i;
                s.b = i;
                tb.publish();
            }
        });
        uint64_t last = 0;
        bool consistent = true;
        bool monotonic = true;
        for (int i = 0; i < 2'000'000; ++i) {
            if (tb.update()) {
                const State &s = tb.readBuffer();
                if (s.a != s.b || s.data[17] != s.a)
                    consistent = false;
                if (s.a < last)
                    monotonic = false;
                last = s.a;
            }
        }
        stop = true;
        writer.join();
        QVERIFY(consistent);
        QVERIFY(monotonic);
        QVERIFY(last > 0);
    }
};

QTEST_GUILESS_MAIN(TestRingBuffer)
#include "tst_ringbuffer.moc"
