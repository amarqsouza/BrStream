// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "library/Playlist.h"

#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTextStream>
#include <QUrl>

#include <algorithm>
#include <map>

namespace brs::playlist {

const QStringList &audioExtensions()
{
    static const QStringList exts{QStringLiteral("mp3"),  QStringLiteral("m4a"), QStringLiteral("aac"),
                                  QStringLiteral("mp4"),  QStringLiteral("ogg"), QStringLiteral("oga"),
                                  QStringLiteral("opus"), QStringLiteral("flac"), QStringLiteral("wav"),
                                  QStringLiteral("wma")};
    return exts;
}

const QStringList &playlistExtensions()
{
    static const QStringList exts{QStringLiteral("m3u"), QStringLiteral("m3u8"), QStringLiteral("pls"),
                                  QStringLiteral("brpl")};
    return exts;
}

bool isAudioFile(const QString &path)
{
    return audioExtensions().contains(QFileInfo(path).suffix().toLower());
}

bool isPlaylistFile(const QString &path)
{
    return playlistExtensions().contains(QFileInfo(path).suffix().toLower());
}

namespace {

QString resolve(const QString &entry, const QDir &base)
{
    QString p = entry.trimmed();
    if (p.startsWith(QStringLiteral("file://")))
        p = QUrl(p).toLocalFile();
    if (QDir::isRelativePath(p))
        p = base.absoluteFilePath(p);
    return QDir::cleanPath(p);
}

// "#EXTINF:123,Artista - Título"
void parseExtinf(const QString &line, PlaylistItem &item)
{
    const int colon = line.indexOf(QLatin1Char(':'));
    const int comma = line.indexOf(QLatin1Char(','), colon + 1);
    if (colon < 0)
        return;
    bool ok = false;
    const QString secs = line.mid(colon + 1, comma < 0 ? -1 : comma - colon - 1).section(QLatin1Char(' '), 0, 0);
    const double s = secs.toDouble(&ok);
    if (ok && s >= 0)
        item.durationMs = int64_t(s * 1000.0);
    if (comma >= 0) {
        const QString text = line.mid(comma + 1).trimmed();
        const int dash = text.indexOf(QStringLiteral(" - "));
        if (dash > 0) {
            item.artist = text.left(dash).trimmed();
            item.title = text.mid(dash + 3).trimmed();
        } else {
            item.title = text;
        }
    }
}

bool loadM3u(const QString &path, std::vector<PlaylistItem> &items, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QTextStream in(&f);
    in.setEncoding(QStringConverter::Utf8); // .m3u antigo em Latin-1 é raro em Linux
    const QDir base = QFileInfo(path).absoluteDir();
    PlaylistItem pending;
    bool havePending = false;
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty())
            continue;
        if (line.startsWith(QStringLiteral("#EXTINF"), Qt::CaseInsensitive)) {
            pending = PlaylistItem{};
            parseExtinf(line, pending);
            havePending = true;
            continue;
        }
        if (line.startsWith(QLatin1Char('#')))
            continue;
        PlaylistItem item = havePending ? pending : PlaylistItem{};
        havePending = false;
        item.path = resolve(line, base);
        item.exists = QFileInfo::exists(item.path);
        items.push_back(std::move(item));
    }
    return true;
}

bool loadPls(const QString &path, std::vector<PlaylistItem> &items, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QTextStream in(&f);
    const QDir base = QFileInfo(path).absoluteDir();
    std::map<int, PlaylistItem> byIndex;
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq).trimmed().toLower();
        const QString value = line.mid(eq + 1).trimmed();
        auto index = [&](const char *prefix) -> int {
            const QString pre = QString::fromLatin1(prefix);
            if (!key.startsWith(pre))
                return -1;
            bool ok = false;
            const int i = key.mid(pre.size()).toInt(&ok);
            return ok ? i : -1;
        };
        if (int i = index("file"); i >= 0) {
            byIndex[i].path = resolve(value, base);
        } else if (int i = index("title"); i >= 0) {
            PlaylistItem tmp;
            parseExtinf(QStringLiteral("#EXTINF:-1,") + value, tmp);
            byIndex[i].title = tmp.title;
            byIndex[i].artist = tmp.artist;
        } else if (int i = index("length"); i >= 0) {
            const qint64 s = value.toLongLong();
            if (s >= 0)
                byIndex[i].durationMs = s * 1000;
        }
    }
    for (auto &[i, item] : byIndex) {
        if (item.path.isEmpty())
            continue;
        item.exists = QFileInfo::exists(item.path);
        items.push_back(std::move(item));
    }
    return true;
}

} // namespace

