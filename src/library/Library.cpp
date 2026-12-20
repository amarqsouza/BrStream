// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "library/Library.h"

#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <limits>

#include "app/MediaProvider.h"
#include "automation/QueueEntryJson.h"
#include "dsp/Curves.h"

namespace brs {

namespace {

const char *kTrackCols =
    "id, path, title, artist, album, year, genre, duration_ms, cue_in_ms, intro_ms, fade_out_ms, cue_out_ms, "
    "loudness_lufs, peak_dbfs, no_fade, weight, added_at, last_played_at, play_count, file_mtime, file_size, "
    "missing, analyzed, user_cues";

TrackRecord readTrack(const QSqlQuery &q)
{
    TrackRecord t;
    int i = 0;
    t.id = q.value(i++).toLongLong();
    t.path = q.value(i++).toString();
    t.title = q.value(i++).toString();
    t.artist = q.value(i++).toString();
    t.album = q.value(i++).toString();
    t.year = q.value(i++).toInt();
    t.genre = q.value(i++).toString();
    t.durationMs = q.value(i).isNull() ? -1 : q.value(i).toLongLong();
    ++i;
    t.cueInMs = q.value(i++).toLongLong();
    t.introMs = q.value(i++).toLongLong();
    t.fadeOutMs = q.value(i).isNull() ? -1 : q.value(i).toLongLong();
    ++i;
    t.cueOutMs = q.value(i).isNull() ? -1 : q.value(i).toLongLong();
    ++i;
    t.loudnessLufs = q.value(i++).toDouble();
    t.peakDbfs = q.value(i++).toDouble();
    t.noFade = q.value(i++).toBool();
    t.weight = q.value(i++).toDouble();
    t.addedAt = q.value(i++).toLongLong();
    t.lastPlayedAt = q.value(i++).toLongLong();
    t.playCount = q.value(i++).toInt();
    t.fileMtime = q.value(i++).toLongLong();
    t.fileSize = q.value(i++).toLongLong();
    t.missing = q.value(i++).toBool();
    t.analyzed = q.value(i++).toBool();
    t.userCues = q.value(i++).toBool();
    return t;
}

QVariant nullable(int64_t v) { return v < 0 ? QVariant(QMetaType(QMetaType::LongLong)) : QVariant(qlonglong(v)); }

HistoryRecord readHistory(const QSqlQuery &q)
{
    HistoryRecord h;
    h.id = q.value(0).toLongLong();
    h.trackId = q.value(1).isNull() ? -1 : q.value(1).toLongLong();
    h.path = q.value(2).toString();
    h.title = q.value(3).toString();
    h.artist = q.value(4).toString();
    h.album = q.value(5).toString();
    h.startedAt = q.value(6).toLongLong();
    h.endedAt = q.value(7).toLongLong();
    h.source = q.value(8).toString();
    h.player = q.value(9).toInt();
    h.listeners = q.value(10).isNull() ? -1 : q.value(10).toInt();
    return h;
}

const char *kHistoryCols = "id, track_id, path, title, artist, album, started_at, ended_at, source, player, listeners";

QString keyCol(const Database &db) { return db.isMySql() ? QStringLiteral("`key`") : QStringLiteral("key"); }

} // namespace

bool Library::fail(const QString &e) const
{
    m_error = e;
    return false;
}

// ---- Faixas -----------------------------------------------------------------

int64_t Library::addOrUpdateTrack(TrackRecord &t)
{
    t.path = QFileInfo(t.path).absoluteFilePath();
    if (auto existing = trackByPath(t.path)) {
        t.id = existing->id;
        QSqlQuery q(m_db.db());
        q.prepare(QStringLiteral("UPDATE track SET title=?, artist=?, album=?, year=?, genre=?, duration_ms=?, "
                                 "file_mtime=?, file_size=?, missing=0 WHERE id=?"));
        q.addBindValue(t.title);
        q.addBindValue(t.artist);
        q.addBindValue(t.album);
        q.addBindValue(t.year);
        q.addBindValue(t.genre);
        q.addBindValue(nullable(t.durationMs));
        q.addBindValue(qlonglong(t.fileMtime));
        q.addBindValue(qlonglong(t.fileSize));
        q.addBindValue(qlonglong(t.id));
        if (!q.exec())
            fail(q.lastError().text());
        return t.id;
    }
    if (t.addedAt == 0)
        t.addedAt = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("INSERT INTO track (path, title, artist, album, year, genre, duration_ms, cue_in_ms, intro_ms, "
                             "fade_out_ms, cue_out_ms, loudness_lufs, peak_dbfs, no_fade, weight, added_at, play_count, "
                             "file_mtime, file_size, missing, analyzed, user_cues) "
                             "VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    q.addBindValue(t.path);
    q.addBindValue(t.title);
    q.addBindValue(t.artist);
    q.addBindValue(t.album);
    q.addBindValue(t.year);
    q.addBindValue(t.genre);
    q.addBindValue(nullable(t.durationMs));
    q.addBindValue(qlonglong(t.cueInMs));
    q.addBindValue(qlonglong(t.introMs));
    q.addBindValue(nullable(t.fadeOutMs));
    q.addBindValue(nullable(t.cueOutMs));
    q.addBindValue(t.loudnessLufs);
    q.addBindValue(t.peakDbfs);
    q.addBindValue(t.noFade);
    q.addBindValue(t.weight);
    q.addBindValue(qlonglong(t.addedAt));
    q.addBindValue(t.playCount);
    q.addBindValue(qlonglong(t.fileMtime));
    q.addBindValue(qlonglong(t.fileSize));
    q.addBindValue(t.missing);
    q.addBindValue(t.analyzed);
    q.addBindValue(t.userCues);
    if (!q.exec()) {
        fail(q.lastError().text());
        return -1;
    }
    t.id = q.lastInsertId().toLongLong();
    return t.id;
}

std::optional<TrackRecord> Library::trackById(int64_t id) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT %1 FROM track WHERE id=?").arg(QLatin1String(kTrackCols)));
    q.addBindValue(qlonglong(id));
    if (q.exec() && q.next())
        return readTrack(q);
    return std::nullopt;
}

std::optional<TrackRecord> Library::trackByPath(const QString &path) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT %1 FROM track WHERE path=?").arg(QLatin1String(kTrackCols)));
    q.addBindValue(QFileInfo(path).absoluteFilePath());
    if (q.exec() && q.next())
        return readTrack(q);
    return std::nullopt;
}

