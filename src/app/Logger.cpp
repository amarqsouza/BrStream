// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/Logger.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QTextStream>

namespace brs {

Logger::Logger(QString dir, int keepDays) : m_dir(std::move(dir)), m_keep(keepDays) { QDir().mkpath(m_dir); }

QString Logger::standardDir()
{
    const QString state = qEnvironmentVariable("XDG_STATE_HOME", QDir::homePath() + QStringLiteral("/.local/state"));
    return state + QStringLiteral("/brstream");
}

QString Logger::filePath() const { return m_dir + QStringLiteral("/brstream.log"); }

void Logger::rotateIfNeeded(const QDate &today)
{
    if (m_file.isOpen() && m_fileDate == today)
        return;
    if (m_file.isOpen())
        m_file.close();
    const QFileInfo fi(filePath());
    if (fi.exists()) {
        const QDate fileDay = fi.lastModified().date();
        const QDate day = m_fileDate.isValid() ? m_fileDate : fileDay;
        if (day.isValid() && day < today) {
            const QString old = m_dir + QStringLiteral("/brstream.log.") + day.toString(Qt::ISODate);
            QFile::remove(old);
            QFile::rename(filePath(), old);
        }
    }
    // Apaga o que passou de 14 dias.
    for (const QFileInfo &f : QDir(m_dir).entryInfoList({QStringLiteral("brstream.log.*")}, QDir::Files)) {
        const QDate d = QDate::fromString(f.suffix(), Qt::ISODate);
        if (d.isValid() && d.daysTo(today) > m_keep)
            QFile::remove(f.absoluteFilePath());
    }
    m_file.setFileName(filePath());
    m_file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
    m_fileDate = today;
}

void Logger::log(const QString &level, const QString &text)
{
    QMutexLocker lock(&m_mutex);
    const QDateTime now = QDateTime::currentDateTime();
    rotateIfNeeded(m_fakeToday.isValid() ? m_fakeToday : now.date());
    QTextStream out(&m_file);
    out << now.toString(Qt::ISODateWithMs) << ' ' << level << ": " << text << '\n';
    out.flush();
}

} // namespace brs
