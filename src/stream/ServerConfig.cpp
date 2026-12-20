// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stream/ServerConfig.h"

#include <QSettings>

namespace brs {

ServerConfig ServerConfig::fromUrl(const QString &text, QString *error)
{
    ServerConfig c;
    const QUrl u(text);
    const QString scheme = u.scheme().toLower();
    if (scheme == QLatin1String("shoutcast") || scheme == QLatin1String("icy")) {
        c.protocol = Protocol::Shoutcast1;
        c.mount.clear();
    } else if (scheme == QLatin1String("icecast") || scheme == QLatin1String("http") || scheme == QLatin1String("https")) {
        c.protocol = Protocol::Icecast;
        c.tls = scheme == QLatin1String("https");
    } else {
        if (error)
            *error = QStringLiteral("unknown scheme: %1").arg(scheme);
        return c;
    }
    if (u.host().isEmpty() && error)
        *error = QStringLiteral("missing host");
    c.host = u.host();
    c.port = u.port(8000);
    if (!u.userName().isEmpty())
        c.user = u.userName();
    c.password = u.password();
    if (c.protocol == Protocol::Icecast && !u.path().isEmpty())
        c.mount = u.path();
    return c;
}

QString ServerConfig::toDisplayUrl() const
{
    if (protocol == Protocol::Shoutcast1)
        return QStringLiteral("shoutcast://%1:%2").arg(host).arg(port);
    return QStringLiteral("%1://%2:%3%4").arg(tls ? QStringLiteral("https") : QStringLiteral("icecast"), host)
        .arg(port)
        .arg(mount);
}

void ServerConfig::save(QSettings &s, const QString &group) const
{
    s.beginGroup(group);
    s.setValue(QStringLiteral("protocol"), protocol == Protocol::Icecast ? QStringLiteral("icecast") : QStringLiteral("shoutcast1"));
    s.setValue(QStringLiteral("host"), host);
    s.setValue(QStringLiteral("port"), port);
    s.setValue(QStringLiteral("mount"), mount);
    s.setValue(QStringLiteral("user"), user);
    s.setValue(QStringLiteral("password"), password);
    s.setValue(QStringLiteral("tls"), tls);
    s.setValue(QStringLiteral("name"), name);
    s.setValue(QStringLiteral("genre"), genre);
    s.setValue(QStringLiteral("description"), description);
    s.setValue(QStringLiteral("url"), url);
    s.setValue(QStringLiteral("public"), isPublic);
    s.setValue(QStringLiteral("bitrate"), bitrateKbps);
    s.endGroup();
}

ServerConfig ServerConfig::load(QSettings &s, const QString &group)
{
    ServerConfig c;
    s.beginGroup(group);
    c.protocol = s.value(QStringLiteral("protocol")).toString() == QLatin1String("shoutcast1") ? Protocol::Shoutcast1
                                                                                                 : Protocol::Icecast;
    c.host = s.value(QStringLiteral("host"), c.host).toString();
    c.port = s.value(QStringLiteral("port"), c.port).toInt();
    c.mount = s.value(QStringLiteral("mount"), c.mount).toString();
    c.user = s.value(QStringLiteral("user"), c.user).toString();
    c.password = s.value(QStringLiteral("password")).toString();
    c.tls = s.value(QStringLiteral("tls"), false).toBool();
    c.name = s.value(QStringLiteral("name"), c.name).toString();
    c.genre = s.value(QStringLiteral("genre")).toString();
    c.description = s.value(QStringLiteral("description")).toString();
    c.url = s.value(QStringLiteral("url")).toString();
    c.isPublic = s.value(QStringLiteral("public"), false).toBool();
    c.bitrateKbps = s.value(QStringLiteral("bitrate"), c.bitrateKbps).toInt();
    s.endGroup();
    return c;
}

} // namespace brs