std::vector<TrackRecord> Library::search(const QString &text, int64_t categoryId, int limit) const
{
    std::vector<TrackRecord> out;
    QString sql = QStringLiteral("SELECT %1 FROM track t").arg(QLatin1String(kTrackCols)).replace(QStringLiteral("id, path"), QStringLiteral("t.id, t.path"));
    QStringList where;
    if (categoryId >= 0)
        sql += QStringLiteral(" JOIN track_category tc ON tc.track_id = t.id AND tc.category_id = ?");
    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (int i = 0; i < words.size(); ++i)
        where << QStringLiteral("(t.title LIKE ? OR t.artist LIKE ? OR t.album LIKE ? OR t.path LIKE ?)");
    if (!where.isEmpty())
        sql += QStringLiteral(" WHERE ") + where.join(QStringLiteral(" AND "));
    sql += QStringLiteral(" ORDER BY t.artist, t.title LIMIT %1").arg(limit);
    QSqlQuery q(m_db.db());
    q.prepare(sql);
    if (categoryId >= 0)
        q.addBindValue(qlonglong(categoryId));
    for (const QString &w : words) {
        const QString like = QLatin1Char('%') + w + QLatin1Char('%');
        for (int k = 0; k < 4; ++k)
            q.addBindValue(like);
    }
    if (!q.exec()) {
        fail(q.lastError().text());
        return out;
    }
    while (q.next())
        out.push_back(readTrack(q));
    return out;
}

std::vector<TrackRecord> Library::tracksInCategory(int64_t categoryId, bool includeMissing) const
{
    std::vector<TrackRecord> out;
    QSqlQuery q(m_db.db());
    QString cols = QLatin1String(kTrackCols);
    cols.replace(QStringLiteral("id, path"), QStringLiteral("t.id, t.path"));
    q.prepare(QStringLiteral("SELECT %1 FROM track t JOIN track_category tc ON tc.track_id = t.id "
                             "WHERE tc.category_id = ? %2 ORDER BY t.id")
                  .arg(cols, includeMissing ? QString() : QStringLiteral("AND t.missing = 0")));
    q.addBindValue(qlonglong(categoryId));
    if (!q.exec()) {
        fail(q.lastError().text());
        return out;
    }
    while (q.next())
        out.push_back(readTrack(q));
    return out;
}

int Library::trackCount() const
{
    QSqlQuery q(m_db.db());
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM track")) && q.next())
        return q.value(0).toInt();
    return 0;
}

