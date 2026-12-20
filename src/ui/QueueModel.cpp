// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/QueueModel.h"

#include <QApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFont>
#include <QIcon>
#include <QMimeData>
#include <QPalette>
#include <QStyle>
#include <QUrl>

#include <algorithm>

#include "app/Station.h"
#include "automation/Schedule.h"
#include "ui/MimeTypes.h"

namespace brs {

QString formatDuration(int64_t ms)
{
    if (ms < 0)
        return QStringLiteral("--:--");
    const int64_t s = (ms + 500) / 1000;
    if (s >= 3600)
        return QStringLiteral("%1:%2:%3")
            .arg(s / 3600)
            .arg((s / 60) % 60, 2, 10, QLatin1Char('0'))
            .arg(s % 60, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

QueueModel::QueueModel(Station &station, int player, QObject *parent)
    : QAbstractTableModel(parent), m_station(station), m_player(player)
{
    connect(&station, &Station::queueChanged, this, [this](int p) {
        if (p == m_player)
            refresh();
    });
    connect(&station, &Station::trackStarted, this, [this](int p, const QueueEntry &) {
        if (p == m_player)
            refresh();
    });
    connect(&station, &Station::playerIdle, this, [this](int p) {
        if (p == m_player)
            refresh();
    });
    refresh();
}

int QueueModel::offset() const
{
    const QueueManager &q = m_station.player(m_player);
    return (q.current() && q.isPlaying()) ? 1 : 0;
}

int QueueModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    return offset() + int(m_station.player(m_player).entries().size());
}

int QueueModel::columnCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : ColCount; }

int QueueModel::queuePosForRow(int row) const
{
    const int n = int(m_station.player(m_player).entries().size());
    return std::clamp(row - offset(), 0, n);
}

const QueueEntry *QueueModel::entryAt(int row) const
{
    const QueueManager &q = m_station.player(m_player);
    if (isCurrentRow(row))
        return q.current();
    const int i = row - offset();
    if (i < 0 || i >= int(q.entries().size()))
        return nullptr;
    return &q.entries()[size_t(i)];
}

uint64_t QueueModel::idAt(int row) const
{
    if (isCurrentRow(row))
        return 0;
    const QueueEntry *e = entryAt(row);
    return e ? e->id : 0;
}

int QueueModel::rowOfId(uint64_t id) const
{
    const int i = m_station.player(m_player).indexOf(id);
    return i < 0 ? -1 : i + offset();
}

QString QueueModel::formatClock(int64_t ms) const
{
    if (ms < 0)
        return QStringLiteral("--:--:--");
    const QTime t = QDateTime::fromMSecsSinceEpoch(ms).time();
    const bool h24 = m_station.settings().value(QStringLiteral("general/clock_24h"), true).toBool();
    return QLocale().toString(t, h24 ? QStringLiteral("HH:mm:ss") : QStringLiteral("h:mm:ss AP"));
}

QueueModel::Times QueueModel::computeTimes(const std::vector<QueueEntry> &entries) const
{
    Times t;
    const int64_t now = QDateTime::currentMSecsSinceEpoch();
    const int64_t rem = m_station.remainingMs(m_player);
    const int xf = m_station.crossfadeMs();
    int64_t first = now;
    if (offset() == 1) {
        const EngineSnapshot &s = m_station.snapshot();
        const DeckSnapshot &d = s.decks[m_player][s.currentDeck[m_player]];
        t.currentStart = s.sampleRate ? now - d.positionFrames * 1000 / s.sampleRate : now;
        if (rem >= 0) {
            const QueueEntry *next = nullptr;
            for (const auto &e : entries)
                if (!e.isSeparator()) {
                    next = &e;
                    break;
                }
            const QueueEntry *cur = m_station.player(m_player).current();
            const bool hard = !next || (cur && cur->noFade) || next->noFade;
            first = now + (hard ? rem : std::max<int64_t>(0, rem - std::min<int64_t>(xf, rem)));
        } else {
            first = -1;
        }
    } else if (!m_station.player(m_player).isPlaying()) {
        // Parado: se o outro player continua neste ao terminar, começa depois dele (seção 7.1).
        const int other = 1 - m_player;
        if (m_station.playerConfig(other).endAction == QueueEndAction::ContinueOther
            && m_station.player(other).isPlaying()) {
            const int64_t orem = m_station.remainingMs(other);
            const int64_t oend = predictedEnd(m_station.player(other).entries(), now + std::max<int64_t>(0, orem), xf);
            first = oend >= 0 ? std::max<int64_t>(now, oend - xf) : -1;
        }
    }
    const auto rows = predictSchedule(entries, first, xf);
    t.start.reserve(rows.size());
    for (const auto &r : rows)
        t.start.push_back(r.startMs);
    return t;
}

QVariant QueueModel::data(const QModelIndex &index, int role) const
{
    const QueueEntry *e = entryAt(index.row());
    if (!e)
        return {};
    const bool current = isCurrentRow(index.row());
    const int qi = index.row() - offset();
    const QueueManager &q = m_station.player(m_player);
    const bool pinned = current || q.isPinned(e->id);
    switch (role) {
    case IdRole:
        return QVariant::fromValue<qulonglong>(current ? 0 : e->id);
    case PathRole:
        return e->path;
    case SeparatorRole:
        return e->isSeparator();
    case PinnedRole:
        return pinned;
    case Qt::DisplayRole: {
        int64_t start = -1;
        if (current)
            start = m_times.currentStart;
        else if (m_previewing)
            start = m_previewStart.value(e->id, -1);
        else if (qi >= 0 && size_t(qi) < m_times.start.size()) {
            start = m_times.start[size_t(qi)];
        }
        if (e->isSeparator()) {
            if (index.column() == ColStart)
                return e->scheduled.isValid() ? formatClock(QDateTime(QDate::currentDate(), e->scheduled).toMSecsSinceEpoch())
                                              : formatClock(start);
            if (index.column() == ColTitle)
                return QStringLiteral("── %1 ──").arg(e->title);
            if (index.column() == ColArtist && e->scheduled.isValid() && start >= 0) {
                // Diferença entre o horário marcado e a hora prevista.
                const int64_t marked = QDateTime(QDate::currentDate(), e->scheduled).toMSecsSinceEpoch();
                const int64_t diff = start - marked;
                if (std::llabs(diff) < 1000)
                    return tr("on time");
                return diff > 0 ? tr("+%1 late").arg(formatDuration(diff)) : tr("-%1 early").arg(formatDuration(-diff));
            }
            return {};
        }
        switch (index.column()) {
        case ColStart: return formatClock(start);
        case ColTitle: return e->missing ? tr("%1 (not found)").arg(e->title) : e->title;
        case ColArtist: return e->artist;
        case ColDuration: return formatDuration(e->playMs());
        case ColCategory: return e->category;
        }
        return {};
    }
    case Qt::ToolTipRole:
        if (pinned)
            return current ? tr("On air (locked)") : tr("Loaded for the next transition (locked)");
        return e->path;
    case Qt::DecorationRole:
        if (index.column() == ColTitle && pinned)
            return QApplication::style()->standardIcon(QStyle::SP_DialogNoButton);
        return {};
    case Qt::FontRole: {
        QFont f;
        if (current || q.isLoaded(e->id))
            f.setBold(true);
        if (e->isSeparator())
            f.setItalic(true);
        return f;
    }
    case Qt::ForegroundRole: {
        QColor c = QApplication::palette().color(QPalette::Text);
        if (e->missing)
            c = QColor(160, 160, 160);
        if (m_dragging.contains(e->id))
            c.setAlpha(90); // semitransparente no lugar de origem durante o arrasto
        return c;
    }
    case Qt::BackgroundRole:
        if (current)
            return QColor(198, 40, 40, 60);
        if (e->isSeparator())
            return QColor(120, 120, 120, 40);
        return {};
    case Qt::TextAlignmentRole:
        if (index.column() == ColDuration || index.column() == ColStart)
            return int(Qt::AlignRight | Qt::AlignVCenter);
        return {};
    }
    return {};
}

QVariant QueueModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    switch (section) {
    case ColStart:
        //: Column: the time the track starts (a noun, not the verb).
        return tr("Start");
    case ColTitle: return tr("Title");
    case ColArtist: return tr("Artist");
    case ColDuration: return tr("Duration");
    case ColCategory: return tr("Category");
    }
    return {};
}

