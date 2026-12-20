// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — cache das formas de onda reduzidas (~/.cache/brstream/waveforms/).
#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QString>

#include <cstdint>
#include <vector>

namespace brs::waveform {

inline QString cacheFile(const QString &cacheDir, const QString &path)
{
    const QByteArray h = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex();
    return cacheDir + QStringLiteral("/waveforms/") + QString::fromLatin1(h) + QStringLiteral(".wf");
}

inline bool save(const QString &cacheDir, const QString &path, const std::vector<uint8_t> &peaks)
{
    QDir().mkpath(cacheDir + QStringLiteral("/waveforms"));
    QFile f(cacheFile(cacheDir, path));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    return f.write(reinterpret_cast<const char *>(peaks.data()), qint64(peaks.size())) == qint64(peaks.size());
}

// Picos 0..255, 100 por segundo. Vazio se não houver.
inline QByteArray load(const QString &cacheDir, const QString &path)
{
    QFile f(cacheFile(cacheDir, path));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace brs::waveform