bool Library::applyAnalysis(int64_t trackId, const TrackInfo &info)
{
    auto t = trackById(trackId);
    if (!t)
        return fail(QStringLiteral("no track %1").arg(trackId));
    QSqlQuery q(m_db.db());
    if (t->userCues) {
        q.prepare(QStringLiteral("UPDATE track SET duration_ms=?, loudness_lufs=?, peak_dbfs=?, analyzed=1 WHERE id=?"));
        q.addBindValue(nullable(info.durationMs));
        q.addBindValue(double(info.loudnessLufs));
        q.addBindValue(double(info.peakDb));
        q.addBindValue(qlonglong(trackId));
    } else {
        q.prepare(QStringLiteral("UPDATE track SET duration_ms=?, cue_in_ms=?, cue_out_ms=?, loudness_lufs=?, "
                                 "peak_dbfs=?, analyzed=1 WHERE id=?"));
        q.addBindValue(nullable(info.durationMs));
        q.addBindValue(qlonglong(info.cueInMs));
        q.addBindValue(nullable(info.cueOutMs));
        q.addBindValue(double(info.loudnessLufs));
        q.addBindValue(double(info.peakDb));
        q.addBindValue(qlonglong(trackId));
    }
    return q.exec() || fail(q.lastError().text());
}

bool Library::setCuePoints(int64_t trackId, int64_t cueIn, int64_t intro, int64_t fadeOut, int64_t cueOut)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE track SET cue_in_ms=?, intro_ms=?, fade_out_ms=?, cue_out_ms=?, user_cues=1 WHERE id=?"));
    q.addBindValue(qlonglong(cueIn));
    q.addBindValue(qlonglong(intro));
    q.addBindValue(nullable(fadeOut));
    q.addBindValue(nullable(cueOut));
    q.addBindValue(qlonglong(trackId));
    return q.exec() || fail(q.lastError().text());
}

bool Library::setMissing(int64_t trackId, bool missing)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE track SET missing=? WHERE id=?"));
    q.addBindValue(missing);
    q.addBindValue(qlonglong(trackId));
    return q.exec() || fail(q.lastError().text());
}

bool Library::setPath(int64_t trackId, const QString &path)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE track SET path=?, missing=0 WHERE id=?"));
    q.addBindValue(QFileInfo(path).absoluteFilePath());
    q.addBindValue(qlonglong(trackId));
    return q.exec() || fail(q.lastError().text());
}

bool Library::setTrackFields(const TrackRecord &t)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE track SET title=?, artist=?, album=?, year=?, genre=?, no_fade=?, weight=? WHERE id=?"));
    q.addBindValue(t.title);
    q.addBindValue(t.artist);
    q.addBindValue(t.album);
    q.addBindValue(t.year);
    q.addBindValue(t.genre);
    q.addBindValue(t.noFade);
    q.addBindValue(t.weight);
    q.addBindValue(qlonglong(t.id));
    return q.exec() || fail(q.lastError().text());
}

bool Library::removeTrack(int64_t trackId)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM track_category WHERE track_id=?"));
    q.addBindValue(qlonglong(trackId));
    q.exec();
    q.prepare(QStringLiteral("DELETE FROM track WHERE id=?"));
    q.addBindValue(qlonglong(trackId));
    return q.exec() || fail(q.lastError().text());
}

bool Library::markPlayed(int64_t trackId, int64_t whenMs)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE track SET last_played_at=?, play_count=play_count+1 WHERE id=?"));
    q.addBindValue(qlonglong(whenMs));
    q.addBindValue(qlonglong(trackId));
    return q.exec() || fail(q.lastError().text());
}

std::vector<TrackRecord> Library::tracksNotAnalyzed(int limit) const
{
    std::vector<TrackRecord> out;
    QSqlQuery q(m_db.db());
    if (!q.exec(QStringLiteral("SELECT %1 FROM track WHERE analyzed=0 AND missing=0 ORDER BY id LIMIT %2")
                    .arg(QLatin1String(kTrackCols))
                    .arg(limit)))
        return out;
    while (q.next())
        out.push_back(readTrack(q));
    return out;
}

// ---- Categorias -------------------------------------------------------------

int64_t Library::addCategory(CategoryRecord &c)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("INSERT INTO category (name, parent_id, color, no_fade, kind) VALUES (?,?,?,?,?)"));
    q.addBindValue(c.name);
    q.addBindValue(nullable(c.parentId));
    q.addBindValue(c.color);
    q.addBindValue(c.noFade);
    q.addBindValue(c.kind);
    if (!q.exec()) {
        fail(q.lastError().text());
        return -1;
    }
    c.id = q.lastInsertId().toLongLong();
    return c.id;
}

bool Library::updateCategory(const CategoryRecord &c)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE category SET name=?, parent_id=?, color=?, no_fade=?, kind=? WHERE id=?"));
    q.addBindValue(c.name);
    q.addBindValue(nullable(c.parentId));
    q.addBindValue(c.color);
    q.addBindValue(c.noFade);
    q.addBindValue(c.kind);
    q.addBindValue(qlonglong(c.id));
    return q.exec() || fail(q.lastError().text());
}

