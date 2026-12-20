// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automation/QueueEntryJson.h"

#include <QDir>
#include <QFileInfo>

#include "library/Playlist.h"

namespace brs {

QJsonObject entryToJson(const QueueEntry &e, const QString &listDir)
{
    QJsonObject o;
    if (e.isSeparator()) {
        o[QStringLiteral("type")] = QStringLiteral("separator");
        o[QStringLiteral("label")] = e.title;
        if (e.scheduled.isValid())
            o[QStringLiteral("time")] = e.scheduled.toString(QStringLiteral("HH:mm:ss"));
        return o;
    }
    o[QStringLiteral("path")] = listDir.isEmpty() ? e.path : playlist::pathForList(e.path, listDir);
    auto put = [&](const char *k, const QString &v) {
        if (!v.isEmpty())
            o[QLatin1String(k)] = v;
    };
    put("title", e.title);
    put("artist", e.artist);
    put("album", e.album);
    put("category", e.category);
    auto num = [&](const char *k, int64_t v, int64_t skip) {
        if (v != skip)
            o[QLatin1String(k)] = double(v);
    };
    num("duration_ms", e.durationMs, -1);
    num("cue_in_ms", e.cueInMs, 0);
    num("intro_ms", e.introMs, 0);
    num("fade_out_ms", e.fadeOutMs, -1);
    num("cue_out_ms", e.cueOutMs, -1);
    num("track_id", e.trackId, -1);
    if (e.noFade)
        o[QStringLiteral("no_fade")] = true;
    if (e.locked)
        o[QStringLiteral("locked")] = true;
    if (e.analyzed)
        o[QStringLiteral("analyzed")] = true;
    if (e.gain != 1.0f)
        o[QStringLiteral("gain")] = double(e.gain);
    put("added_by", e.addedBy);
    return o;
}

QueueEntry entryFromJson(const QJsonObject &o, const QString &listDir)
{
    QueueEntry e;
    if (o.value(QStringLiteral("type")).toString() == QLatin1String("separator")) {
        e.kind = QueueEntry::Kind::Separator;
        e.title = o.value(QStringLiteral("label")).toString();
        e.scheduled = QTime::fromString(o.value(QStringLiteral("time")).toString(), QStringLiteral("HH:mm:ss"));
        return e;
    }
    QString p = o.value(QStringLiteral("path")).toString();
    if (!listDir.isEmpty() && QDir::isRelativePath(p))
        p = QDir(listDir).absoluteFilePath(p);
    e.path = QDir::cleanPath(p);
    e.title = o.value(QStringLiteral("title")).toString();
    e.artist = o.value(QStringLiteral("artist")).toString();
    e.album = o.value(QStringLiteral("album")).toString();
    e.category = o.value(QStringLiteral("category")).toString();
    auto num = [&](const char *k, int64_t def) { return int64_t(o.value(QLatin1String(k)).toDouble(double(def))); };
    e.durationMs = num("duration_ms", -1);
    e.cueInMs = num("cue_in_ms", 0);
    e.introMs = num("intro_ms", 0);
    e.fadeOutMs = num("fade_out_ms", -1);
    e.cueOutMs = num("cue_out_ms", -1);
    e.trackId = num("track_id", -1);
    e.noFade = o.value(QStringLiteral("no_fade")).toBool();
    e.locked = o.value(QStringLiteral("locked")).toBool();
    e.analyzed = o.value(QStringLiteral("analyzed")).toBool();
    e.gain = float(o.value(QStringLiteral("gain")).toDouble(1.0));
    e.addedBy = o.value(QStringLiteral("added_by")).toString();
    e.missing = !e.path.isEmpty() && !QFileInfo::exists(e.path);
    if (e.title.isEmpty())
        e.title = QFileInfo(e.path).completeBaseName();
    return e;
}

} // namespace brs