Qt::ItemFlags QueueModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags f = Qt::ItemIsDropEnabled;
    if (!index.isValid())
        return f;
    f |= Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    const uint64_t id = idAt(index.row());
    if (id && !m_station.player(m_player).isPinned(id))
        f |= Qt::ItemIsDragEnabled;
    return f;
}

Qt::DropActions QueueModel::supportedDropActions() const { return Qt::CopyAction | Qt::MoveAction; }
Qt::DropActions QueueModel::supportedDragActions() const { return Qt::CopyAction | Qt::MoveAction; }

QStringList QueueModel::mimeTypes() const
{
    return {mime::kQueueItems, mime::kTracks, mime::kPlaylist, QStringLiteral("text/uri-list")};
}

QMimeData *QueueModel::mimeData(const QModelIndexList &indexes) const
{
    std::vector<uint64_t> ids;
    QList<QUrl> urls;
    std::vector<int> rows;
    for (const QModelIndex &i : indexes)
        if (i.column() == 0)
            rows.push_back(i.row());
    std::sort(rows.begin(), rows.end());
    for (int r : rows) {
        const uint64_t id = idAt(r);
        if (!id || m_station.player(m_player).isPinned(id))
            continue;
        ids.push_back(id);
        if (const QueueEntry *e = entryAt(r); e && !e->isSeparator())
            urls << QUrl::fromLocalFile(e->path);
    }
    auto *md = new QMimeData;
    md->setData(mime::kQueueItems, mime::packQueueItems(m_player, ids));
    md->setUrls(urls); // também solta no gerenciador de arquivos e no painel de playlists
    return md;
}

