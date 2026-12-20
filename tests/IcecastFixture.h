// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Icecast próprio em 127.0.0.1 para os testes, e um ouvinte HTTP simples.
#pragma once

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include <csignal>
#include <sys/prctl.h>
#include <unistd.h>

namespace {

int freePort()
{
    QTcpServer s;
    s.listen(QHostAddress::LocalHost, 0);
    return s.serverPort();
}

class Icecast {
public:
    QTemporaryDir dir;
    int port = freePort();
    QString password = QStringLiteral("teste-brstream");
    QProcess proc;

    bool start()
    {
        QDir().mkpath(dir.filePath(QStringLiteral("log")));
        const QString cfg = QStringLiteral(R"(<icecast>
  <location>teste</location><admin>teste@localhost</admin>
  <limits><clients>20</clients><sources>4</sources><queue-size>524288</queue-size>
    <client-timeout>30</client-timeout><header-timeout>15</header-timeout>
    <source-timeout>10</source-timeout><burst-size>65535</burst-size></limits>
  <authentication><source-password>%1</source-password><relay-password>%1</relay-password>
    <admin-user>admin</admin-user><admin-password>%1</admin-password></authentication>
  <hostname>127.0.0.1</hostname>
  <listen-socket><port>%2</port><bind-address>127.0.0.1</bind-address><shoutcast-mount>/sc</shoutcast-mount></listen-socket>
  <fileserve>1</fileserve>
  <paths><basedir>%3</basedir><logdir>%3/log</logdir><webroot>/usr/share/icecast2/web</webroot>
    <adminroot>/usr/share/icecast2/admin</adminroot><pidfile>%3/icecast.pid</pidfile></paths>
  <logging><accesslog>access.log</accesslog><errorlog>error.log</errorlog><loglevel>3</loglevel></logging>
  <security><chroot>0</chroot></security>
</icecast>
)")
                                .arg(password)
                                .arg(port)
                                .arg(dir.path());
        QFile f(dir.filePath(QStringLiteral("icecast.xml")));
        if (!f.open(QIODevice::WriteOnly))
            return false;
        f.write(cfg.toUtf8());
        f.close();
        proc.setProgram(QStandardPaths::findExecutable(QStringLiteral("icecast2")));
        proc.setArguments({QStringLiteral("-c"), f.fileName()});
        proc.setProcessChannelMode(QProcess::MergedChannels);
        // Se o teste morrer sem passar pelo destrutor (kill -9, tempo esgotado,
        // queda), o Icecast morre junto em vez de ficar rodando sozinho.
        const pid_t parent = ::getpid();
        proc.setChildProcessModifier([parent] {
            ::prctl(PR_SET_PDEATHSIG, SIGTERM);
            if (::getppid() != parent)
                ::_exit(1);
        });
        proc.start();
        if (!proc.waitForStarted(5000))
            return false;
        for (int i = 0; i < 100; ++i) {
            QTcpSocket s;
            s.connectToHost(QHostAddress::LocalHost, quint16(port));
            if (s.waitForConnected(100))
                return true;
            QTest::qWait(50);
        }
        return false;
    }
    void stop()
    {
        proc.terminate();
        if (!proc.waitForFinished(5000))
            proc.kill();
        proc.waitForFinished(2000);
    }
    QString errorLog() const
    {
        QFile f(dir.filePath(QStringLiteral("log/error.log")));
        f.open(QIODevice::ReadOnly);
        return QString::fromUtf8(f.readAll());
    }
    ~Icecast() { stop(); }
};

[[maybe_unused]] QJsonObject statusJson(int port)
{
    QNetworkAccessManager nam;
    QNetworkReply *r = nam.get(QNetworkRequest(QUrl(QStringLiteral("http://127.0.0.1:%1/status-json.xsl").arg(port))));
    QSignalSpy done(r, &QNetworkReply::finished);
    done.wait(5000);
    // O status-json do Icecast 2.4 às vezes sai com "title": - escapa só o necessário.
    const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
    r->deleteLater();
    return o.value(QStringLiteral("icestats")).toObject();
}

[[maybe_unused]] QJsonObject sourceObject(const QJsonObject &icestats)
{
    const QJsonValue src = icestats.value(QStringLiteral("source"));
    if (src.isArray())
        return src.toArray().first().toObject();
    return src.toObject();
}

// Um ouvinte HTTP simples que conta bytes e anota se caiu.
struct Listener : QObject {
    QTcpSocket sock;
    qint64 bytes = 0;
    bool dropped = false;
    Listener(int port, const QString &mount)
    {
        connect(&sock, &QTcpSocket::readyRead, this, [this] { bytes += sock.readAll().size(); });
        connect(&sock, &QTcpSocket::disconnected, this, [this] { dropped = true; });
        sock.connectToHost(QHostAddress::LocalHost, quint16(port));
        sock.waitForConnected(2000);
        sock.write(QStringLiteral("GET %1 HTTP/1.0\r\nHost: 127.0.0.1\r\nUser-Agent: brstream-test\r\n\r\n").arg(mount).toLatin1());
    }
};


} // namespace
