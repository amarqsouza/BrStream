// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — configuração de um servidor de destino (seção 12.2).
#pragma once

#include <QString>
#include <QUrl>

class QSettings;

namespace brs {

struct ServerConfig {
    enum class Protocol { Icecast, Shoutcast1 };

    Protocol protocol = Protocol::Icecast;
    QString host = QStringLiteral("localhost");
    int port = 8000;
    QString mount = QStringLiteral("/live");
    QString user = QStringLiteral("source");
    QString password;
    bool tls = false;
    QString name = QStringLiteral("BrStream");
    QString genre;
    QString description;
    QString url;
    bool isPublic = false;
    int bitrateKbps = 128;

    // icecast://source:senha@host:8000/live  ou  shoutcast://:senha@host:8000
    static ServerConfig fromUrl(const QString &text, QString *error = nullptr);
    QString toDisplayUrl() const; // sem a senha

    void save(QSettings &s, const QString &group) const;
    static ServerConfig load(QSettings &s, const QString &group);
};

} // namespace brs