bool Library::removeCategory(int64_t id)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM track_category WHERE category_id=?"));
    q.addBindValue(qlonglong(id));
    q.exec();
    q.prepare(QStringLiteral("UPDATE category SET parent_id=NULL WHERE parent_id=?"));
    q.addBindValue(qlonglong(id));
    q.exec();
    q.prepare(QStringLiteral("DELETE FROM category WHERE id=?"));
    q.addBindValue(qlonglong(id));
    return q.exec() || fail(q.lastError().text());
}

namespace {
CategoryRecord readCategory(const QSqlQuery &q)
{
    CategoryRecord c;
    c.id = q.value(0).toLongLong();
    c.name = q.value(1).toString();
    c.parentId = q.value(2).isNull() ? -1 : q.value(2).toLongLong();
    c.color = q.value(3).toString();
    c.noFade = q.value(4).toBool();
    c.kind = q.value(5).toString();
    return c;
}
} // namespace

std::vector<CategoryRecord> Library::categories() const
{
    std::vector<CategoryRecord> out;
    QSqlQuery q(m_db.db());
    if (q.exec(QStringLiteral("SELECT id, name, parent_id, color, no_fade, kind FROM category ORDER BY name")))
        while (q.next())
            out.push_back(readCategory(q));
    return out;
}

std::optional<CategoryRecord> Library::categoryByName(const QString &name) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT id, name, parent_id, color, no_fade, kind FROM category WHERE name=?"));
    q.addBindValue(name);
    if (q.exec() && q.next())
        return readCategory(q);
    return std::nullopt;
}

std::optional<CategoryRecord> Library::categoryById(int64_t id) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT id, name, parent_id, color, no_fade, kind FROM category WHERE id=?"));
    q.addBindValue(qlonglong(id));
    if (q.exec() && q.next())
        return readCategory(q);
    return std::nullopt;
}

bool Library::addToCategory(int64_t trackId, int64_t categoryId)
{
    QSqlQuery q(m_db.db());
    q.prepare(m_db.isMySql() ? QStringLiteral("INSERT IGNORE INTO track_category (track_id, category_id) VALUES (?,?)")
                             : QStringLiteral("INSERT OR IGNORE INTO track_category (track_id, category_id) VALUES (?,?)"));
    q.addBindValue(qlonglong(trackId));
    q.addBindValue(qlonglong(categoryId));
    return q.exec() || fail(q.lastError().text());
}

bool Library::removeFromCategory(int64_t trackId, int64_t categoryId)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM track_category WHERE track_id=? AND category_id=?"));
    q.addBindValue(qlonglong(trackId));
    q.addBindValue(qlonglong(categoryId));
    return q.exec() || fail(q.lastError().text());
}

std::vector<int64_t> Library::categoriesOf(int64_t trackId) const
{
    std::vector<int64_t> out;
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT category_id FROM track_category WHERE track_id=? ORDER BY category_id"));
    q.addBindValue(qlonglong(trackId));
    if (q.exec())
        while (q.next())
            out.push_back(q.value(0).toLongLong());
    return out;
}

bool Library::isNoFade(int64_t trackId) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT t.no_fade OR EXISTS (SELECT 1 FROM track_category tc JOIN category c ON c.id = "
                             "tc.category_id WHERE tc.track_id = t.id AND c.no_fade = 1) FROM track t WHERE t.id=?"));
    q.addBindValue(qlonglong(trackId));
    return q.exec() && q.next() && q.value(0).toBool();
}

QString Library::kindOf(int64_t trackId) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT c.kind FROM track_category tc JOIN category c ON c.id = tc.category_id "
                             "WHERE tc.track_id=? ORDER BY c.id LIMIT 1"));
    q.addBindValue(qlonglong(trackId));
    if (q.exec() && q.next())
        return q.value(0).toString();
    return QStringLiteral("music");
}

// ---- Histórico ------------------------------------------------------------------

int64_t Library::addHistory(HistoryRecord &h)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("INSERT INTO history (track_id, path, title, artist, album, started_at, ended_at, source, "
                             "player, listeners) VALUES (?,?,?,?,?,?,?,?,?,?)"));
    q.addBindValue(nullable(h.trackId));
    q.addBindValue(h.path);
    q.addBindValue(h.title);
    q.addBindValue(h.artist);
    q.addBindValue(h.album);
    q.addBindValue(qlonglong(h.startedAt));
    q.addBindValue(h.endedAt > 0 ? QVariant(qlonglong(h.endedAt)) : QVariant(QMetaType(QMetaType::LongLong)));
    q.addBindValue(h.source);
    q.addBindValue(h.player);
    q.addBindValue(h.listeners >= 0 ? QVariant(h.listeners) : QVariant(QMetaType(QMetaType::Int)));
    if (!q.exec()) {
        fail(q.lastError().text());
        return -1;
    }
    h.id = q.lastInsertId().toLongLong();
    return h.id;
}

