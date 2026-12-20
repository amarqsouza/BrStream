// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automation/EventScheduler.h"

#include <QJsonDocument>
#include <QSqlQuery>

#include "library/Library.h"

namespace brs {

namespace {
const char *repeatName(ScheduledEvent::Repeat r)
{
    switch (r) {
    case ScheduledEvent::Repeat::Daily: return "daily";
    case ScheduledEvent::Repeat::Weekdays: return "weekdays";
    case ScheduledEvent::Repeat::Once: return "once";
    case ScheduledEvent::Repeat::EveryMinutes: return "every";
    }
    return "daily";
}
const char *actionName(ScheduledEvent::Action a)
{
    switch (a) {
    case ScheduledEvent::Action::LoadPlaylist: return "load_playlist";
    case ScheduledEvent::Action::StartAutoDj: return "autodj_on";
    case ScheduledEvent::Action::StopAutoDj: return "autodj_off";
    case ScheduledEvent::Action::InsertTrack: return "insert_track";
    case ScheduledEvent::Action::PlayNow: return "play_now";
    case ScheduledEvent::Action::Custom: return "custom";
    case ScheduledEvent::Action::InsertCategory: return "insert_category";
    case ScheduledEvent::Action::SetClockwheel: return "set_clockwheel";
    case ScheduledEvent::Action::StartEncoder: return "encoder_start";
    case ScheduledEvent::Action::StopEncoder: return "encoder_stop";
    case ScheduledEvent::Action::StartRecording: return "recording_start";
    case ScheduledEvent::Action::StopRecording: return "recording_stop";
    case ScheduledEvent::Action::RunScript: return "run_script";
    }
    return "load_playlist";
}
} // namespace

QJsonObject ScheduledEvent::triggerJson() const
{
    QJsonObject o{{"repeat", repeatName(repeat)}, {"run_if_missed", runIfMissed}};
    if (time.isValid())
        o[QStringLiteral("time")] = time.toString(QStringLiteral("HH:mm:ss"));
    if (repeat == Repeat::Weekdays)
        o[QStringLiteral("weekdays")] = weekdays;
    if (repeat == Repeat::Once)
        o[QStringLiteral("date")] = date.toString(Qt::ISODate);
    if (repeat == Repeat::EveryMinutes)
        o[QStringLiteral("minutes")] = everyMinutes;
    return o;
}

QJsonObject ScheduledEvent::actionJson() const
{
    return QJsonObject{{"action", actionName(action)}, {"player", player},       {"path", path},
                       {"replace", replace},          {"play", playNow},         {"interrupt", interrupt},
                       {"ref", double(refId)},        {"minutes", minutes}};
}

ScheduledEvent ScheduledEvent::fromJson(int64_t id, const QString &name, bool enabled, const QJsonObject &t,
                                        const QJsonObject &a)
{
    ScheduledEvent e;
    e.id = id;
    e.name = name;
    e.enabled = enabled;
    const QString r = t.value(QStringLiteral("repeat")).toString();
    e.repeat = r == QLatin1String("weekdays") ? Repeat::Weekdays
               : r == QLatin1String("once")   ? Repeat::Once
               : r == QLatin1String("every")  ? Repeat::EveryMinutes
                                              : Repeat::Daily;
    e.time = QTime::fromString(t.value(QStringLiteral("time")).toString(), QStringLiteral("HH:mm:ss"));
    e.weekdays = t.value(QStringLiteral("weekdays")).toInt(0x7F);
    e.date = QDate::fromString(t.value(QStringLiteral("date")).toString(), Qt::ISODate);
    e.everyMinutes = t.value(QStringLiteral("minutes")).toInt();
    e.runIfMissed = t.value(QStringLiteral("run_if_missed")).toBool();
    const QString act = a.value(QStringLiteral("action")).toString();
    for (Action x : allActions())
        if (act == QLatin1String(actionName(x)))
            e.action = x;
    e.player = a.value(QStringLiteral("player")).toInt();
    e.path = a.value(QStringLiteral("path")).toString();
    e.replace = a.value(QStringLiteral("replace")).toBool();
    e.playNow = a.value(QStringLiteral("play")).toBool();
    e.interrupt = a.value(QStringLiteral("interrupt")).toBool();
    e.refId = int64_t(a.value(QStringLiteral("ref")).toDouble(-1));
    e.minutes = a.value(QStringLiteral("minutes")).toInt(60);
    return e;
}

QList<ScheduledEvent::Action> ScheduledEvent::allActions()
{
    return {Action::LoadPlaylist,  Action::InsertTrack,  Action::InsertCategory, Action::PlayNow,
            Action::SetClockwheel, Action::StartAutoDj,  Action::StopAutoDj,     Action::StartEncoder,
            Action::StopEncoder,   Action::StartRecording, Action::StopRecording, Action::RunScript,
            Action::Custom};
}

QDateTime ScheduledEvent::nextAfter(const QDateTime &after) const
{
    switch (repeat) {
    case Repeat::Once: {
        const QDateTime t(date, time);
        return t > after ? t : QDateTime();
    }
    case Repeat::EveryMinutes: {
        if (everyMinutes <= 0)
            return {};
        // Alinhado à meia-noite: a cada N minutos a partir das 00:00.
        const QDateTime midnight(after.date(), QTime(0, 0));
        const qint64 step = qint64(everyMinutes) * 60000;
        const qint64 since = midnight.msecsTo(after);
        return midnight.addMSecs((since / step + 1) * step);
    }
    case Repeat::Daily:
    case Repeat::Weekdays:
        for (int d = 0; d <= 7; ++d) {
            const QDate day = after.date().addDays(d);
            if (repeat == Repeat::Weekdays && !(weekdays & (1 << (day.dayOfWeek() - 1))))
                continue;
            const QDateTime t(day, time);
            if (t > after)
                return t;
        }
        return {};
    }
    return {};
}

EventScheduler::EventScheduler(Library &lib, QObject *parent) : QObject(parent), m_lib(lib)
{
    m_timer.setInterval(200); // ±1 s de precisão com folga
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, [this] { check(clock()); });
}

