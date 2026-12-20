// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — cliente de envio próprio (seção 3): Icecast 2 por HTTP PUT e
// SHOUTcast v1 pelo protocolo ICY (porta + 1), com TLS opcional no Icecast.
// Usado para o AAC, que a libshout não leva. Roda na thread do encoder, com as
// chamadas bloqueantes do QTcpSocket (sem laço de eventos).
#pragma once

#include <QByteArray>
#include <QString>

#include <memory>

#include "stream/ServerConfig.h"
#include "stream/StreamSink.h"

class QTcpSocket;

namespace brs {

class IcyHttpSink final : public StreamSink {
public:
    IcyHttpSink(ServerConfig cfg, QString mime, int sampleRate, int channels);
    ~IcyHttpSink() override;

    bool connect() override;
    void disconnect() override;
    bool isConnected() const override;
    bool send(const uint8_t *data, size_t size) override;
    bool setMetadata(const QString &song) override;
    QString describe() const override { return m_cfg.toDisplayUrl(); }

    // Pedido HTTP de uma linha só (metadados); devolve o código de status ou -1.
    static int httpGet(const QString &host, int port, bool tls, const QByteArray &pathAndQuery,
                       const QByteArray &extraHeaders, QByteArray *body = nullptr, int timeoutMs = 5000);

private:
    bool connectIcecast();
    bool connectShoutcast();
    QByteArray readLine(int timeoutMs);

    ServerConfig m_cfg;
    QString m_mime;
    int m_rate;
    int m_channels;
    std::unique_ptr<QTcpSocket> m_sock;
};

} // namespace brs