bool Library::endHistory(int64_t historyId, int64_t endedAt)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE history SET ended_at=? WHERE id=?"));
    q.addBindValue(qlonglong(endedAt));
    q.addBindValue(qlonglong(historyId));
    return q.exec() || fail(q.lastError().text());
}

bool Library::setHistoryListeners(int64_t historyId, int listeners)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("UPDATE history SET listeners=? WHERE id=?"));
    q.addBindValue(listeners);
    q.addBindValue(qlonglong(historyId));
    return q.exec() || fail(q.lastError().text());
}

std::vector<HistoryRecord> Library::history(int64_t fromMs, int64_t toMs, int limit) const
{
    std::vector<HistoryRecord> out;
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT %1 FROM history WHERE started_at >= ? AND started_at < ? ORDER BY started_at DESC LIMIT %2")
                  .arg(QLatin1String(kHistoryCols))
                  .arg(limit));
    q.addBindValue(qlonglong(fromMs));
    q.addBindValue(qlonglong(toMs));
    if (q.exec())
        while (q.next())
            out.push_back(readHistory(q));
    return out;
}

std::vector<HistoryRecord> Library::recentHistory(int64_t sinceMs) const
{
    return history(sinceMs, std::numeric_limits<int64_t>::max() / 2);
}

bool Library::exportHistoryCsv(const QString &file, int64_t fromMs, int64_t toMs, QString *error) const
{
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    auto csv = [](QString s) {
        s.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QLatin1Char('"') + s + QLatin1Char('"');
    };
    out << "started_at,ended_at,player,source,artist,title,album,path,listeners\n";
    auto rows = history(fromMs, toMs, 1000000);
    std::reverse(rows.begin(), rows.end());
    for (const auto &h : rows) {
        out << QDateTime::fromMSecsSinceEpoch(h.startedAt).toString(Qt::ISODate) << ','
            << (h.endedAt > 0 ? QDateTime::fromMSecsSinceEpoch(h.endedAt).toString(Qt::ISODate) : QString()) << ','
            << h.player << ',' << h.source << ',' << csv(h.artist) << ',' << csv(h.title) << ',' << csv(h.album) << ','
            << csv(h.path) << ',' << (h.listeners >= 0 ? QString::number(h.listeners) : QString()) << '\n';
    }
    out.flush();
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

// ---- Filas e estado -----------------------------------------------------------

bool Library::saveQueue(int player, const std::vector<QueueEntry> &entries)
{
    QSqlDatabase d = m_db.db();
    d.transaction();
    QSqlQuery q(d);
    q.prepare(QStringLiteral("DELETE FROM queue_item WHERE player=?"));
    q.addBindValue(player);
    if (!q.exec()) {
        d.rollback();
        return fail(q.lastError().text());
    }
    q.prepare(QStringLiteral("INSERT INTO queue_item (player, position, track_id, path, added_by, added_at, data) "
                             "VALUES (?,?,?,?,?,?,?)"));
    const qlonglong now = QDateTime::currentMSecsSinceEpoch();
    int pos = 0;
    for (const auto &e : entries) {
        if (e.addedBy == QLatin1String("loop"))
            continue; // cópias de loop são refeitas
        q.addBindValue(player);
        q.addBindValue(pos++);
        q.addBindValue(nullable(e.trackId));
        q.addBindValue(e.path);
        q.addBindValue(e.addedBy);
        q.addBindValue(now);
        q.addBindValue(QString::fromUtf8(QJsonDocument(entryToJson(e)).toJson(QJsonDocument::Compact)));
        if (!q.exec()) {
            d.rollback();
            return fail(q.lastError().text());
        }
    }
    return d.commit() || fail(d.lastError().text());
}

std::vector<QueueEntry> Library::loadQueue(int player) const
{
    std::vector<QueueEntry> out;
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT data FROM queue_item WHERE player=? ORDER BY position"));
    q.addBindValue(player);
    if (q.exec())
        while (q.next())
            out.push_back(entryFromJson(QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object()));
    return out;
}

bool Library::savePlayerState(const PlayerStateRecord &s)
{
    QSqlQuery q(m_db.db());
    q.prepare(m_db.isMySql()
                  ? QStringLiteral("REPLACE INTO player_state (player, output, loop_mode, on_queue_end, stop_other_on_start, "
                                   "stop_other_fade_ms, duck_db, end_playlist, fader, current_data, current_pos_ms) "
                                   "VALUES (?,?,?,?,?,?,?,?,?,?,?)")
                  : QStringLiteral("INSERT OR REPLACE INTO player_state (player, output, loop_mode, on_queue_end, "
                                   "stop_other_on_start, stop_other_fade_ms, duck_db, end_playlist, fader, current_data, "
                                   "current_pos_ms) VALUES (?,?,?,?,?,?,?,?,?,?,?)"));
    q.addBindValue(s.player);
    q.addBindValue(s.output);
    q.addBindValue(s.loopMode);
    q.addBindValue(s.onQueueEnd);
    q.addBindValue(s.stopOtherOnStart);
    q.addBindValue(s.stopOtherFadeMs);
    q.addBindValue(s.duckDb ? QVariant(*s.duckDb) : QVariant(QMetaType(QMetaType::Double)));
    q.addBindValue(s.endPlaylist);
    q.addBindValue(s.fader);
    q.addBindValue(s.currentJson);
    q.addBindValue(qlonglong(s.currentPosMs));
    return q.exec() || fail(q.lastError().text());
}

std::optional<PlayerStateRecord> Library::playerState(int player) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT output, loop_mode, on_queue_end, stop_other_on_start, stop_other_fade_ms, duck_db, "
                             "end_playlist, fader, current_data, current_pos_ms FROM player_state WHERE player=?"));
    q.addBindValue(player);
    if (!q.exec() || !q.next())
        return std::nullopt;
    PlayerStateRecord s;
    s.player = player;
    s.output = q.value(0).toString();
    s.loopMode = q.value(1).toInt();
    s.onQueueEnd = q.value(2).toInt();
    s.stopOtherOnStart = q.value(3).toBool();
    s.stopOtherFadeMs = q.value(4).toInt();
    if (!q.value(5).isNull())
        s.duckDb = q.value(5).toDouble();
    s.endPlaylist = q.value(6).toString();
    s.fader = q.value(7).isNull() ? 1.0 : q.value(7).toDouble();
    s.currentJson = q.value(8).toString();
    s.currentPosMs = q.value(9).toLongLong();
    return s;
}

