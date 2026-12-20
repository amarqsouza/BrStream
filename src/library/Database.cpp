// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "library/Database.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QUuid>

#include <functional>
#include <vector>

namespace brs {

namespace {

// Migrações numeradas (seção 6.1). Cada uma devolve os comandos no dialeto pedido.
using Migration = std::function<QStringList(bool mysql)>;

QStringList migration1(bool my)
{
    const QString pk = my ? QStringLiteral("BIGINT PRIMARY KEY AUTO_INCREMENT")
                          : QStringLiteral("INTEGER PRIMARY KEY AUTOINCREMENT");
    const QString path = my ? QStringLiteral("VARCHAR(760)") : QStringLiteral("TEXT");
    const QString txt = my ? QStringLiteral("VARCHAR(512)") : QStringLiteral("TEXT");
    const QString big = my ? QStringLiteral("BIGINT") : QStringLiteral("INTEGER");
    const QString engine = my ? QStringLiteral(" ENGINE=InnoDB DEFAULT CHARSET=utf8mb4") : QString();
    QStringList s;
    s << QStringLiteral("CREATE TABLE track (id %1, path %2 NOT NULL UNIQUE, title %3, artist %3, album %3, "
                        "year INTEGER, genre %3, duration_ms %4, cue_in_ms %4, intro_ms %4, fade_out_ms %4, "
                        "cue_out_ms %4, loudness_lufs REAL, peak_dbfs REAL, bpm REAL NULL, no_fade INTEGER NOT NULL DEFAULT 0, "
                        "weight REAL NOT NULL DEFAULT 1.0, added_at %4, last_played_at %4 NULL, "
                        "play_count INTEGER NOT NULL DEFAULT 0, file_mtime %4, file_size %4, "
                        "missing INTEGER NOT NULL DEFAULT 0, analyzed INTEGER NOT NULL DEFAULT 0, "
                        "user_cues INTEGER NOT NULL DEFAULT 0, gain_db REAL NOT NULL DEFAULT 0)%5")
             .arg(pk, path, txt, big, engine);
    s << QStringLiteral("CREATE INDEX track_artist ON track(artist%1)").arg(my ? QStringLiteral("(191)") : QString());
    s << QStringLiteral("CREATE INDEX track_title ON track(title%1)").arg(my ? QStringLiteral("(191)") : QString());
    s << QStringLiteral("CREATE TABLE category (id %1, name %2 NOT NULL, parent_id %3 NULL, color %2, "
                        "no_fade INTEGER NOT NULL DEFAULT 0, kind %2 NOT NULL DEFAULT 'music')%4")
             .arg(pk, txt, big, engine);
    s << QStringLiteral("CREATE TABLE track_category (track_id %1 NOT NULL, category_id %1 NOT NULL, "
                        "PRIMARY KEY (track_id, category_id))%2")
             .arg(big, engine);
    s << QStringLiteral("CREATE INDEX track_category_cat ON track_category(category_id)");
    s << QStringLiteral("CREATE TABLE history (id %1, track_id %2 NULL, path %3, title %4, artist %4, album %4, "
                        "started_at %2, ended_at %2 NULL, source %4, player INTEGER, listeners INTEGER NULL)%5")
             .arg(pk, big, path, txt, engine);
    s << QStringLiteral("CREATE INDEX history_started ON history(started_at)");
    s << QStringLiteral("CREATE TABLE queue_item (id %1, player INTEGER NOT NULL, position INTEGER NOT NULL, "
                        "track_id %2 NULL, path %3, added_by %4, added_at %2, data TEXT)%5")
             .arg(pk, big, path, txt, engine);
    s << QStringLiteral("CREATE TABLE player_state (player INTEGER PRIMARY KEY, output %1, loop_mode INTEGER, "
                        "on_queue_end INTEGER, stop_other_on_start INTEGER, stop_other_fade_ms INTEGER, duck_db REAL NULL, "
                        "end_playlist %1, fader REAL, current_data TEXT, current_pos_ms %2)%3")
             .arg(txt, big, engine);
    s << QStringLiteral("CREATE TABLE clockwheel (id %1, name %2 NOT NULL)%3").arg(pk, txt, engine);
    s << QStringLiteral("CREATE TABLE clock_slot (id %1, clockwheel_id %2 NOT NULL, position INTEGER NOT NULL, "
                        "category_id %2 NULL, selection_method %3, rules_json TEXT)%4")
             .arg(pk, big, txt, engine);
    s << QStringLiteral("CREATE TABLE clock_schedule (id %1, weekday INTEGER NOT NULL, hour INTEGER NOT NULL, "
                        "clockwheel_id %2 NOT NULL)%3")
             .arg(pk, big, engine);
    s << QStringLiteral("CREATE TABLE event (id %1, name %2, enabled INTEGER NOT NULL DEFAULT 1, trigger_json TEXT, "
                        "action_json TEXT)%3")
             .arg(pk, txt, engine);
    s << QStringLiteral("CREATE TABLE encoder (id %1, name %2, enabled INTEGER NOT NULL DEFAULT 1, format %2, "
                        "bitrate_kbps INTEGER, samplerate INTEGER, channels INTEGER, target_json TEXT)%3")
             .arg(pk, txt, engine);
    s << QStringLiteral("CREATE TABLE sfx_page (id %1, position INTEGER NOT NULL, name %2, rows_ INTEGER NOT NULL DEFAULT 3, "
                        "cols INTEGER NOT NULL DEFAULT 4)%3")
             .arg(pk, txt, engine);
    s << QStringLiteral("CREATE TABLE sfx_button (id %1, page %2 NOT NULL, slot INTEGER NOT NULL, label %3, icon %3, "
                        "color %3 NULL, path %4, hotkey %3 NULL, duck_music INTEGER NOT NULL DEFAULT 0, "
                        "stop_others INTEGER NOT NULL DEFAULT 0, loop_ INTEGER NOT NULL DEFAULT 0)%5")
             .arg(pk, big, txt, path, engine);
    s << QStringLiteral("CREATE TABLE script (id %1, name %2, path %3, autostart INTEGER NOT NULL DEFAULT 0)%4")
             .arg(pk, txt, path, engine);
    s << QStringLiteral("CREATE TABLE setting (%1 %2 PRIMARY KEY, value TEXT)%3")
             .arg(my ? QStringLiteral("`key`") : QStringLiteral("key"), my ? QStringLiteral("VARCHAR(191)") : QStringLiteral("TEXT"), engine);
    // Categorias iniciais: "Avulsas" recebe os arquivos soltos que vêm de fora da biblioteca (seção 8).
    s << QStringLiteral("INSERT INTO category (name, color, no_fade, kind) VALUES ('Avulsas', '#888888', 0, 'music')");
    return s;
}

const std::vector<Migration> &migrations()
{
    static const std::vector<Migration> list{migration1};
    return list;
}

} // namespace

Database::Database() : m_connection(QStringLiteral("brs-") + QUuid::createUuid().toString(QUuid::WithoutBraces)) {}

Database::~Database() { close(); }

int Database::latestVersion() { return int(migrations().size()); }

bool Database::openSqlite(const QString &path, QString *error)
{
    close();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    db.setDatabaseName(path);
    if (!db.open()) {
        if (error)
            *error = db.lastError().text();
        return false;
    }
    m_mysql = false;
    exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    exec(QStringLiteral("PRAGMA foreign_keys=ON"));
    return migrate(error);
}

bool Database::openMariaDb(const QString &host, int port, const QString &name, const QString &user,
                           const QString &password, QString *error)
{
    close();
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QMYSQL"), m_connection);
    db.setHostName(host);
    db.setPort(port);
    db.setDatabaseName(name);
    db.setUserName(user);
    db.setPassword(password);
    if (!db.open()) {
        if (error)
            *error = db.lastError().text();
        return false;
    }
    m_mysql = true;
    return migrate(error);
}

void Database::close()
{
    if (QSqlDatabase::contains(m_connection)) {
        {
            QSqlDatabase db = QSqlDatabase::database(m_connection, false);
            if (db.isOpen())
                db.close();
        }
        QSqlDatabase::removeDatabase(m_connection);
    }
}

bool Database::isOpen() const { return QSqlDatabase::contains(m_connection) && db().isOpen(); }

QSqlDatabase Database::db() const { return QSqlDatabase::database(m_connection, false); }

bool Database::exec(const QString &sql, QString *error) const
{
    QSqlQuery q(db());
    if (!q.exec(sql)) {
        if (error)
            *error = q.lastError().text() + QStringLiteral(" [") + sql + QLatin1Char(']');
        return false;
    }
    return true;
}

int Database::schemaVersion() const
{
    QSqlQuery q(db());
    if (!q.exec(QStringLiteral("SELECT version FROM schema_version")) || !q.next())
        return 0;
    return q.value(0).toInt();
}

bool Database::migrate(QString *error)
{
    if (!exec(QStringLiteral("CREATE TABLE IF NOT EXISTS schema_version (version INTEGER NOT NULL)"), error))
        return false;
    int version = schemaVersion();
    if (version == 0) {
        QSqlQuery q(db());
        if (!q.exec(QStringLiteral("SELECT COUNT(*) FROM schema_version")) || !q.next() || q.value(0).toInt() == 0)
            exec(QStringLiteral("INSERT INTO schema_version (version) VALUES (0)"));
    }
    const auto &list = migrations();
    while (version < int(list.size())) {
        QSqlDatabase d = db();
        d.transaction();
        for (const QString &sql : list[size_t(version)](m_mysql)) {
            if (!exec(sql, error)) {
                d.rollback();
                return false;
            }
        }
        ++version;
        if (!exec(QStringLiteral("UPDATE schema_version SET version = %1").arg(version), error)) {
            d.rollback();
            return false;
        }
        d.commit();
    }
    return true;
}

} // namespace brs