std::vector<ScheduledEvent> EventScheduler::events() const
{
    std::vector<ScheduledEvent> out;
    QSqlQuery q(m_lib.database().db());
    if (q.exec(QStringLiteral("SELECT id, name, enabled, trigger_json, action_json FROM event ORDER BY id")))
        while (q.next())
            out.push_back(ScheduledEvent::fromJson(q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toBool(),
                                                   QJsonDocument::fromJson(q.value(3).toString().toUtf8()).object(),
                                                   QJsonDocument::fromJson(q.value(4).toString().toUtf8()).object()));
    return out;
}

int64_t EventScheduler::save(ScheduledEvent &e)
{
    QSqlQuery q(m_lib.database().db());
    const QString t = QString::fromUtf8(QJsonDocument(e.triggerJson()).toJson(QJsonDocument::Compact));
    const QString a = QString::fromUtf8(QJsonDocument(e.actionJson()).toJson(QJsonDocument::Compact));
    if (e.id < 0) {
        q.prepare(QStringLiteral("INSERT INTO event (name, enabled, trigger_json, action_json) VALUES (?,?,?,?)"));
        q.addBindValue(e.name);
        q.addBindValue(e.enabled);
        q.addBindValue(t);
        q.addBindValue(a);
        if (!q.exec())
            return -1;
        e.id = q.lastInsertId().toLongLong();
    } else {
        q.prepare(QStringLiteral("UPDATE event SET name=?, enabled=?, trigger_json=?, action_json=? WHERE id=?"));
        q.addBindValue(e.name);
        q.addBindValue(e.enabled);
        q.addBindValue(t);
        q.addBindValue(a);
        q.addBindValue(qlonglong(e.id));
        q.exec();
    }
    Q_EMIT eventsChanged();
    return e.id;
}

bool EventScheduler::remove(int64_t id)
{
    QSqlQuery q(m_lib.database().db());
    q.prepare(QStringLiteral("DELETE FROM event WHERE id=?"));
    q.addBindValue(qlonglong(id));
    const bool ok = q.exec();
    Q_EMIT eventsChanged();
    return ok;
}

void EventScheduler::start(const QDateTime &lastRun)
{
    const QDateTime now = clock();
    // "Executar se perdido": o que devia ter rodado com o programa fechado.
    if (lastRun.isValid() && lastRun < now) {
        for (const auto &e : events()) {
            if (!e.enabled || !e.runIfMissed)
                continue;
            const QDateTime t = e.nextAfter(lastRun);
            if (t.isValid() && t <= now) {
                if (onFire)
                    onFire(e);
                Q_EMIT fired(e.name);
            }
        }
    }
    m_lastCheck = now;
    m_timer.start();
}

void EventScheduler::stop() { m_timer.stop(); }

void EventScheduler::check(const QDateTime &now)
{
    if (!m_lastCheck.isValid()) {
        m_lastCheck = now;
        return;
    }
    if (now <= m_lastCheck)
        return;
    // Dispara o que caiu entre a última verificação e agora.
    for (const auto &e : events()) {
        if (!e.enabled)
            continue;
        const QDateTime t = e.nextAfter(m_lastCheck);
        if (t.isValid() && t <= now) {
            if (onFire)
                onFire(e);
            Q_EMIT fired(e.name);
        }
    }
    m_lastCheck = now;
}

} // namespace brs
