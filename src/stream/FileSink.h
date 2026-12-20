// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — gravação em arquivo (seção 12.2): pasta, padrão de nome com data e
// hora e divisão por hora opcional. MP3 grava os bytes do encoder; PCM vira WAV.
#pragma once

#include <QDateTime>
#include <QFile>
#include <QString>

#include "stream/StreamSink.h"

namespace brs {

class FileSink final : public StreamSink {
public:
    // pattern: formato do QDateTime, ex. "'brstream-'yyyy-MM-dd_HH-mm-ss"
    // extension: "mp3" ou "wav" (PCM 16 bits estéreo)
    FileSink(QString dir, QString pattern, QString extension, int sampleRate, bool splitHourly);
    ~FileSink() override;

    bool connect() override;
    void disconnect() override;
    bool isConnected() const override { return m_file.isOpen(); }
    bool send(const uint8_t *data, size_t size) override;
    bool setMetadata(const QString &) override { return true; }
    QString describe() const override { return m_dir; }

    QString currentFile() const { return m_file.fileName(); }
    QStringList filesWritten() const { return m_written; }
    // Testes: relógio simulado para a divisão por hora.
    void setClock(std::function<QDateTime()> clock) { m_clock = std::move(clock); }

private:
    bool openNew();
    void finishWav();

    QString m_dir;
    QString m_pattern;
    QString m_ext;
    int m_rate;
    bool m_split;
    QFile m_file;
    int m_hour = -1;
    qint64 m_dataBytes = 0;
    QStringList m_written;
    std::function<QDateTime()> m_clock;
};

} // namespace brs
