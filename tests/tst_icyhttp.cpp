// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Cliente de envio próprio no SHOUTcast v1, contra um servidor falso em 127.0.0.1.
// O envio de verdade está no tst_icecast e no tst_encoders.
#include <QtTest>

#include <QTcpServer>
#include <QTcpSocket>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "stream/IcyHttpSink.h"

using namespace brs;

namespace {

// Lê até `until` e responde.
struct Step {
    QByteArray until;
    QByteArray reply;
};
using Steps = std::vector<Step>;

// Atende uma conexão, numa thread, seguindo os passos dados, e guarda o que recebeu.
class FakeServer {
public:
    explicit FakeServer(const Steps &steps)
    {
        std::atomic<bool> ready{false};
        m_thread = std::thread([this, &ready, steps] {
            QTcpServer srv;
            srv.listen(QHostAddress::LocalHost, 0);
            port = srv.serverPort();
            ready = true;
            if (!srv.waitForNewConnection(5000))
                return;
            std::unique_ptr<QTcpSocket> s(srv.nextPendingConnection());
            for (const Step &step : steps) {
                const qsizetype from = received.size();
                while (received.indexOf(step.until, from) < 0) {
                    if (!s->waitForReadyRead(8000))
                        return; // o que faltava não veio: um servidor de verdade fica calado
                    received += s->readAll();
                }
                s->write(step.reply);
                s->waitForBytesWritten(2000);
            }
            while (s->state() == QAbstractSocket::ConnectedState && s->waitForReadyRead(3000))
                received += s->readAll();
            received += s->readAll();
        });
        while (!ready)
            std::this_thread::yield();
    }
    ~FakeServer() { finish(); }
    void finish()
    {
        if (m_thread.joinable())
            m_thread.join();
    }
    int port = 0;
    QByteArray received; // só depois do finish()

private:
    std::thread m_thread;
};

ServerConfig config(int port)
{
    ServerConfig c;
    c.host = QStringLiteral("127.0.0.1");
    c.port = port;
    c.mount = QStringLiteral("/aovivo");
    c.user = QStringLiteral("source");
    c.password = QStringLiteral("segredo");
    c.name = QStringLiteral("Rádio Ação");
    c.bitrateKbps = 128;
    return c;
}

const QByteArray kEnd = "\r\n\r\n";
const uint8_t kData[] = {'A', 'A', 'C', '-', 'd', 'a', 't', 'a'};

} // namespace

class TestIcyHttp : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void shoutcastV1AnswersToPassword()
    {
        FakeServer srv(Steps{{"\r\n", "OK2\r\nicy-caps:11\r\n\r\n"}, {kEnd, ""}});
        ServerConfig c = config(srv.port - 1); // o source fala com a porta base + 1
        c.protocol = ServerConfig::Protocol::Shoutcast1;
        IcyHttpSink sink(c, QStringLiteral("audio/aac"), 48000, 2);
        QVERIFY2(sink.connect(), qPrintable(sink.errorString()));
        QVERIFY(sink.send(kData, sizeof kData));
        sink.disconnect();
        srv.finish();
        const QByteArray r = srv.received;
        QVERIFY(r.startsWith("segredo\r\n"));
        QVERIFY(r.contains("icy-br:128\r\n"));
        QVERIFY(r.contains("content-type:audio/aac\r\n"));
        QVERIFY(r.endsWith("AAC-data"));
    }

    // O Icecast 2.5 só responde à senha depois de receber os cabeçalhos.
    void shoutcastV1AnswersAfterHeaders()
    {
        FakeServer srv(Steps{{kEnd, "OK2\r\nicy-caps:11\r\n\r\n"}});
        ServerConfig c = config(srv.port - 1);
        c.protocol = ServerConfig::Protocol::Shoutcast1;
        IcyHttpSink sink(c, QStringLiteral("audio/aacp"), 48000, 2);
        QVERIFY2(sink.connect(), qPrintable(sink.errorString()));
        QVERIFY(sink.send(kData, sizeof kData));
        sink.disconnect();
        srv.finish();
        const QByteArray r = srv.received;
        QCOMPARE(int(r.count("icy-name:")), 1); // os cabeçalhos vão uma vez só
        QVERIFY(r.endsWith("content-type:audio/aacp\r\n\r\nAAC-data"));
    }

    void shoutcastV1WrongPassword()
    {
        FakeServer srv(Steps{{"\r\n", "invalid password\r\n"}});
        ServerConfig c = config(srv.port - 1);
        c.protocol = ServerConfig::Protocol::Shoutcast1;
        IcyHttpSink sink(c, QStringLiteral("audio/aac"), 48000, 2);
        QVERIFY(!sink.connect());
        QVERIFY(sink.errorString().contains(QStringLiteral("senha recusada")));
        srv.finish();
        QVERIFY(!srv.received.contains("icy-name:"));
    }
};

QTEST_GUILESS_MAIN(TestIcyHttp)
#include "tst_icyhttp.moc"