// ---- Scripts -------------------------------------------------------------------------

std::vector<Library::ScriptRecord> Library::scripts() const
{
    std::vector<ScriptRecord> out;
    QSqlQuery q(m_db.db());
    if (q.exec(QStringLiteral("SELECT id, name, path, autostart FROM script ORDER BY name")))
        while (q.next())
            out.push_back(ScriptRecord{q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString(), q.value(3).toBool()});
    return out;
}

int64_t Library::saveScript(ScriptRecord &s)
{
    QSqlQuery q(m_db.db());
    if (s.id < 0)
        q.prepare(QStringLiteral("INSERT INTO script (name, path, autostart) VALUES (?,?,?)"));
    else
        q.prepare(QStringLiteral("UPDATE script SET name=?, path=?, autostart=? WHERE id=?"));
    q.addBindValue(s.name);
    q.addBindValue(s.path);
    q.addBindValue(s.autostart);
    if (s.id >= 0)
        q.addBindValue(qlonglong(s.id));
    if (!q.exec()) {
        fail(q.lastError().text());
        return -1;
    }
    if (s.id < 0)
        s.id = q.lastInsertId().toLongLong();
    return s.id;
}

bool Library::removeScript(int64_t id)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM script WHERE id=?"));
    q.addBindValue(qlonglong(id));
    return q.exec() || fail(q.lastError().text());
}

// ---- Encoders ------------------------------------------------------------------------

namespace {
QJsonObject targetJson(const ServerConfig &c)
{
    return QJsonObject{{"protocol", c.protocol == ServerConfig::Protocol::Icecast ? "icecast" : "shoutcast1"},
                       {"host", c.host},
                       {"port", c.port},
                       {"mount", c.mount},
                       {"user", c.user},
                       {"password", c.password},
                       {"tls", c.tls},
                       {"name", c.name},
                       {"genre", c.genre},
                       {"description", c.description},
                       {"url", c.url},
                       {"public", c.isPublic}};
}
ServerConfig targetFromJson(const QJsonObject &o)
{
    ServerConfig c;
    c.protocol = o.value(QStringLiteral("protocol")).toString() == QLatin1String("shoutcast1") ? ServerConfig::Protocol::Shoutcast1
                                                                                             : ServerConfig::Protocol::Icecast;
    c.host = o.value(QStringLiteral("host")).toString(c.host);
    c.port = o.value(QStringLiteral("port")).toInt(c.port);
    c.mount = o.value(QStringLiteral("mount")).toString(c.mount);
    c.user = o.value(QStringLiteral("user")).toString(c.user);
    c.password = o.value(QStringLiteral("password")).toString();
    c.tls = o.value(QStringLiteral("tls")).toBool();
    c.name = o.value(QStringLiteral("name")).toString(c.name);
    c.genre = o.value(QStringLiteral("genre")).toString();
    c.description = o.value(QStringLiteral("description")).toString();
    c.url = o.value(QStringLiteral("url")).toString();
    c.isPublic = o.value(QStringLiteral("public")).toBool();
    return c;
}
} // namespace