bool load(const QString &path, std::vector<PlaylistItem> &items, QString *error)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QLatin1String("pls"))
        return loadPls(path, items, error);
    if (ext == QLatin1String("m3u") || ext == QLatin1String("m3u8"))
        return loadM3u(path, items, error);
    if (error)
        *error = QStringLiteral("unsupported playlist format");
    return false;
}

QString pathForList(const QString &absPath, const QString &listDir)
{
    const QString dir = QDir::cleanPath(QDir(listDir).absolutePath());
    const QString p = QDir::cleanPath(absPath);
    if (p.startsWith(dir + QLatin1Char('/')))
        return QDir(dir).relativeFilePath(p);
    return p;
}

QString fileNameFor(const QString &name)
{
    QString out = name.trimmed();
    for (QChar &c : out)
        if (c == QLatin1Char('/') || c.unicode() < 0x20 || c.unicode() == 0x7f)
            c = QLatin1Char('_');
    return out.isEmpty() || out == QLatin1String(".") || out == QLatin1String("..") ? QStringLiteral("_") : out;
}

bool saveM3u8(const QString &path, const std::vector<PlaylistItem> &items, QString *error)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    const QString dir = QFileInfo(path).absolutePath();
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    out << "#EXTM3U\n";
    for (const auto &it : items) {
        const qint64 secs = it.durationMs >= 0 ? (it.durationMs + 500) / 1000 : -1;
        QString text = it.title;
        if (!it.artist.isEmpty())
            text = it.artist + QStringLiteral(" - ") + it.title;
        if (text.isEmpty())
            text = QFileInfo(it.path).completeBaseName();
        out << "#EXTINF:" << secs << ',' << text << '\n';
        out << pathForList(it.path, dir) << '\n';
    }
    out.flush();
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

static bool savePls(const QString &path, const std::vector<PlaylistItem> &items, QString *error)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    const QString dir = QFileInfo(path).absolutePath();
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    out << "[playlist]\n";
    int n = 0;
    for (const auto &it : items) {
        ++n;
        out << "File" << n << '=' << pathForList(it.path, dir) << '\n';
        out << "Title" << n << '=' << (it.artist.isEmpty() ? it.title : it.artist + QStringLiteral(" - ") + it.title) << '\n';
        out << "Length" << n << '=' << (it.durationMs >= 0 ? (it.durationMs + 500) / 1000 : -1) << '\n';
    }
    out << "NumberOfEntries=" << n << "\nVersion=2\n";
    out.flush();
    if (f.commit())
        return true;
    if (error)
        *error = f.errorString();
    return false;
}

bool save(const QString &path, const std::vector<PlaylistItem> &items, QString *error)
{
    return QFileInfo(path).suffix().compare(QLatin1String("pls"), Qt::CaseInsensitive) == 0 ? savePls(path, items, error)
                                                                                           : saveM3u8(path, items, error);
}

QStringList scanFolder(const QString &dir)
{
    QStringList files;
    QDirIterator it(dir, QDir::Files | QDir::Readable | QDir::NoDotAndDotDot, QDirIterator::Subdirectories
                                                                                   | QDirIterator::FollowSymlinks);
    while (it.hasNext()) {
        const QString f = it.next();
        if (isAudioFile(f))
            files << f;
    }
    QCollator coll;
    coll.setNumericMode(true);
    coll.setCaseSensitivity(Qt::CaseInsensitive);
    // Ordem natural, comparando pasta por pasta.
    std::sort(files.begin(), files.end(), [&](const QString &a, const QString &b) {
        const QStringList pa = QDir(dir).relativeFilePath(a).split(QLatin1Char('/'));
        const QStringList pb = QDir(dir).relativeFilePath(b).split(QLatin1Char('/'));
        const int n = int(std::min(pa.size(), pb.size()));
        for (int i = 0; i < n; ++i) {
            // Arquivos de uma pasta vêm antes das subpastas dela.
            const bool lastA = i == pa.size() - 1, lastB = i == pb.size() - 1;
            if (lastA != lastB)
                return lastA;
            const int c = coll.compare(pa[i], pb[i]);
            if (c != 0)
                return c < 0;
        }
        return pa.size() < pb.size();
    });
    return files;
}

} // namespace brs::playlist
