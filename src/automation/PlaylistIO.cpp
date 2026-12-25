// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automation/PlaylistIO.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include "automation/QueueEntryJson.h"
#include "library/Playlist.h"

namespace brs {

QString loopModeName(LoopMode m)
{
    switch (m) {
    case LoopMode::Off: return QStringLiteral("off");
    case LoopMode::Track: return QStringLiteral("track");
    case LoopMode::Queue: return QStringLiteral("queue");
    }
    return QStringLiteral("off");
}

LoopMode loopModeFromName(const QString &s)
{
    if (s == QLatin1String("track"))
        return LoopMode::Track;
    if (s == QLatin1String("queue"))
        return LoopMode::Queue;
    return LoopMode::Off;
}

QString endActionName(QueueEndAction a)
{
    switch (a) {
    case QueueEndAction::Stop: return QStringLiteral("stop");
    case QueueEndAction::ContinueOther: return QStringLiteral("continue_other");
    case QueueEndAction::Restart: return QStringLiteral("restart");
    case QueueEndAction::LoadPlaylist: return QStringLiteral("load_playlist");
    }
    return QStringLiteral("stop");
}

QueueEndAction endActionFromName(const QString &s)
{
    if (s == QLatin1String("continue_other"))
        return QueueEndAction::ContinueOther;
    if (s == QLatin1String("restart"))
        return QueueEndAction::Restart;
    if (s == QLatin1String("load_playlist"))
        return QueueEndAction::LoadPlaylist;
    return QueueEndAction::Stop;
}

namespace {

bool loadInto(const QString &path, PlaylistLoad &out, const Relocator &relocate, int depth, QStringList &stack,
              bool top)
{
    const QString abs = QFileInfo(path).absoluteFilePath();
    if (stack.contains(abs)) {
        out.warnings << QObject::tr("Circular playlist reference ignored: %1").arg(abs);
        return true;
    }
    if (depth <= 0) {
        out.warnings << QObject::tr("Playlist nesting too deep: %1").arg(abs);
        return true;
    }
    stack << abs;
    std::vector<QueueEntry> items;
    const QString listDir = QFileInfo(abs).absolutePath();
    if (QFileInfo(abs).suffix().compare(QLatin1String("brpl"), Qt::CaseInsensitive) == 0) {
        QFile f(abs);
        if (!f.open(QIODevice::ReadOnly)) {
            out.warnings << QObject::tr("Could not read %1: %2").arg(abs, f.errorString());
            stack.removeLast();
            return false;
        }
        QJsonParseError perr{};
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &perr);
        if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
            out.warnings << QObject::tr("Invalid .brpl file %1: %2").arg(abs, perr.errorString());
            stack.removeLast();
            return false;
        }
        const QJsonObject root = doc.object();
        for (const QJsonValue &v : root.value(QStringLiteral("items")).toArray())
            items.push_back(entryFromJson(v.toObject(), listDir));
        if (top) {
            const QJsonObject p = root.value(QStringLiteral("player")).toObject();
            PlayerSettings s;
            s.loop = loopModeFromName(p.value(QStringLiteral("loop")).toString());
            s.endAction = endActionFromName(p.value(QStringLiteral("on_end")).toString());
            s.endPlaylist = p.value(QStringLiteral("end_playlist")).toString();
            s.output = p.value(QStringLiteral("output")).toString();
            out.settings = s;
        }
    } else {
        std::vector<PlaylistItem> raw;
        QString err;
        if (!playlist::load(abs, raw, &err)) {
            out.warnings << QObject::tr("Could not read %1: %2").arg(abs, err);
            stack.removeLast();
            return false;
        }
        for (const auto &it : raw) {
            QueueEntry e;
            e.path = it.path;
            e.title = it.title.isEmpty() ? QFileInfo(it.path).completeBaseName() : it.title;
            e.artist = it.artist;
            e.durationMs = it.durationMs;
            e.missing = !it.exists;
            items.push_back(std::move(e));
        }
    }
    for (auto &e : items) {
        if (!e.isSeparator() && playlist::isPlaylistFile(e.path)) {
            loadInto(e.path, out, relocate, depth - 1, stack, false);
            continue;
        }
        if (!e.isSeparator() && e.missing && relocate) {
            if (auto np = relocate(e)) {
                out.relocated << e.path + QStringLiteral(" → ") + *np;
                e.path = *np;
                e.missing = false;
            }
        }
        if (e.missing)
            out.missing << e.path;
        out.entries.push_back(std::move(e));
    }
    stack.removeLast();
    return true;
}

} // namespace