std::vector<EncoderConfig> Library::encoders() const
{
    std::vector<EncoderConfig> out;
    QSqlQuery q(m_db.db());
    if (q.exec(QStringLiteral("SELECT id, name, enabled, format, bitrate_kbps, samplerate, channels, target_json FROM encoder ORDER BY id")))
        while (q.next()) {
            EncoderConfig e;
            e.id = q.value(0).toLongLong();
            e.name = q.value(1).toString();
            e.enabled = q.value(2).toBool();
            e.format = q.value(3).toString();
            e.bitrateKbps = q.value(4).toInt();
            e.sampleRate = q.value(5).toInt();
            e.channels = q.value(6).toInt();
            e.target = targetFromJson(QJsonDocument::fromJson(q.value(7).toString().toUtf8()).object());
            e.target.bitrateKbps = e.bitrateKbps;
            out.push_back(e);
        }
    return out;
}

int64_t Library::saveEncoder(EncoderConfig &e)
{
    QSqlQuery q(m_db.db());
    const QString t = QString::fromUtf8(QJsonDocument(targetJson(e.target)).toJson(QJsonDocument::Compact));
    if (e.id < 0)
        q.prepare(QStringLiteral("INSERT INTO encoder (name, enabled, format, bitrate_kbps, samplerate, channels, target_json) "
                                 "VALUES (?,?,?,?,?,?,?)"));
    else
        q.prepare(QStringLiteral("UPDATE encoder SET name=?, enabled=?, format=?, bitrate_kbps=?, samplerate=?, channels=?, "
                                 "target_json=? WHERE id=?"));
    q.addBindValue(e.name);
    q.addBindValue(e.enabled);
    q.addBindValue(e.format);
    q.addBindValue(e.bitrateKbps);
    q.addBindValue(e.sampleRate);
    q.addBindValue(e.channels);
    q.addBindValue(t);
    if (e.id >= 0)
        q.addBindValue(qlonglong(e.id));
    if (!q.exec()) {
        fail(q.lastError().text());
        return -1;
    }
    if (e.id < 0)
        e.id = q.lastInsertId().toLongLong();
    return e.id;
}

bool Library::removeEncoder(int64_t id)
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("DELETE FROM encoder WHERE id=?"));
    q.addBindValue(qlonglong(id));
    return q.exec() || fail(q.lastError().text());
}

// ---- Configurações ------------------------------------------------------------------

QVariant Library::setting(const QString &key, const QVariant &def) const
{
    QSqlQuery q(m_db.db());
    q.prepare(QStringLiteral("SELECT value FROM setting WHERE %1=?").arg(keyCol(m_db)));
    q.addBindValue(key);
    if (q.exec() && q.next())
        return q.value(0);
    return def;
}

bool Library::setSetting(const QString &key, const QVariant &value)
{
    QSqlQuery q(m_db.db());
    q.prepare(m_db.isMySql() ? QStringLiteral("REPLACE INTO setting (`key`, value) VALUES (?,?)")
                             : QStringLiteral("INSERT OR REPLACE INTO setting (key, value) VALUES (?,?)"));
    q.addBindValue(key);
    q.addBindValue(value.toString());
    return q.exec() || fail(q.lastError().text());
}

// ---- Vinhetas ------------------------------------------------------------------------

std::vector<SfxPageRecord> Library::sfxPages() const
{
    std::vector<SfxPageRecord> out;
    QSqlQuery q(m_db.db());
    if (q.exec(QStringLiteral("SELECT id, position, name, rows_, cols FROM sfx_page ORDER BY position")))
        while (q.next()) {
            SfxPageRecord p;
            p.id = q.value(0).toLongLong();
            p.position = q.value(1).toInt();
            p.name = q.value(2).toString();
            p.rows = q.value(3).toInt();
            p.cols = q.value(4).toInt();
            out.push_back(p);
        }
    return out;
}

