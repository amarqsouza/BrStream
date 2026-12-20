// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — statistic relays (seção 12.5): ouvintes atuais e pico, lidos do
// servidor: Icecast (/status-json.xsl), SHOUTcast v1 (/7.html) e v2 (/stats?sid=1).
#pragma once

#include <QObject>
#include <QString>

#include <functional>

#include "stream/ServerConfig.h"

class QNetworkAccessManager;

namespace brs {

struct ListenerStats {
    bool ok = false;
    int current = 0;
    int peak = 0;
    QString error;
};

class StatsRelay : public QObject {
    Q_OBJECT
public:
    explicit StatsRelay(QObject *parent = nullptr);
    // Consulta assíncrona; `done` é chamado na thread principal.
    void poll(const ServerConfig &cfg, std::function<void(const ListenerStats &)> done);

    // Parsers (públicos para os testes).
    static ListenerStats parseIcecast(const QByteArray &json, const QString &mount);
    static ListenerStats parseShoutcast1(const QByteArray &html);
    static ListenerStats parseShoutcast2(const QByteArray &xml);

private:
    QNetworkAccessManager *m_nam;
};

} // namespace brs