bool QueueModel::canDropMimeData(const QMimeData *data, Qt::DropAction, int, int, const QModelIndex &) const
{
    return data->hasFormat(mime::kQueueItems) || data->hasFormat(mime::kTracks) || data->hasFormat(mime::kPlaylist)
           || data->hasUrls();
}

bool QueueModel::dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int, const QModelIndex &parent)
{
    QElapsedTimer timer;
    timer.start();
    if (row < 0)
        row = parent.isValid() ? parent.row() : rowCount();
    const int pos = queuePosForRow(row);
    clearDragPreview();
    setDragging({});
    bool ok = false;
    if (data->hasFormat(mime::kQueueItems)) {
        int from = 0;
        std::vector<uint64_t> ids;
        mime::unpackQueueItems(data->data(mime::kQueueItems), from, ids);
        if (from == m_player)
            ok = m_station.player(m_player).moveMany(ids, pos) || true;
        else
            ok = m_station.transfer(from, m_player, ids, pos, action == Qt::CopyAction);
    } else if (data->hasFormat(mime::kTracks)) {
        ok = m_station.enqueueTracks(m_player, mime::unpackTracks(data->data(mime::kTracks)), pos) > 0;
    } else {
        QStringList paths;
        if (data->hasFormat(mime::kPlaylist))
            paths << QString::fromUtf8(data->data(mime::kPlaylist));
        else
            for (const QUrl &u : data->urls())
                if (u.isLocalFile())
                    paths << u.toLocalFile();
        if (!paths.isEmpty()) {
            const QString cfg = m_station.settings().value(QStringLiteral("drops/import_mode"), QStringLiteral("import")).toString();
            DropImportMode mode = cfg == QLatin1String("transient") ? DropImportMode::Transient : DropImportMode::Import;
            if (cfg == QLatin1String("ask") && askImportMode && !askImportMode(mode))
                return false;
            ok = m_station.dropOnQueue(m_player, paths, pos, mode).added > 0;
        }
    }
    m_lastDropMs = timer.elapsed();
    // Sempre "false" para arrastos de fila: quem move é o QueueManager, não a vista.
    return ok && !data->hasFormat(mime::kQueueItems);
}

void QueueModel::setDragPreview(const std::vector<uint64_t> &ids, int row)
{
    // Calcula a ordem como se a soltura já tivesse acontecido.
    const auto &entries = m_station.player(m_player).entries();
    const int pos = queuePosForRow(row);
    std::vector<QueueEntry> moved, rest;
    int before = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        const bool isMoved = std::find(ids.begin(), ids.end(), entries[i].id) != ids.end();
        if (isMoved) {
            moved.push_back(entries[i]);
            if (int(i) < pos)
                ++before;
        } else {
            rest.push_back(entries[i]);
        }
    }
    const int at = std::clamp(pos - before, 0, int(rest.size()));
    rest.insert(rest.begin() + at, moved.begin(), moved.end());
    const Times t = computeTimes(rest);
    m_previewStart.clear();
    for (size_t k = 0; k < rest.size() && k < t.start.size(); ++k)
        m_previewStart.insert(rest[k].id, t.start[k]);
    m_previewing = !moved.empty();
    Q_EMIT dataChanged(index(0, ColStart), index(std::max(0, rowCount() - 1), ColStart));
}

void QueueModel::clearDragPreview()
{
    if (!m_previewing)
        return;
    m_previewing = false;
    m_previewStart.clear();
    Q_EMIT dataChanged(index(0, ColStart), index(std::max(0, rowCount() - 1), ColStart));
}

void QueueModel::setDragging(const QSet<uint64_t> &ids)
{
    m_dragging = ids;
    if (rowCount() > 0)
        Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, ColCount - 1), {Qt::ForegroundRole});
}

void QueueModel::refresh()
{
    beginResetModel();
    m_times = computeTimes(m_station.player(m_player).entries());
    endResetModel();
}

void QueueModel::refreshTimes()
{
    m_times = computeTimes(m_station.player(m_player).entries());
    if (rowCount() > 0)
        Q_EMIT dataChanged(index(0, ColStart), index(rowCount() - 1, ColArtist));
}

} // namespace brs