std::vector<SfxButtonRecord> Library::sfxButtons() const
{
    std::vector<SfxButtonRecord> out;
    QSqlQuery q(m_db.db());
    if (q.exec(QStringLiteral("SELECT id, page, slot, label, icon, color, path, hotkey, duck_music, stop_others, loop_ "
                              "FROM sfx_button ORDER BY page, slot")))
        while (q.next()) {
            SfxButtonRecord b;
            b.id = q.value(0).toLongLong();
            b.page = q.value(1).toLongLong();
            b.slot = q.value(2).toInt();
            b.label = q.value(3).toString();
            b.icon = q.value(4).toString();
            b.color = q.value(5).toString();
            b.path = q.value(6).toString();
            b.hotkey = q.value(7).toString();
            b.duckMusic = q.value(8).toBool();
            b.stopOthers = q.value(9).toBool();
            b.loop = q.value(10).toBool();
            out.push_back(b);
        }
    return out;
}

bool Library::saveSfxBoard(std::vector<SfxPageRecord> &pages, std::vector<SfxButtonRecord> &buttons)
{
    QSqlDatabase d = m_db.db();
    d.transaction();
    QSqlQuery q(d);
    if (!q.exec(QStringLiteral("DELETE FROM sfx_button")) || !q.exec(QStringLiteral("DELETE FROM sfx_page"))) {
        d.rollback();
        return fail(q.lastError().text());
    }
    // As páginas ganham ids novos; os botões apontam pela posição da página.
    std::vector<int64_t> newIds;
    for (auto &p : pages) {
        q.prepare(QStringLiteral("INSERT INTO sfx_page (position, name, rows_, cols) VALUES (?,?,?,?)"));
        q.addBindValue(p.position);
        q.addBindValue(p.name);
        q.addBindValue(p.rows);
        q.addBindValue(p.cols);
        if (!q.exec()) {
            d.rollback();
            return fail(q.lastError().text());
        }
        const int64_t oldId = p.id;
        p.id = q.lastInsertId().toLongLong();
        for (auto &b : buttons)
            if (b.page == oldId)
                b.page = -1000000 - p.id; // marca para não colidir com ids antigos
    }
    for (auto &b : buttons) {
        if (b.page <= -1000000)
            b.page = -(b.page + 1000000);
        q.prepare(QStringLiteral("INSERT INTO sfx_button (page, slot, label, icon, color, path, hotkey, duck_music, "
                                 "stop_others, loop_) VALUES (?,?,?,?,?,?,?,?,?,?)"));
        q.addBindValue(qlonglong(b.page));
        q.addBindValue(b.slot);
        q.addBindValue(b.label);
        q.addBindValue(b.icon);
        q.addBindValue(b.color);
        q.addBindValue(b.path);
        q.addBindValue(b.hotkey);
        q.addBindValue(b.duckMusic);
        q.addBindValue(b.stopOthers);
        q.addBindValue(b.loop);
        if (!q.exec()) {
            d.rollback();
            return fail(q.lastError().text());
        }
        b.id = q.lastInsertId().toLongLong();
    }
    return d.commit() || fail(d.lastError().text());
}

// ---- Conversões ------------------------------------------------------------------------

TrackRecord trackFromInfo(const QString &path, const TrackInfo &info)
{
    TrackRecord t;
    const QFileInfo fi(path);
    t.path = fi.absoluteFilePath();
    t.title = info.title.isEmpty() ? fi.completeBaseName() : info.title;
    t.artist = info.artist;
    t.album = info.album;
    t.genre = info.genre;
    t.year = info.year;
    t.durationMs = info.durationMs;
    t.fileMtime = fi.lastModified().toMSecsSinceEpoch();
    t.fileSize = fi.size();
    return t;
}

QueueEntry entryFromTrack(const TrackRecord &t, bool noFade)
{
    QueueEntry e;
    e.trackId = t.id;
    e.path = t.path;
    e.title = t.title;
    e.artist = t.artist;
    e.album = t.album;
    e.durationMs = t.durationMs;
    e.cueInMs = t.cueInMs;
    e.introMs = t.introMs;
    e.fadeOutMs = t.fadeOutMs;
    e.cueOutMs = t.cueOutMs;
    e.noFade = noFade || t.noFade;
    e.missing = t.missing;
    e.analyzed = t.analyzed;
    // Normalização (seção 5.7): leva a -18 LUFS, sem passar de -1 dBFS de pico.
    if (t.analyzed && t.loudnessLufs < -0.5) {
        double g = -18.0 - t.loudnessLufs;
        g = std::clamp(g, -12.0, 12.0);
        g = std::min(g, -1.0 - t.peakDbfs);
        e.gain = float(std::pow(10.0, g / 20.0));
    }
    return e;
}

} // namespace brs
