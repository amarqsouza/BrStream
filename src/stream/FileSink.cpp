// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stream/FileSink.h"

#include <QDir>

namespace brs {

FileSink::FileSink(QString dir, QString pattern, QString extension, int sampleRate, bool splitHourly)
    : m_dir(std::move(dir)), m_pattern(std::move(pattern)), m_ext(std::move(extension)), m_rate(sampleRate),
      m_split(splitHourly), m_clock([] { return QDateTime::currentDateTime(); })
{
}

FileSink::~FileSink() { disconnect(); }

bool FileSink::connect() { return openNew(); }

bool FileSink::openNew()
{
    disconnect();
    if (!QDir().mkpath(m_dir)) {
        m_error = QStringLiteral("cannot create %1").arg(m_dir);
        return false;
    }
    const QDateTime now = m_clock();
    QString name = now.toString(m_pattern);
    QString path = QDir(m_dir).filePath(name + QLatin1Char('.') + m_ext);
    for (int i = 2; QFile::exists(path); ++i)
        path = QDir(m_dir).filePath(QStringLiteral("%1-%2.%3").arg(name).arg(i).arg(m_ext));
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::WriteOnly)) {
        m_error = m_file.errorString();
        return false;
    }
    m_hour = now.time().hour();
    m_dataBytes = 0;
    if (m_ext == QLatin1String("wav"))
        m_file.write(QByteArray(44, '\0')); // cabeçalho preenchido ao fechar
    m_written << path;
    return true;
}

void FileSink::finishWav()
{
    if (m_ext != QLatin1String("wav") || !m_file.isOpen())
        return;
    auto le32 = [](uint32_t v) {
        QByteArray b(4, '\0');
        for (int i = 0; i < 4; ++i)
            b[i] = char(v >> (8 * i));
        return b;
    };
    auto le16 = [](uint16_t v) {
        QByteArray b(2, '\0');
        b[0] = char(v);
        b[1] = char(v >> 8);
        return b;
    };
    QByteArray h;
    h += "RIFF" + le32(uint32_t(36 + m_dataBytes)) + "WAVEfmt " + le32(16) + le16(1) + le16(2) + le32(uint32_t(m_rate))
         + le32(uint32_t(m_rate * 4)) + le16(4) + le16(16) + "data" + le32(uint32_t(m_dataBytes));
    m_file.seek(0);
    m_file.write(h);
}

void FileSink::disconnect()
{
    if (m_file.isOpen()) {
        finishWav();
        m_file.close();
    }
}

bool FileSink::send(const uint8_t *data, size_t size)
{
    if (!m_file.isOpen())
        return false;
    if (m_split && m_clock().time().hour() != m_hour) {
        if (!openNew())
            return false;
    }
    if (m_file.write(reinterpret_cast<const char *>(data), qint64(size)) != qint64(size)) {
        m_error = m_file.errorString();
        disconnect();
        return false;
    }
    m_dataBytes += qint64(size);
    return true;
}

} // namespace brs
