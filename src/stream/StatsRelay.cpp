// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stream/StatsRelay.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QUrl>

namespace brs {

StatsRelay::StatsRelay(QObject *parent) : QObject(parent), m_nam(new QNetworkAccessManager(this)) {}

ListenerStats StatsRelay::parseIcecast(const QByteArray &json, const QString &mount)
{
    ListenerStats st;
    // O status-json do Icecast 2.4 às vezes sai com "title": - (sem aspas) para o título vazio.
    QByteArray fixed = json;
    fixed.replace("\"title\": -", "\"title\": \"\"");
    const QJsonObject ice = QJsonDocument::fromJson(fixed).object().value(QStringLiteral("icestats")).toObject();
    QJsonArray sources;
    const QJsonValue src = ice.value(QStringLiteral("source"));
    if (src.isArray())
        sources = src.toArray();
    else if (src.isObject())
        sources.append(src);
    for (const QJsonValue &v : sources) {
        const QJsonObject o = v.toObject();
        const QString url = o.value(QStringLiteral("listenurl")).toString();
        if (mount.isEmpty() || url.endsWith(mount)) {
            st.ok = true;
            st.current = o.value(QStringLiteral("listeners")).toInt();
            st.peak = o.value(QStringLiteral("listener_peak")).toInt();
            return st;
        }
    }
    st.error = QStringLiteral("mount não encontrado no status do servidor");
    return st;
}

ListenerStats StatsRelay::parseShoutcast1(const QByteArray &html)
{
    // <html><body>atuais,status,pico,máximo,únicos,taxa,título</body></html>
    ListenerStats st;
    const QRegularExpressionMatch m =
        QRegularExpression(QStringLiteral("<body>\\s*(\\d+),(\\d+),(\\d+),")).match(QString::fromUtf8(html));
    if (!m.hasMatch()) {
        st.error = QStringLiteral("resposta do 7.html não reconhecida");
        return st;
    }
    st.ok = true;
    st.current = m.captured(1).toInt();
    st.peak = m.captured(3).toInt();
    return st;
}

ListenerStats StatsRelay::parseShoutcast2(const QByteArray &xml)
{
    ListenerStats st;
    const QString text = QString::fromUtf8(xml);
    const auto cur = QRegularExpression(QStringLiteral("<CURRENTLISTENERS>(\\d+)</CURRENTLISTENERS>")).match(text);
    const auto peak = QRegularExpression(QStringLiteral("<PEAKLISTENERS>(\\d+)</PEAKLISTENERS>")).match(text);
    if (!cur.hasMatch()) {
        st.error = QStringLiteral("resposta do /stats não reconhecida");
        return st;
    }
    st.ok = true;
    st.current = cur.captured(1).toInt();
    st.peak = peak.hasMatch() ? peak.captured(1).toInt() : st.current;
    return st;
}

void StatsRelay::poll(const ServerConfig &cfg, std::function<void(const ListenerStats &)> done)
{
    const QString base = QStringLiteral("%1://%2:%3").arg(cfg.tls ? QStringLiteral("https") : QStringLiteral("http"), cfg.host).arg(cfg.port);
    auto get = [this](const QString &url) {
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Mozilla/5.0 (BrStream)")); // o SHOUTcast exige
        req.setTransferTimeout(10000);
        return m_nam->get(req);
    };
    if (cfg.protocol == ServerConfig::Protocol::Icecast) {
        QNetworkReply *r = get(base + QStringLiteral("/status-json.xsl"));
        connect(r, &QNetworkReply::finished, this, [r, done, mount = cfg.mount] {
            r->deleteLater();
            if (r->error() != QNetworkReply::NoError) {
                done(ListenerStats{false, 0, 0, r->errorString()});
                return;
            }
            done(parseIcecast(r->readAll(), mount));
        });
        return;
    }
    // SHOUTcast: v1 (/7.html); se não houver, v2 (/stats?sid=1).
    QNetworkReply *r = get(base + QStringLiteral("/7.html"));
    connect(r, &QNetworkReply::finished, this, [this, r, done, base, get] {
        r->deleteLater();
        ListenerStats st;
        if (r->error() == QNetworkReply::NoError)
            st = parseShoutcast1(r->readAll());
        if (st.ok) {
            done(st);
            return;
        }
        QNetworkReply *r2 = get(base + QStringLiteral("/stats?sid=1"));
        connect(r2, &QNetworkReply::finished, this, [r2, done] {
            r2->deleteLater();
            if (r2->error() != QNetworkReply::NoError) {
                done(ListenerStats{false, 0, 0, r2->errorString()});
                return;
            }
            done(parseShoutcast2(r2->readAll()));
        });
    });
}

} // namespace brs