bool loadPlaylistEntries(const QString &path, PlaylistLoad &out, const Relocator &relocate, int depth)
{
    QStringList stack;
    return loadInto(path, out, relocate, depth, stack, true);
}

DropExpansion expandDrop(const QStringList &paths, const Relocator &relocate)
{
    DropExpansion out;
    auto addFile = [&](const QString &f) {
        QueueEntry e;
        e.path = QFileInfo(f).absoluteFilePath();
        e.title = QFileInfo(f).completeBaseName();
        e.addedBy = QStringLiteral("drop");
        out.entries.push_back(std::move(e));
    };
    for (const QString &p : paths) {
        const QFileInfo fi(p);
        if (fi.isDir()) {
            for (const QString &f : playlist::scanFolder(fi.absoluteFilePath()))
                addFile(f); // playlists dentro da pasta não entram
        } else if (playlist::isPlaylistFile(p)) {
            PlaylistLoad pl;
            loadPlaylistEntries(fi.absoluteFilePath(), pl, relocate);
            for (auto &e : pl.entries) {
                e.addedBy = QStringLiteral("drop");
                out.entries.push_back(std::move(e));
            }
            out.warnings << pl.warnings;
            out.missing += int(pl.missing.size());
            out.relocated << pl.relocated;
        } else if (playlist::isAudioFile(p) && fi.isFile()) {
            addFile(p);
        } else {
            out.rejected << p;
        }
    }
    return out;
}

bool savePlaylistEntries(const QString &path, const std::vector<QueueEntry> &entries,
                         const std::optional<PlayerSettings> &settings, QString *error)
{
    if (QFileInfo(path).suffix().compare(QLatin1String("brpl"), Qt::CaseInsensitive) == 0) {
        const QString dir = QFileInfo(path).absolutePath();
        QJsonArray items;
        for (const auto &e : entries)
            if (e.addedBy != QLatin1String("loop"))
                items.append(entryToJson(e, dir));
        QJsonObject root;
        root[QStringLiteral("format")] = QStringLiteral("brpl");
        root[QStringLiteral("version")] = 1;
        if (settings) {
            QJsonObject p;
            p[QStringLiteral("loop")] = loopModeName(settings->loop);
            p[QStringLiteral("on_end")] = endActionName(settings->endAction);
            if (!settings->endPlaylist.isEmpty())
                p[QStringLiteral("end_playlist")] = settings->endPlaylist;
            if (!settings->output.isEmpty())
                p[QStringLiteral("output")] = settings->output;
            root[QStringLiteral("player")] = p;
        }
        root[QStringLiteral("items")] = items;
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly)) {
            if (error)
                *error = f.errorString();
            return false;
        }
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        if (!f.commit()) {
            if (error)
                *error = f.errorString();
            return false;
        }
        return true;
    }
    // .m3u8 e .pls: só as faixas (separadores e pontos de cue não cabem no formato).
    std::vector<PlaylistItem> items;
    for (const auto &e : entries) {
        if (e.isSeparator() || e.addedBy == QLatin1String("loop"))
            continue;
        PlaylistItem it;
        it.path = e.path;
        it.title = e.title;
        it.artist = e.artist;
        it.durationMs = e.durationMs;
        items.push_back(it);
    }
    return playlist::save(path, items, error);
}

} // namespace brs
