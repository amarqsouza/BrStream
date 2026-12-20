// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pal/PalValue.h"

#include <QLocale>

#include <cmath>

namespace brs::pal {

namespace {
const QDateTime &epoch()
{
    static const QDateTime e(QDate(1899, 12, 30), QTime(0, 0));
    return e;
}
} // namespace

Value Value::integer(int64_t v)
{
    Value r;
    r.m_type = Type::Integer;
    r.m_i = v;
    return r;
}
Value Value::number(double v)
{
    Value r;
    r.m_type = Type::Float;
    r.m_f = v;
    return r;
}
Value Value::string(const QString &v)
{
    Value r;
    r.m_type = Type::String;
    r.m_s = v;
    return r;
}
Value Value::boolean(bool v)
{
    Value r;
    r.m_type = Type::Boolean;
    r.m_i = v ? 1 : 0;
    return r;
}
Value Value::dateTime(double days)
{
    Value r;
    r.m_type = Type::DateTime;
    r.m_f = days;
    return r;
}
Value Value::dateTime(const QDateTime &t) { return dateTime(daysFromDateTime(t)); }
Value Value::object(std::shared_ptr<Object> o)
{
    Value r;
    r.m_type = o ? Type::Object : Type::Null;
    r.m_obj = std::move(o);
    return r;
}

double Value::daysFromDateTime(const QDateTime &t)
{
    // Hora local, como o Now do Delphi.
    const QDateTime local = t.toLocalTime();
    const qint64 ms = QDateTime(epoch().date(), QTime(0, 0)).msecsTo(QDateTime(local.date(), local.time()));
    return double(ms) / 86400000.0;
}

QDateTime Value::dateTimeFromDays(double d)
{
    return QDateTime(epoch().date(), QTime(0, 0)).addMSecs(qint64(std::llround(d * 86400000.0)));
}

int64_t Value::toInt(bool *ok) const
{
    if (ok)
        *ok = true;
    switch (m_type) {
    case Type::Integer:
    case Type::Boolean: return m_i;
    case Type::Float:
    case Type::DateTime: return int64_t(std::trunc(m_f));
    case Type::String: {
        bool good = false;
        const qint64 v = m_s.trimmed().toLongLong(&good);
        if (ok)
            *ok = good;
        return good ? v : 0;
    }
    case Type::Null: return 0;
    case Type::Object: break;
    }
    if (ok)
        *ok = false;
    return 0;
}

double Value::toFloat(bool *ok) const
{
    if (ok)
        *ok = true;
    switch (m_type) {
    case Type::Integer:
    case Type::Boolean: return double(m_i);
    case Type::Float:
    case Type::DateTime: return m_f;
    case Type::String: {
        bool good = false;
        QString s = m_s.trimmed();
        double v = s.toDouble(&good);
        if (!good)
            v = s.replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&good);
        if (ok)
            *ok = good;
        return good ? v : 0.0;
    }
    case Type::Null: return 0.0;
    case Type::Object: break;
    }
    if (ok)
        *ok = false;
    return 0.0;
}

bool Value::toBool(bool *ok) const
{
    if (ok)
        *ok = true;
    switch (m_type) {
    case Type::Boolean:
    case Type::Integer: return m_i != 0;
    case Type::Float:
    case Type::DateTime: return m_f != 0.0;
    case Type::String: {
        const QString s = m_s.trimmed().toLower();
        if (s == QLatin1String("true"))
            return true;
        if (s == QLatin1String("false") || s.isEmpty())
            return false;
        if (ok)
            *ok = false;
        return false;
    }
    case Type::Null: return false;
    case Type::Object: return true;
    }
    return false;
}

QString Value::toString() const
{
    switch (m_type) {
    case Type::Null: return {};
    case Type::Integer: return QString::number(m_i);
    case Type::Float: {
        // Como o FloatToStr: sem zeros sobrando.
        QString s = QString::number(m_f, 'g', 15);
        return s;
    }
    case Type::String: return m_s;
    case Type::Boolean: return m_i ? QStringLiteral("True") : QStringLiteral("False");
    case Type::DateTime: {
        const QDateTime t = dateTimeFromDays(m_f);
        if (m_f >= 0 && m_f < 1.0)
            return t.time().toString(QStringLiteral("HH:mm:ss"));
        if (std::floor(m_f) == m_f)
            return t.date().toString(QStringLiteral("dd/MM/yyyy"));
        return t.toString(QStringLiteral("dd/MM/yyyy HH:mm:ss"));
    }
    case Type::Object: return m_obj ? QStringLiteral("[%1]").arg(m_obj->className()) : QString();
    }
    return {};
}

QDateTime Value::toDateTime() const { return dateTimeFromDays(toFloat()); }

QString Value::typeName(Type t)
{
    switch (t) {
    case Type::Null: return QStringLiteral("Null");
    case Type::Integer: return QStringLiteral("Integer");
    case Type::Float: return QStringLiteral("Float");
    case Type::String: return QStringLiteral("String");
    case Type::Boolean: return QStringLiteral("Boolean");
    case Type::DateTime: return QStringLiteral("DateTime");
    case Type::Object: return QStringLiteral("Object");
    }
    return {};
}

} // namespace brs::pal
