// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/SingleInstance.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>

namespace brs {

namespace {
constexpr qint64 kMaxRequest = 4 * 1024 * 1024;

QString lockPath(const QString &dataDir)
{
    QDir().mkpath(dataDir);
    return dataDir + QStringLiteral("/brstream.lock");
}
} // namespace

SingleInstance::SingleInstance(const QString &dataDir)
    : m_name(QStringLiteral("brstream-")
             + QString::fromLatin1(QCryptographicHash::hash(QDir::cleanPath(QDir(dataDir).absolutePath()).toUtf8(), QCryptographicHash::Sha256)
                                       .toHex()
                                       .left(24))),
      m_lock(lockPath(dataDir))
{
    m_lock.setStaleLockTime(0); // só é abandonado se o processo não existe mais
}

bool SingleInstance::acquire() { return m_lock.tryLock(0); }

void SingleInstance::listen(std::function<void(const QStringList &)> onOpen)
{
    m_onOpen = std::move(onOpen);
    m_server.setSocketOptions(QLocalServer::UserAccessOption); // só o mesmo usuário
    QLocalServer::removeServer(m_name);                        // sobra de uma queda (Unix)
    QObject::connect(&m_server, &QLocalServer::newConnection, &m_server, [this] { serve(); });
    m_server.listen(m_name);
}

// Protocolo: quem atende manda o número do seu processo; quem chama manda uma lista JSON numa
// linha; quem atende responde "ok".
void SingleInstance::serve()
{
    while (QLocalSocket *s = m_server.nextPendingConnection()) {
        QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
        s->write(QByteArray::number(QCoreApplication::applicationPid()) + '\n');
        QObject::connect(s, &QLocalSocket::readyRead, &m_server, [this, s] {
            if (!s->canReadLine()) {
                if (s->bytesAvailable() > kMaxRequest)
                    s->abort();
                return;
            }
            QStringList files;
            for (const QJsonValue &v : QJsonDocument::fromJson(s->readLine()).array())
                files << v.toString();
            s->write("ok\n");
            s->flush();
            if (m_onOpen)
                m_onOpen(files);
        });
    }
}

bool SingleInstance::forward(const QStringList &files, int timeoutMs)
{
    QLocalSocket s;
    s.connectToServer(m_name);
    if (!s.waitForConnected(timeoutMs))
        return false;
    const auto readLine = [&] {
        while (!s.canReadLine())
            if (!s.waitForReadyRead(timeoutMs))
                return QByteArray();
        return s.readLine().trimmed();
    };
    if (readLine().toLongLong() <= 0)
        return false;
    s.write(QJsonDocument(QJsonArray::fromStringList(files)).toJson(QJsonDocument::Compact) + '\n');
    s.flush();
    return readLine() == "ok";
}

} // namespace brs
