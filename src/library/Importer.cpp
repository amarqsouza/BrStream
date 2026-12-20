// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "library/Importer.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFileInfo>
#include <QRunnable>
#include <QThread>

#include "library/Library.h"
#include "library/Playlist.h"

namespace brs {

Importer::Importer(Library &lib, MediaProvider &media, QObject *parent) : QObject(parent), m_lib(lib), m_media(media)
{
    m_pool.setMaxThreadCount(std::max(1, std::min(2, QThread::idealThreadCount() / 2)));
    m_pool.setThreadPriority(QThread::LowPriority);
    m_flush.setInterval(100);
    connect(&m_flush, &QTimer::timeout, this, &Importer::flushResults);
}

Importer::~Importer() { cancelAll(); }

void Importer::cancelAll()
{
    m_cancel.store(true);
    m_pool.clear();
    m_pool.waitForDone();
    m_cancel.store(false);
    std::lock_guard lock(m_mutex);
    m_results.clear();
    m_pending.store(0);
}

namespace {
void expandInto(const QString &path, int depth, QStringList &out, QStringList &stack, QStringList *warnings)
{
    const QFileInfo fi(path);
    if (fi.isDir()) {
        out << playlist::scanFolder(fi.absoluteFilePath());
        return;
    }
    if (playlist::isPlaylistFile(path)) {
        const QString abs = fi.absoluteFilePath();
        if (stack.contains(abs)) {
            if (warnings)
                *warnings << QObject::tr("Circular playlist reference ignored: %1").arg(abs);
            return;
        }
        if (depth <= 0) {
            if (warnings)
                *warnings << QObject::tr("Playlist nesting too deep: %1").arg(abs);
            return;
        }
        std::vector<PlaylistItem> items;
        QString err;
        if (!playlist::load(abs, items, &err)) {
            if (warnings)
                *warnings << QObject::tr("Could not read %1: %2").arg(abs, err);
            return;
        }
        stack << abs;
        for (const auto &it : items) {
            if (playlist::isPlaylistFile(it.path))
                expandInto(it.path, depth - 1, out, stack, warnings);
            else
                out << it.path;
        }
        stack.removeLast();
        return;
    }
    if (playlist::isAudioFile(path))
        out << fi.absoluteFilePath();
    else if (warnings)
        *warnings << QObject::tr("Unsupported format: %1").arg(path);
}
} // namespace

QStringList Importer::expand(const QStringList &paths, int nestDepth, QStringList *warnings)
{
    QStringList out, stack;
    for (const QString &p : paths)
        expandInto(p, nestDepth, out, stack, warnings);
    return out;
}

void Importer::submit(const QString &path, int64_t categoryId, bool toLibrary, int priority)
{
    ++m_pending;
    if (!m_flush.isActive())
        m_flush.start();
    m_pool.start(QRunnable::create([this, path, categoryId, toLibrary] {
                     Result r{path, categoryId, toLibrary, {}};
                     if (!m_cancel.load()) {
                         r.info = m_media.analyze(path, &m_cancel);
                         if (r.info.title.isEmpty() || r.info.artist.isEmpty()) {
                             const TrackInfo tags = m_media.quickTags(path);
                             if (r.info.title.isEmpty())
                                 r.info.title = tags.title;
                             if (r.info.artist.isEmpty())
                                 r.info.artist = tags.artist;
                         }
                     }
                     std::lock_guard lock(m_mutex);
                     m_results.push_back(std::move(r));
                 }),
                 priority);
}

void Importer::importFiles(const QStringList &files, int64_t categoryId)
{
    for (const QString &f : files)
        submit(f, categoryId, true, 0);
}

void Importer::analyzeOnly(const QStringList &files, bool urgent)
{
    for (const QString &f : files)
        submit(f, -1, false, urgent ? 10 : 0);
}

void Importer::analyzePending(int limit)
{
    for (const auto &t : m_lib.tracksNotAnalyzed(limit))
        submit(t.path, -1, true, 0);
}

void Importer::flushResults()
{
    std::deque<Result> batch;
    {
        std::lock_guard lock(m_mutex);
        // Lotes pequenos para não segurar a interface.
        for (int i = 0; i < 50 && !m_results.empty(); ++i) {
            batch.push_back(std::move(m_results.front()));
            m_results.pop_front();
        }
    }
    if (!batch.empty()) {
        QSqlDatabase d = m_lib.database().db();
        d.transaction();
        for (auto &r : batch) {
            int64_t id = -1;
            if (r.toLibrary) {
                TrackRecord t = trackFromInfo(r.path, r.info);
                id = m_lib.addOrUpdateTrack(t);
                if (id >= 0) {
                    if (r.categoryId >= 0)
                        m_lib.addToCategory(id, r.categoryId);
                    if (r.info.ok)
                        m_lib.applyAnalysis(id, r.info);
                    else
                        m_lib.setMissing(id, true); // não decodifica: fica fora da rotação
                }
            }
            if (onDone)
                onDone(r.path, id, r.info);
            --m_pending;
        }
        d.commit();
        if (onProgress)
            onProgress(m_pending.load());
    }
    if (m_pending.load() == 0)
        m_flush.stop();
}

bool Importer::waitForIdle(int timeoutMs)
{
    QDeadlineTimer deadline(timeoutMs);
    while (m_pending.load() > 0) {
        if (deadline.hasExpired())
            return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return true;
}

} // namespace brs
