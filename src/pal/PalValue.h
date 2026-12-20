// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — PAL: valores do interpretador (seção 11.2). Integer, Float, String,
// Boolean, DateTime (dias desde 30/12/1899, como o TDateTime) e objetos do
// programa (Player1, Cat['x'], ...). Variáveis sem tipo guardam qualquer um.
#pragma once

#include <QDateTime>
#include <QString>

#include <cstdint>
#include <memory>
#include <vector>

namespace brs::pal {

struct SrcPos {
    int line = 1;
    int col = 1;
};

// Erro de script: linha, coluna e mensagem (já traduzida).
struct ScriptError {
    SrcPos pos;
    QString message;
};

enum class Type : uint8_t { Null, Integer, Float, String, Boolean, DateTime, Object };

class Object;

class Value {
public:
    Value() = default;
    static Value integer(int64_t v);
    static Value number(double v);
    static Value string(const QString &v);
    static Value boolean(bool v);
    static Value dateTime(double days);
    static Value dateTime(const QDateTime &t);
    static Value object(std::shared_ptr<Object> o);

    Type type() const { return m_type; }
    bool isNull() const { return m_type == Type::Null; }
    bool isNumeric() const { return m_type == Type::Integer || m_type == Type::Float || m_type == Type::DateTime; }
    bool isString() const { return m_type == Type::String; }

    // Conversões (as do Delphi, com folga). `ok` = falso se não deu.
    int64_t toInt(bool *ok = nullptr) const;
    double toFloat(bool *ok = nullptr) const;
    bool toBool(bool *ok = nullptr) const;
    QString toString() const;
    QDateTime toDateTime() const;
    const std::shared_ptr<Object> &obj() const { return m_obj; }

    static QString typeName(Type t);
    static double daysFromDateTime(const QDateTime &t);
    static QDateTime dateTimeFromDays(double d);

private:
    Type m_type = Type::Null;
    int64_t m_i = 0;
    double m_f = 0.0;
    QString m_s;
    std::shared_ptr<Object> m_obj;
};

class Interpreter;

// Objeto do programa exposto ao script. `args == nullptr` = leitura de
// propriedade (ou método sem parênteses). Devolve falso se o membro não existe.
class Object {
public:
    virtual ~Object() = default;
    virtual QString className() const = 0;
    virtual bool member(Interpreter &in, const QString &key, const std::vector<Value> *args, Value &out) = 0;
    virtual bool assign(Interpreter &, const QString &, const Value &) { return false; }
    virtual bool index(Interpreter &, const Value &, Value &) { return false; }
};

} // namespace brs::pal
