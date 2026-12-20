// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — log em ~/.local/state/brstream/brstream.log, com rotação diária e
// 14 dias guardados (seção 14). Níveis: debug, info, aviso, erro.
#pragma once

#include <QDate>
#include <QFile>
#include <QMutex>
#include <QString>

namespace brs {

class Logger {
public:
    explicit Logger(QString dir, int keepDays = 14);
    void log(const QString &level, const QString &text);
    QString filePath() const;
    static QString standardDir();
    // Testes: data simulada para a rotação.
    void setToday(const QDate &d) { m_fakeToday = d; }

private:
    void rotateIfNeeded(const QDate &today);
    QString m_dir;
    int m_keep;
    QFile m_file;
    QDate m_fileDate;
    QDate m_fakeToday;
    QMutex m_mutex;
};

} // namespace brs
