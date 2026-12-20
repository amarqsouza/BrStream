// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — conexão com o banco (SQLite padrão, MariaDB opcional) e migrações.
#pragma once

#include <QSqlDatabase>
#include <QString>

namespace brs {

class Database {
public:
    Database();
    ~Database();
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    bool openSqlite(const QString &path, QString *error = nullptr);
    bool openMariaDb(const QString &host, int port, const QString &name, const QString &user,
                     const QString &password, QString *error = nullptr);
    void close();
    bool isOpen() const;
    bool isMySql() const { return m_mysql; }

    QSqlDatabase db() const;
    int schemaVersion() const;
    static int latestVersion();

    // Aplica as migrações pendentes (chamado ao abrir).
    bool migrate(QString *error = nullptr);

    // Executa um comando simples; devolve false e preenche o erro.
    bool exec(const QString &sql, QString *error = nullptr) const;

private:
    QString m_connection;
    bool m_mysql = false;
};

} // namespace brs
