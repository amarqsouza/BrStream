// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stream/IcyHttpSink.h"

#include <QSslSocket>
#include <QTcpSocket>
#include <QUrl>

namespace brs {

namespace {
constexpr int kTimeout = 5000;
constexpr int kShoutcastPatience = 2000; // ms; um servidor distante responde bem antes

std::unique_ptr<QTcpSocket> makeSocket(bool tls)
{
    if (tls)
        return std::make_unique<QSslSocket>();
    return std::make_unique<QTcpSocket>();
}

bool openSocket(QTcpSocket &s, const QString &host, int port, bool tls)
{
    if (tls)
        static_cast<QSslSocket &>(s).connectToHostEncrypted(host, quint16(port));
    else
        s.connectToHost(host, quint16(port));
    if (!s.waitForConnected(kTimeout))
        return false;
    if (tls && !static_cast<QSslSocket &>(s).waitForEncrypted(kTimeout))
        return false;
    return true;
}
} // namespace

IcyHttpSink::IcyHttpSink(ServerConfig cfg, QString mime, int sampleRate, int channels)
    : m_cfg(std::move(cfg)), m_mime(std::move(mime)), m_rate(sampleRate), m_channels(channels)
{
}

IcyHttpSink::~IcyHttpSink() { disconnect(); }

bool IcyHttpSink::isConnected() const { return m_sock && m_sock->state() == QAbstractSocket::ConnectedState; }

void IcyHttpSink::disconnect()
{
    if (m_sock) {
        m_sock->abort();
        m_sock.reset();
    }
}

QByteArray IcyHttpSink::readLine(int timeoutMs)
{
    while (!m_sock->canReadLine()) {
        if (!m_sock->waitForReadyRead(timeoutMs))
            return {};
    }
    return m_sock->readLine().trimmed();
}

bool IcyHttpSink::connect()
{
    disconnect();
    return m_cfg.protocol == ServerConfig::Protocol::Shoutcast1 ? connectShoutcast() : connectIcecast();
}

bool IcyHttpSink::connectIcecast()
{
    m_sock = makeSocket(m_cfg.tls);
    if (!openSocket(*m_sock, m_cfg.host, m_cfg.port, m_cfg.tls)) {
        m_error = m_sock->errorString();
        disconnect();
        return false;
    }
    const QByteArray auth = (m_cfg.user + QLatin1Char(':') + m_cfg.password).toUtf8().toBase64();
    QByteArray req = "PUT " + QUrl::toPercentEncoding(m_cfg.mount.isEmpty() ? QStringLiteral("/") : m_cfg.mount, "/")
                     + " HTTP/1.1\r\n";
    req += "Host: " + m_cfg.host.toUtf8() + ':' + QByteArray::number(m_cfg.port) + "\r\n";
    req += "Authorization: Basic " + auth + "\r\n";
    req += "User-Agent: BrStream/" BRSTREAM_VERSION "\r\n";
    req += "Content-Type: " + m_mime.toUtf8() + "\r\n";
    req += "Ice-Public: " + QByteArray(m_cfg.isPublic ? "1" : "0") + "\r\n";
    if (!m_cfg.name.isEmpty())
        req += "Ice-Name: " + m_cfg.name.toUtf8() + "\r\n";
    if (!m_cfg.description.isEmpty())
        req += "Ice-Description: " + m_cfg.description.toUtf8() + "\r\n";
    if (!m_cfg.genre.isEmpty())
        req += "Ice-Genre: " + m_cfg.genre.toUtf8() + "\r\n";
    if (!m_cfg.url.isEmpty())
        req += "Ice-Url: " + m_cfg.url.toUtf8() + "\r\n";
    req += "Ice-Audio-Info: bitrate=" + QByteArray::number(m_cfg.bitrateKbps) + ";samplerate=" + QByteArray::number(m_rate)
           + ";channels=" + QByteArray::number(m_channels) + "\r\n";
    req += "Expect: 100-continue\r\n\r\n";
    m_sock->write(req);
    m_sock->waitForBytesWritten(kTimeout);
    const QByteArray status = readLine(kTimeout);
    const QList<QByteArray> parts = status.split(' ');
    const int code = parts.size() > 1 ? parts[1].toInt() : 0;
    if (code != 100 && code != 200) {
        m_error = status.isEmpty() ? QStringLiteral("sem resposta do servidor")
                                   : (code == 401 ? QStringLiteral("senha recusada pelo servidor") : QString::fromUtf8(status));
        disconnect();
        return false;
    }
    // Descarta o resto dos cabeçalhos da resposta.
    while (m_sock->canReadLine() && !m_sock->readLine().trimmed().isEmpty()) {
    }
    return true;
}

bool IcyHttpSink::connectShoutcast()
{
    // SHOUTcast v1: o source fala com a porta base + 1.
    m_sock = makeSocket(false);
    if (!openSocket(*m_sock, m_cfg.host, m_cfg.port + 1, false)) {
        m_error = m_sock->errorString();
        disconnect();
        return false;
    }
    QByteArray h;
    h += "icy-name:" + m_cfg.name.toUtf8() + "\r\n";
    h += "icy-genre:" + m_cfg.genre.toUtf8() + "\r\n";
    h += "icy-url:" + m_cfg.url.toUtf8() + "\r\n";
    h += "icy-pub:" + QByteArray(m_cfg.isPublic ? "1" : "0") + "\r\n";
    h += "icy-br:" + QByteArray::number(m_cfg.bitrateKbps) + "\r\n";
    h += "content-type:" + m_mime.toUtf8() + "\r\n\r\n";

    m_sock->write(m_cfg.password.toUtf8() + "\r\n");
    m_sock->waitForBytesWritten(kTimeout);
    // O SHOUTcast responde à senha antes dos cabeçalhos. O Icecast 2.5, na porta
    // compatível, só responde depois deles: sem resposta logo, manda e espera de novo.
    QByteArray ok = readLine(kShoutcastPatience);
    const bool headersSent = ok.isEmpty() && isConnected();
    if (headersSent) {
        m_sock->write(h);
        m_sock->waitForBytesWritten(kTimeout);
        ok = readLine(kTimeout);
    }
    if (!ok.startsWith("OK")) {
        m_error = ok.isEmpty() ? QStringLiteral("sem resposta do servidor") : QStringLiteral("senha recusada (%1)").arg(QString::fromUtf8(ok));
        disconnect();
        return false;
    }
    while (m_sock->canReadLine() || m_sock->waitForReadyRead(200)) {
        if (m_sock->readLine().trimmed().isEmpty())
            break;
    }
    if (headersSent)
        return true;
    m_sock->write(h);
    return m_sock->waitForBytesWritten(kTimeout);
}

bool IcyHttpSink::send(const uint8_t *data, size_t size)
{
    if (!isConnected())
        return false;
    if (m_sock->write(reinterpret_cast<const char *>(data), qint64(size)) != qint64(size)) {
        m_error = m_sock->errorString();
        disconnect();
        return false;
    }
    // Esvazia o buffer do socket; uma rede travada não segura o áudio (só este encoder).
    while (m_sock->bytesToWrite() > 0) {
        if (!m_sock->waitForBytesWritten(kTimeout)) {
            m_error = m_sock->errorString();
            disconnect();
            return false;
        }
    }
    // O servidor fechou?
    if (m_sock->state() != QAbstractSocket::ConnectedState) {
        m_error = QStringLiteral("o servidor fechou a conexão");
        disconnect();
        return false;
    }
    return true;
}

int IcyHttpSink::httpGet(const QString &host, int port, bool tls, const QByteArray &path, const QByteArray &extra,
                         QByteArray *body, int timeoutMs)
{
    auto s = makeSocket(tls);
    if (!openSocket(*s, host, port, tls))
        return -1;
    s->write("GET " + path + " HTTP/1.0\r\nHost: " + host.toUtf8() + "\r\n" + extra + "\r\n");
    s->waitForBytesWritten(timeoutMs);
    QByteArray all;
    while (s->waitForReadyRead(timeoutMs))
        all += s->readAll();
    all += s->readAll();
    const int eol = int(all.indexOf("\r\n"));
    const QList<QByteArray> parts = all.left(eol).split(' ');
    if (body) {
        const int sep = int(all.indexOf("\r\n\r\n"));
        *body = sep >= 0 ? all.mid(sep + 4) : QByteArray();
    }
    return parts.size() > 1 ? parts[1].toInt() : -1;
}

bool IcyHttpSink::setMetadata(const QString &song)
{
    const QByteArray s = QUrl::toPercentEncoding(song);
    int code;
    if (m_cfg.protocol == ServerConfig::Protocol::Shoutcast1) {
        // O SHOUTcast só aceita navegadores no admin.cgi.
        code = httpGet(m_cfg.host, m_cfg.port, false,
                       "/admin.cgi?pass=" + QUrl::toPercentEncoding(m_cfg.password) + "&mode=updinfo&song=" + s,
                       "User-Agent: Mozilla/5.0 (BrStream)\r\n");
    } else {
        const QByteArray auth = (m_cfg.user + QLatin1Char(':') + m_cfg.password).toUtf8().toBase64();
        code = httpGet(m_cfg.host, m_cfg.port, m_cfg.tls,
                       "/admin/metadata?mount=" + QUrl::toPercentEncoding(m_cfg.mount) + "&mode=updinfo&charset=UTF-8&song=" + s,
                       "Authorization: Basic " + auth + "\r\nUser-Agent: BrStream/" BRSTREAM_VERSION "\r\n");
    }
    if (code != 200) {
        m_error = QStringLiteral("metadados recusados (HTTP %1)").arg(code);
        return false;
    }
    return true;
}

} // namespace brs
