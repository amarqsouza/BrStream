// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automation/Rotation.h"

#include <QFileInfo>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>

#include <algorithm>
#include <map>

namespace brs {

QString selectionMethodName(SelectionMethod m)
{
    switch (m) {
    case SelectionMethod::Random: return QStringLiteral("random");
    case SelectionMethod::LeastRecentlyPlayed: return QStringLiteral("lrp");
    case SelectionMethod::Weighted: return QStringLiteral("weighted");
    case SelectionMethod::InOrder: return QStringLiteral("order");
    case SelectionMethod::CategoryQueue: return QStringLiteral("queue");
    }
    return QStringLiteral("lrp");
}

SelectionMethod selectionMethodFromName(const QString &s)
{
    if (s == QLatin1String("random"))
        return SelectionMethod::Random;
    if (s == QLatin1String("weighted"))
        return SelectionMethod::Weighted;
    if (s == QLatin1String("order"))
        return SelectionMethod::InOrder;
    if (s == QLatin1String("queue"))
        return SelectionMethod::CategoryQueue;
    return SelectionMethod::LeastRecentlyPlayed;
}

namespace {
QString norm(const QString &s) { return s.simplified().toCaseFolded(); }

PlayMark markOf(const TrackRecord &t, int64_t at)
{
    return PlayMark{t.id, t.title, t.artist, t.album, at};
}
} // namespace

// ---- Regras de separação ------------------------------------------------------

bool RotationEngine::violates(const PlayMark &c, const std::vector<PlayMark> &marks, const SeparationRules &r, int level)
{
    if (!r.enforce || level >= 3)
        return false;
    const QString title = norm(c.title), artist = norm(c.artist), album = norm(c.album);
    for (const auto &m : marks) {
        const double minutes = double(std::llabs(c.atMs - m.atMs)) / 60000.0;
        const QString mArtist = norm(m.artist);
        // Título: a mesma música (título + artista, ou a mesma faixa).
        const bool sameSong = (c.trackId >= 0 && c.trackId == m.trackId)
                              || (!title.isEmpty() && title == norm(m.title) && artist == mArtist);
        if (sameSong && minutes < r.titleMinutes)
            return true;
        if (level < 2 && !artist.isEmpty() && artist == mArtist && minutes < r.artistMinutes)
            return true;
        if (level < 1 && !album.isEmpty() && album == norm(m.album) && artist == mArtist && minutes < r.albumMinutes)
            return true;
    }
    return false;
}

RotationEngine::RotationEngine(Library &lib, uint32_t seed) : m_lib(lib), m_rng(seed) {}

std::vector<PlayMark> RotationEngine::historyMarks(int64_t atMs, const SeparationRules &r) const
{
    const int maxMin = std::max({r.titleMinutes, r.artistMinutes, r.albumMinutes});
    std::vector<PlayMark> out;
    for (const auto &h : m_lib.recentHistory(atMs - int64_t(maxMin) * 60000))
        out.push_back(PlayMark{h.trackId, h.title, h.artist, h.album, h.startedAt});
    return out;
}

RotationEngine::Pick RotationEngine::pick(int64_t categoryId, SelectionMethod method, const SeparationRules &rules,
                                          int64_t atMs, const std::vector<PlayMark> &planned)
{
    Pick result;
    const std::vector<TrackRecord> all = m_lib.tracksInCategory(categoryId);
    if (all.empty()) {
        result.log = QStringLiteral("categoria %1 vazia").arg(categoryId);
        return result;
    }
    std::vector<PlayMark> marks = historyMarks(atMs, rules);
    marks.insert(marks.end(), planned.begin(), planned.end());

    // Quando já está planejada, conta como "tocada" na hora prevista (LRP).
    std::map<int64_t, int64_t> plannedAt;
    for (const auto &m : planned)
        if (m.trackId >= 0)
            plannedAt[m.trackId] = std::max(plannedAt[m.trackId], m.atMs);

    // Relaxa na ordem álbum → artista → título (seção 7.3).
    std::vector<const TrackRecord *> eligible;
    int level = rules.enforce ? 0 : 3;
    for (; level <= 3; ++level) {
        eligible.clear();
        for (const auto &t : all)
            if (!violates(markOf(t, atMs), marks, rules, level))
                eligible.push_back(&t);
        if (!eligible.empty())
            break;
    }
    result.relaxed = rules.enforce ? level : 0;
    if (rules.enforce && level > 0) {
        static const char *names[] = {"", "álbum", "álbum e artista", "álbum, artista e título"};
        result.log = QStringLiteral("regras relaxadas na categoria %1: %2").arg(categoryId).arg(QString::fromUtf8(names[level]));
    }

    const TrackRecord *chosen = nullptr;
    switch (method) {
    case SelectionMethod::Random: {
        std::uniform_int_distribution<size_t> d(0, eligible.size() - 1);
        chosen = eligible[d(m_rng)];
        break;
    }
    case SelectionMethod::LeastRecentlyPlayed: {
        auto last = [&](const TrackRecord *t) {
            auto it = plannedAt.find(t->id);
            return std::max(t->lastPlayedAt, it == plannedAt.end() ? int64_t(0) : it->second);
        };
        int64_t best = INT64_MAX;
        std::vector<const TrackRecord *> ties;
        for (const auto *t : eligible) {
            const int64_t l = last(t);
            if (l < best) {
                best = l;
                ties.assign(1, t);
            } else if (l == best) {
                ties.push_back(t);
            }
        }
        std::uniform_int_distribution<size_t> d(0, ties.size() - 1);
        chosen = ties[d(m_rng)];
        break;
    }
    case SelectionMethod::Weighted: {
        std::vector<double> w;
        for (const auto *t : eligible)
            w.push_back(std::max(0.0, t->weight));
        if (std::all_of(w.begin(), w.end(), [](double x) { return x <= 0.0; }))
            std::fill(w.begin(), w.end(), 1.0);
        std::discrete_distribution<size_t> d(w.begin(), w.end());
        chosen = eligible[d(m_rng)];
        break;
    }
    case SelectionMethod::InOrder: {
        const QString key = QStringLiteral("rotation.order.%1").arg(categoryId);
        const int64_t cursor = m_lib.setting(key, -1).toLongLong();
        std::vector<const TrackRecord *> sorted = eligible;
        std::sort(sorted.begin(), sorted.end(), [](auto *a, auto *b) { return a->id < b->id; });
        chosen = sorted.front();
        for (const auto *t : sorted)
            if (t->id > cursor) {
                chosen = t;
                break;
            }
        m_lib.setSetting(key, qlonglong(chosen->id));
        break;
    }
    case SelectionMethod::CategoryQueue: {
        // "Baralho" da categoria: toca todas antes de repetir.
        const QString key = QStringLiteral("rotation.deck.%1").arg(categoryId);
        QJsonArray deck = QJsonDocument::fromJson(m_lib.setting(key).toString().toUtf8()).array();
        auto findIn = [&](const QJsonArray &arr) -> int {
            for (int i = 0; i < arr.size(); ++i)
                for (const auto *t : eligible)
                    if (t->id == arr[i].toInteger())
                        return i;
            return -1;
        };
        int at = findIn(deck);
        if (at < 0) {
            std::vector<int64_t> ids;
            for (const auto &t : all)
                ids.push_back(t.id);
            std::shuffle(ids.begin(), ids.end(), m_rng);
            deck = QJsonArray();
            for (int64_t id : ids)
                deck.append(qint64(id));
            at = findIn(deck);
        }
        const int64_t id = deck[at].toInteger();
        deck.removeAt(at);
        m_lib.setSetting(key, QString::fromUtf8(QJsonDocument(deck).toJson(QJsonDocument::Compact)));
        for (const auto *t : eligible)
            if (t->id == id)
                chosen = t;
        break;
    }
    }
    if (chosen)
        result.track = *chosen;
    return result;
}

// ---- Clockwheels ------------------------------------------------------------------

namespace {
QJsonObject slotExtra(const ClockSlot &s)
{
    QJsonObject o;
    o[QStringLiteral("type")] = s.type == ClockSlot::Type::Playlist ? QStringLiteral("playlist") : QStringLiteral("category");
    if (s.type == ClockSlot::Type::Playlist) {
        o[QStringLiteral("playlist")] = s.playlistPath;
        o[QStringLiteral("count")] = s.playlistCount;
    }
    if (s.rules) {
        QJsonObject r;
        r[QStringLiteral("enforce")] = s.rules->enforce;
        r[QStringLiteral("title")] = s.rules->titleMinutes;
        r[QStringLiteral("artist")] = s.rules->artistMinutes;
        r[QStringLiteral("album")] = s.rules->albumMinutes;
        o[QStringLiteral("rules")] = r;
    }
    return o;
}
} // namespace

std::vector<Clockwheel> ClockwheelStore::all() const
{
    std::vector<Clockwheel> out;
    QSqlQuery q(m_lib.database().db());
    std::vector<int64_t> ids;
    if (q.exec(QStringLiteral("SELECT id FROM clockwheel ORDER BY name")))
        while (q.next())
            ids.push_back(q.value(0).toLongLong());
    for (int64_t id : ids)
        if (auto c = byId(id))
            out.push_back(*c);
    return out;
}

std::optional<Clockwheel> ClockwheelStore::byId(int64_t id) const
{
    QSqlQuery q(m_lib.database().db());
    q.prepare(QStringLiteral("SELECT name FROM clockwheel WHERE id=?"));
    q.addBindValue(qlonglong(id));
    if (!q.exec() || !q.next())
        return std::nullopt;
    Clockwheel c;
    c.id = id;
    c.name = q.value(0).toString();
    q.prepare(QStringLiteral("SELECT category_id, selection_method, rules_json FROM clock_slot WHERE clockwheel_id=? "
                             "ORDER BY position"));
    q.addBindValue(qlonglong(id));
    if (q.exec())
        while (q.next()) {
            ClockSlot s;
            s.categoryId = q.value(0).isNull() ? -1 : q.value(0).toLongLong();
            s.method = selectionMethodFromName(q.value(1).toString());
            const QJsonObject o = QJsonDocument::fromJson(q.value(2).toString().toUtf8()).object();
            if (o.value(QStringLiteral("type")).toString() == QLatin1String("playlist")) {
                s.type = ClockSlot::Type::Playlist;
                s.playlistPath = o.value(QStringLiteral("playlist")).toString();
                s.playlistCount = o.value(QStringLiteral("count")).toInt();
            }
            if (o.contains(QStringLiteral("rules"))) {
                const QJsonObject r = o.value(QStringLiteral("rules")).toObject();
                SeparationRules rules;
                rules.enforce = r.value(QStringLiteral("enforce")).toBool(true);
                rules.titleMinutes = r.value(QStringLiteral("title")).toInt(180);
                rules.artistMinutes = r.value(QStringLiteral("artist")).toInt(60);
                rules.albumMinutes = r.value(QStringLiteral("album")).toInt(30);
                s.rules = rules;
            }
            c.slots.push_back(s);
        }
    return c;
}

int64_t ClockwheelStore::save(Clockwheel &c)
{
    QSqlDatabase d = m_lib.database().db();
    d.transaction();
    QSqlQuery q(d);
    if (c.id < 0) {
        q.prepare(QStringLiteral("INSERT INTO clockwheel (name) VALUES (?)"));
        q.addBindValue(c.name);
        if (!q.exec()) {
            d.rollback();
            return -1;
        }
        c.id = q.lastInsertId().toLongLong();
    } else {
        q.prepare(QStringLiteral("UPDATE clockwheel SET name=? WHERE id=?"));
        q.addBindValue(c.name);
        q.addBindValue(qlonglong(c.id));
        q.exec();
        q.prepare(QStringLiteral("DELETE FROM clock_slot WHERE clockwheel_id=?"));
        q.addBindValue(qlonglong(c.id));
        q.exec();
    }
    int pos = 0;
    for (const auto &s : c.slots) {
        q.prepare(QStringLiteral("INSERT INTO clock_slot (clockwheel_id, position, category_id, selection_method, rules_json) "
                                 "VALUES (?,?,?,?,?)"));
        q.addBindValue(qlonglong(c.id));
        q.addBindValue(pos++);
        q.addBindValue(s.categoryId >= 0 ? QVariant(qlonglong(s.categoryId)) : QVariant(QMetaType(QMetaType::LongLong)));
        q.addBindValue(selectionMethodName(s.method));
        q.addBindValue(QString::fromUtf8(QJsonDocument(slotExtra(s)).toJson(QJsonDocument::Compact)));
        if (!q.exec()) {
            d.rollback();
            return -1;
        }
    }
    d.commit();
    return c.id;
}

bool ClockwheelStore::remove(int64_t id)
{
    QSqlQuery q(m_lib.database().db());
    q.prepare(QStringLiteral("DELETE FROM clock_slot WHERE clockwheel_id=?"));
    q.addBindValue(qlonglong(id));
    q.exec();
    q.prepare(QStringLiteral("DELETE FROM clock_schedule WHERE clockwheel_id=?"));
    q.addBindValue(qlonglong(id));
    q.exec();
    q.prepare(QStringLiteral("DELETE FROM clockwheel WHERE id=?"));
    q.addBindValue(qlonglong(id));
    return q.exec();
}

bool ClockwheelStore::setSchedule(int weekday, int hour, int64_t clockwheelId)
{
    QSqlQuery q(m_lib.database().db());
    q.prepare(QStringLiteral("DELETE FROM clock_schedule WHERE weekday=? AND hour=?"));
    q.addBindValue(weekday);
    q.addBindValue(hour);
    q.exec();
    if (clockwheelId < 0)
        return true;
    q.prepare(QStringLiteral("INSERT INTO clock_schedule (weekday, hour, clockwheel_id) VALUES (?,?,?)"));
    q.addBindValue(weekday);
    q.addBindValue(hour);
    q.addBindValue(qlonglong(clockwheelId));
    return q.exec();
}

std::optional<int64_t> ClockwheelStore::scheduled(int weekday, int hour) const
{
    QSqlQuery q(m_lib.database().db());
    q.prepare(QStringLiteral("SELECT clockwheel_id FROM clock_schedule WHERE weekday=? AND hour=?"));
    q.addBindValue(weekday);
    q.addBindValue(hour);
    if (q.exec() && q.next())
        return q.value(0).toLongLong();
    return std::nullopt;
}

std::optional<Clockwheel> ClockwheelStore::forTime(const QDateTime &t) const
{
    if (auto id = scheduled(t.date().dayOfWeek(), t.time().hour()))
        if (auto c = byId(*id))
            return c;
    const int64_t def = m_lib.setting(QStringLiteral("autodj.default_clockwheel"), -1).toLongLong();
    if (def >= 0)
        return byId(def);
    return std::nullopt;
}

// ---- Auto DJ -----------------------------------------------------------------------

AutoDj::AutoDj(Library &lib, RotationEngine &rotation, ClockwheelStore &clocks)
    : m_lib(lib), m_rotation(rotation), m_clocks(clocks)
{
}

QStringList AutoDj::takeLog()
{
    QStringList l;
    l.swap(m_log);
    return l;
}

std::optional<QueueEntry> AutoDj::nextFromClock(int64_t atMs, std::vector<PlayMark> &planned)
{
    if (!m_playlistBuffer.empty()) {
        QueueEntry e = m_playlistBuffer.front();
        m_playlistBuffer.erase(m_playlistBuffer.begin());
        return e;
    }
    const QDateTime when = QDateTime::fromMSecsSinceEpoch(atMs);
    std::optional<Clockwheel> cw = clockFor(atMs);
    if (!cw || cw->slots.empty())
        return std::nullopt;
    // O clockwheel recomeça a cada hora (ou quando muda).
    if (cw->id != m_cursorClock || when.time().hour() != m_cursorHour) {
        m_cursorClock = cw->id;
        m_cursorHour = when.time().hour();
        m_cursor = 0;
    }
    for (size_t attempt = 0; attempt < cw->slots.size(); ++attempt) {
        const ClockSlot &slot = cw->slots[m_cursor % cw->slots.size()];
        ++m_cursor;
        if (slot.type == ClockSlot::Type::Playlist) {
            if (!loadPlaylist)
                continue;
            std::vector<QueueEntry> items = loadPlaylist(slot.playlistPath);
            if (slot.playlistCount > 0 && int(items.size()) > slot.playlistCount)
                items.resize(size_t(slot.playlistCount));
            if (items.empty()) {
                m_log << QStringLiteral("playlist vazia ou ilegível: %1").arg(slot.playlistPath);
                continue;
            }
            m_playlistBuffer.assign(items.begin() + 1, items.end());
            m_lastSlot = QFileInfo(slot.playlistPath).completeBaseName();
            return items.front();
        }
        const SeparationRules rules = slot.rules.value_or(m_rotation.globalRules());
        RotationEngine::Pick p = m_rotation.pick(slot.categoryId, slot.method, rules, atMs, planned);
        if (!p.log.isEmpty())
            m_log << p.log;
        if (!p.track)
            continue;
        QueueEntry e = entryFromTrack(*p.track, m_lib.isNoFade(p.track->id));
        if (auto c = m_lib.categoryById(slot.categoryId))
            e.category = c->name;
        m_lastSlot = e.category;
        return e;
    }
    return std::nullopt;
}

std::optional<Clockwheel> AutoDj::clockFor(int64_t atMs) const
{
    if (m_override && (m_overrideUntil == 0 || atMs < m_overrideUntil))
        return m_override;
    std::optional<Clockwheel> cw = m_clocks.forTime(QDateTime::fromMSecsSinceEpoch(atMs));
    return cw ? cw : m_default;
}

std::optional<QueueEntry> AutoDj::categoryEntry(int64_t categoryId, int64_t atMs, const std::vector<PlayMark> &planned,
                                                SelectionMethod method, bool enforce)
{
    SeparationRules rules = m_rotation.globalRules();
    rules.enforce = enforce;
    RotationEngine::Pick p = m_rotation.pick(categoryId, method, rules, atMs, planned);
    if (!p.log.isEmpty())
        m_log << p.log;
    if (!p.track)
        return std::nullopt;
    QueueEntry e = entryFromTrack(*p.track, m_lib.isNoFade(p.track->id));
    if (auto c = m_lib.categoryById(categoryId))
        e.category = c->name;
    return e;
}

std::vector<AutoDj::SimRow> AutoDj::simulate(const Clockwheel &c, int64_t startMs, int64_t untilMs, int64_t crossfadeMs,
                                             std::vector<PlayMark> planned)
{
    // Uma cópia com o clockwheel forçado: o estado (cursor, playlist em andamento,
    // log) deste Auto DJ fica intacto.
    RotationEngine rotation(m_lib, 12345);
    rotation.setGlobalRules(m_rotation.globalRules());
    AutoDj sim(m_lib, rotation, m_clocks);
    sim.loadPlaylist = loadPlaylist;
    sim.setOverride(c);
    std::vector<SimRow> out;
    int64_t t = startMs;
    while (t < untilMs && out.size() < 200) {
        std::optional<QueueEntry> e = sim.nextFromClock(t, planned);
        if (!e)
            break;
        planned.push_back(PlayMark{e->trackId, e->title, e->artist, e->album, t});
        out.push_back(SimRow{t, *e, sim.m_lastSlot});
        const int64_t len = e->playMs() > 0 ? e->playMs() : 180000;
        t += e->noFade ? len : std::max<int64_t>(len / 2, len - crossfadeMs);
    }
    return out;
}

std::optional<QueueEntry> AutoDj::emergencyEntry()
{
    if (m_emergency < 0)
        return std::nullopt;
    RotationEngine::Pick p = m_rotation.pick(m_emergency, SelectionMethod::LeastRecentlyPlayed, SeparationRules{false},
                                             0, {});
    if (!p.track)
        return std::nullopt;
    QueueEntry e = entryFromTrack(*p.track, m_lib.isNoFade(p.track->id));
    e.addedBy = QStringLiteral("emergency");
    return e;
}

int AutoDj::fill(QueueManager &queue, int64_t firstStartMs, std::vector<PlayMark> planned, int64_t crossfadeMs)
{
    if (!m_enabled)
        return 0;
    int added = 0;
    int64_t t = firstStartMs;
    while (queue.pendingTracks() < m_minQueue && added < 20) {
        std::optional<QueueEntry> e = nextFromClock(t, planned);
        if (!e) {
            e = emergencyEntry();
            if (!e) {
                m_log << QStringLiteral("Auto DJ sem faixas para tocar (nem na categoria de emergência)");
                break;
            }
            m_log << QStringLiteral("categoria de emergência: %1").arg(e->displayName());
        }
        if (e->addedBy.isEmpty())
            e->addedBy = QStringLiteral("auto");
        planned.push_back(PlayMark{e->trackId, e->title, e->artist, e->album, t});
        const int64_t len = e->playMs() > 0 ? e->playMs() : 180000;
        t += e->noFade ? len : std::max<int64_t>(len / 2, len - crossfadeMs);
        queue.autoAppend(std::move(*e));
        ++added;
    }
    return added;
}

} // namespace brs
