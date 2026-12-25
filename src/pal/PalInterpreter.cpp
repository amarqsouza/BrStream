// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pal/PalInterpreter.h"

#include <QCoreApplication>

#include <cmath>
#include <deque>

namespace brs::pal {

namespace {

QString delphiToQtFormat(const QString &f)
{
    // FormatDateTime: os códigos do Delphi mais usados (nn = minutos, mm depois de hh também).
    QString out;
    bool afterHour = false;
    for (int i = 0; i < f.size();) {
        auto starts = [&](const char *s) { return f.mid(i, int(qstrlen(s))).compare(QLatin1String(s), Qt::CaseInsensitive) == 0; };
        if (f[i] == QLatin1Char('"') || f[i] == QLatin1Char('\'')) {
            const QChar q = f[i];
            const int end = int(f.indexOf(q, i + 1));
            out += QLatin1Char('\'') + f.mid(i + 1, (end < 0 ? f.size() : end) - i - 1) + QLatin1Char('\'');
            i = end < 0 ? int(f.size()) : end + 1;
        } else if (starts("yyyy")) {
            out += QStringLiteral("yyyy"), i += 4;
        } else if (starts("yy")) {
            out += QStringLiteral("yy"), i += 2;
        } else if (starts("hh")) {
            out += QStringLiteral("HH"), i += 2, afterHour = true;
        } else if (starts("h")) {
            out += QStringLiteral("H"), i += 1, afterHour = true;
        } else if (starts("nn")) {
            out += QStringLiteral("mm"), i += 2;
        } else if (starts("n")) {
            out += QStringLiteral("m"), i += 1;
        } else if (starts("mmmm")) {
            out += QStringLiteral("MMMM"), i += 4;
        } else if (starts("mmm")) {
            out += QStringLiteral("MMM"), i += 3;
        } else if (starts("mm")) {
            out += afterHour ? QStringLiteral("mm") : QStringLiteral("MM"), i += 2, afterHour = false;
        } else if (starts("m")) {
            out += afterHour ? QStringLiteral("m") : QStringLiteral("M"), i += 1, afterHour = false;
        } else if (starts("ss")) {
            out += QStringLiteral("ss"), i += 2;
        } else if (starts("s")) {
            out += QStringLiteral("s"), i += 1;
        } else if (starts("zzz")) {
            out += QStringLiteral("zzz"), i += 3;
        } else if (starts("dddd")) {
            out += QStringLiteral("dddd"), i += 4;
        } else if (starts("ddd")) {
            out += QStringLiteral("ddd"), i += 3;
        } else if (starts("dd")) {
            out += QStringLiteral("dd"), i += 2;
        } else if (starts("d")) {
            out += QStringLiteral("d"), i += 1;
        } else if (f[i].isLetter()) {
            out += QLatin1Char('\'') + f[i] + QLatin1Char('\''), ++i;
        } else {
            out += f[i], ++i;
        }
    }
    return out;
}
} // namespace

Interpreter::Interpreter(const Program &prog, Hooks &hooks) : m_prog(prog), m_hooks(hooks) {}

void Interpreter::error(const QString &message) const { error(m_pos, message); }

void Interpreter::error(SrcPos pos, const QString &message) const { throw ScriptError{pos, message}; }

void Interpreter::needArgs(const std::vector<Value> *args, size_t min, size_t max, const QString &name) const
{
    const size_t n = args ? args->size() : 0;
    if (n < min || n > max)
        error(min == max ? QCoreApplication::translate("brs::pal", "'%1' takes %2 argument(s), got %3").arg(name).arg(min).arg(n)
                         : QCoreApplication::translate("brs::pal", "'%1' takes %2 to %3 arguments, got %4").arg(name).arg(min).arg(max).arg(n));
}

// O limite de chamadas (kMaxDepth) não basta sozinho: cada chamada gasta mais ou
// menos pilha conforme os blocos e as expressões aninhados dentro dela.
void Interpreter::checkStack(SrcPos at) const
{
    if (m_hooks.stackLow())
        error(at, QCoreApplication::translate("brs::pal", "too many nested calls (endless recursion?)"));
}

void Interpreter::tick(SrcPos p)
{
    m_pos = p;
    ++m_steps;
    m_hooks.step(*this);
}

Value Interpreter::defaultValue(VarType t)
{
    switch (t) {
    case VarType::Integer: return Value::integer(0);
    case VarType::Float: return Value::number(0.0);
    case VarType::String: return Value::string(QString());
    case VarType::Boolean: return Value::boolean(false);
    case VarType::DateTime: return Value::dateTime(0.0);
    case VarType::Variant: break;
    }
    return {};
}

Value Interpreter::coerce(const Value &v, VarType t, SrcPos pos) const
{
    auto mismatch = [&](const char *to) {
        error(pos, QCoreApplication::translate("brs::pal", "type mismatch: cannot assign %1 to %2").arg(Value::typeName(v.type()), QLatin1String(to)));
    };
    switch (t) {
    case VarType::Variant: return v;
    case VarType::Integer:
        if (v.isNumeric() || v.type() == Type::Boolean || v.isNull())
            return Value::integer(v.toInt());
        mismatch("Integer");
        return v;
    case VarType::Float:
        if (v.isNumeric() || v.isNull())
            return Value::number(v.toFloat());
        mismatch("Float");
        return v;
    case VarType::String:
        if (v.type() == Type::Object)
            mismatch("String");
        return Value::string(v.toString());
    case VarType::Boolean:
        if (v.type() == Type::Boolean || v.isNull())
            return Value::boolean(v.toBool());
        mismatch("Boolean");
        return v;
    case VarType::DateTime:
        if (v.isNumeric() || v.isNull())
            return Value::dateTime(v.toFloat());
        if (v.isString()) {
            QDateTime dt = QDateTime::fromString(v.toString(), QStringLiteral("dd/MM/yyyy HH:mm:ss"));
            if (!dt.isValid()) {
                const QTime tm = QTime::fromString(v.toString(), QStringLiteral("HH:mm:ss"));
                if (tm.isValid())
                    return Value::dateTime(tm.msecsSinceStartOfDay() / 86400000.0);
            }
            if (dt.isValid())
                return Value::dateTime(dt);
        }
        mismatch("DateTime");
        return v;
    }
    return v;
}

void Interpreter::declare(Frame &f, const std::vector<VarDecl> &vars, const std::vector<ConstDecl> &consts)
{
    for (const ConstDecl &c : consts) {
        m_pos = c.pos;
        f.consts.insert(c.key, eval(*c.value));
    }
    for (const VarDecl &d : vars) {
        Slot s;
        s.type = d.type;
        s.v = d.init ? coerce(eval(*d.init), d.type, d.pos) : defaultValue(d.type);
        f.vars.insert(d.key, s);
    }
}

void Interpreter::run()
{
    m_globals = Frame{};
    m_stack.clear();
    declare(m_globals, m_prog.globals, m_prog.consts);
    execList(m_prog.main);
}

Interpreter::Slot *Interpreter::findVar(const QString &key)
{
    if (!m_stack.empty()) {
        Frame &f = m_stack.back();
        auto it = f.vars.find(key);
        if (it != f.vars.end())
            return it->ref ? it->ref : &*it;
        if (f.routine && f.routine->isFunction && key == f.routine->key)
            return &f.vars[QStringLiteral("result")];
    }
    auto it = m_globals.vars.find(key);
    return it != m_globals.vars.end() ? &*it : nullptr;
}

Interpreter::Flow Interpreter::execList(const StmtList &l)
{
    for (const auto &s : l) {
        const Flow f = exec(*s);
        if (f != Flow::Normal)
            return f;
    }
    return Flow::Normal;
}

Interpreter::Flow Interpreter::exec(const Stmt &s)
{
    checkStack(s.pos);
    tick(s.pos);
    switch (s.kind) {
    case Stmt::Kind::Empty: return Flow::Normal;
    case Stmt::Kind::Block: return execList(s.body);
    case Stmt::Kind::Assign: assign(*s.target, eval(*s.expr)); return Flow::Normal;
    case Stmt::Kind::Call: {
        const Expr &e = *s.expr;
        if (e.kind == Expr::Kind::Name) {
            const std::vector<Value> none;
            evalName(e, &none, nullptr);
        } else if (e.kind == Expr::Kind::Member) {
            const Value o = eval(*e.a);
            if (o.type() != Type::Object)
                error(e.pos, QCoreApplication::translate("brs::pal", "'%1' is not an object").arg(e.a->name));
            const std::vector<Value> none;
            Value out;
            if (!o.obj()->member(*this, e.key, &none, out))
                error(e.pos, QCoreApplication::translate("brs::pal", "%1 has no member '%2'").arg(o.obj()->className(), e.name));
        } else {
            eval(e);
        }
        return Flow::Normal;
    }
    case Stmt::Kind::If:
        if (eval(*s.expr).toBool())
            return exec(*s.thenS);
        return s.elseS ? exec(*s.elseS) : Flow::Normal;
    case Stmt::Kind::While:
        while (eval(*s.expr).toBool()) {
            const Flow f = exec(*s.thenS);
            if (f == Flow::Break)
                break;
            if (f == Flow::Exit)
                return f;
            tick(s.pos);
        }
        return Flow::Normal;
    case Stmt::Kind::Repeat:
        for (;;) {
            const Flow f = execList(s.body);
            if (f == Flow::Break)
                break;
            if (f == Flow::Exit)
                return f;
            if (eval(*s.expr).toBool())
                break;
            tick(s.pos);
        }
        return Flow::Normal;
    case Stmt::Kind::For: {
        Slot *v = findVar(s.varKey);
        if (!v)
            error(s.pos, QCoreApplication::translate("brs::pal", "unknown variable '%1'").arg(s.var));
        const int64_t from = eval(*s.from).toInt(), to = eval(*s.to).toInt();
        for (int64_t i = from; s.down ? i >= to : i <= to; s.down ? --i : ++i) {
            v = findVar(s.varKey);
            v->v = coerce(Value::integer(i), v->type, s.pos);
            const Flow f = exec(*s.thenS);
            if (f == Flow::Break)
                break;
            if (f == Flow::Exit)
                return f;
        }
        return Flow::Normal;
    }
    case Stmt::Kind::Case: {
        const Value sel = eval(*s.expr);
        for (const CaseArm &arm : s.arms)
            for (const auto &[a, b] : arm.labels) {
                bool hit;
                if (b) {
                    const double x = sel.toFloat();
                    hit = x >= eval(*a).toFloat() && x <= eval(*b).toFloat();
                } else {
                    const Value l = eval(*a);
                    hit = (sel.isString() || l.isString()) ? sel.toString() == l.toString() : sel.toFloat() == l.toFloat();
                }
                if (hit)
                    return exec(*arm.body);
            }
        return s.elseS ? exec(*s.elseS) : Flow::Normal;
    }
    case Stmt::Kind::Exit:
        if (s.expr) {
            if (m_stack.empty() || !m_stack.back().routine || !m_stack.back().routine->isFunction)
                error(s.pos, QCoreApplication::translate("brs::pal", "Exit with a value only inside a function"));
            Slot &r = m_stack.back().vars[QStringLiteral("result")];
            r.v = coerce(eval(*s.expr), r.type, s.pos);
        }
        return Flow::Exit;
    case Stmt::Kind::Break: return Flow::Break;
    case Stmt::Kind::Continue: return Flow::Continue;
    }
    return Flow::Normal;
}

void Interpreter::assign(const Expr &target, const Value &v)
{
    switch (target.kind) {
    case Expr::Kind::Name: {
        Slot *s = findVar(target.key);
        if (!s) {
            const bool isConst = (!m_stack.empty() && m_stack.back().consts.contains(target.key)) || m_globals.consts.contains(target.key);
            error(target.pos, isConst ? QCoreApplication::translate("brs::pal", "'%1' is a constant").arg(target.name) : QCoreApplication::translate("brs::pal", "unknown variable '%1'").arg(target.name));
        }
        s->v = coerce(v, s->type, target.pos);
        return;
    }
    case Expr::Kind::Member: {
        const Value o = eval(*target.a);
        if (o.type() != Type::Object)
            error(target.pos, QCoreApplication::translate("brs::pal", "'%1' is not an object").arg(target.a->name));
        if (!o.obj()->assign(*this, target.key, v))
            error(target.pos, QCoreApplication::translate("brs::pal", "cannot assign %1.%2").arg(o.obj()->className(), target.name));
        return;
    }
    case Expr::Kind::Index: {
        // s[i] := 'x' numa variável String.
        if (target.a->kind == Expr::Kind::Name) {
            Slot *s = findVar(target.a->key);
            if (s && s->v.isString()) {
                QString str = s->v.toString();
                const int64_t i = eval(*target.args[0]).toInt();
                if (i < 1 || i > str.size())
                    error(target.pos, QCoreApplication::translate("brs::pal", "index %1 out of range").arg(i));
                const QString c = v.toString();
                str[qsizetype(i - 1)] = c.isEmpty() ? QChar(' ') : c[0];
                s->v = Value::string(str);
                return;
            }
        }
        error(target.pos, QCoreApplication::translate("brs::pal", "cannot assign to this expression"));
    }
    default: error(target.pos, QCoreApplication::translate("brs::pal", "cannot assign to this expression"));
    }
}

std::vector<Value> Interpreter::evalArgs(const Expr &call)
{
    std::vector<Value> args;
    args.reserve(call.args.size());
    for (const auto &a : call.args)
        args.push_back(eval(*a));
    return args;
}

Value Interpreter::eval(const Expr &e)
{
    checkStack(e.pos);
    switch (e.kind) {
    case Expr::Kind::Literal: return e.literal;
    case Expr::Kind::Name: return evalName(e, nullptr, nullptr);
    case Expr::Kind::Unary: {
        const Value a = eval(*e.a);
        switch (e.op) {
        case Op::Not:
            if (a.type() == Type::Integer)
                return Value::integer(~a.toInt());
            if (a.type() != Type::Boolean && !a.isNull())
                error(e.pos, QCoreApplication::translate("brs::pal", "'not' needs a Boolean"));
            return Value::boolean(!a.toBool());
        case Op::Neg:
            if (a.type() == Type::Integer)
                return Value::integer(-a.toInt());
            if (!a.isNumeric())
                error(e.pos, QCoreApplication::translate("brs::pal", "'-' needs a number"));
            return a.type() == Type::DateTime ? Value::dateTime(-a.toFloat()) : Value::number(-a.toFloat());
        default: return a;
        }
    }
    case Expr::Kind::Binary: return binary(e);
    case Expr::Kind::SetLiteral: error(e.pos, QCoreApplication::translate("brs::pal", "a set can only be used with 'in'"));
    case Expr::Kind::Member: {
        const Value o = eval(*e.a);
        if (o.type() != Type::Object)
            error(e.pos, QCoreApplication::translate("brs::pal", "'%1' is not an object").arg(e.a->name.isEmpty() ? QStringLiteral("?") : e.a->name));
        Value out;
        if (!o.obj()->member(*this, e.key, nullptr, out))
            error(e.pos, QCoreApplication::translate("brs::pal", "%1 has no member '%2'").arg(o.obj()->className(), e.name));
        return out;
    }
    case Expr::Kind::Index: {
        const Value o = eval(*e.a);
        const Value idx = eval(*e.args[0]);
        if (o.type() == Type::Object) {
            Value out;
            if (!o.obj()->index(*this, idx, out))
                error(e.pos, QCoreApplication::translate("brs::pal", "%1 cannot be indexed").arg(o.obj()->className()));
            return out;
        }
        if (o.isString()) {
            const QString s = o.toString();
            const int64_t i = idx.toInt();
            if (i < 1 || i > s.size())
                error(e.pos, QCoreApplication::translate("brs::pal", "index %1 out of range").arg(i));
            return Value::string(QString(s[qsizetype(i - 1)]));
        }
        error(e.pos, QCoreApplication::translate("brs::pal", "this value cannot be indexed"));
    }
    case Expr::Kind::Call: {
        const Expr &callee = *e.a;
        m_pos = callee.pos; // erros de argumento apontam o nome chamado
        if (callee.kind == Expr::Kind::Name)
            return evalName(callee, nullptr, &e);
        if (callee.kind == Expr::Kind::Member) {
            const Value o = eval(*callee.a);
            if (o.type() != Type::Object)
                error(callee.pos, QCoreApplication::translate("brs::pal", "'%1' is not an object").arg(callee.a->name));
            const std::vector<Value> args = evalArgs(e);
            Value out;
            if (!o.obj()->member(*this, callee.key, &args, out))
                error(callee.pos, QCoreApplication::translate("brs::pal", "%1 has no member '%2'").arg(o.obj()->className(), callee.name));
            return out;
        }
        error(e.pos, QCoreApplication::translate("brs::pal", "this cannot be called"));
    }
    }
    return {};
}

// Nome solto (call == nullptr; args pode ser "chamada sem parênteses" num comando)
// ou chamado com parênteses (call != nullptr).
Value Interpreter::evalName(const Expr &e, const std::vector<Value> *args, const Expr *call)
{
    const QString &key = e.key;
    if (!call) {
        if (Slot *s = findVar(key))
            return s->v;
        if (!m_stack.empty()) {
            auto c = m_stack.back().consts.find(key);
            if (c != m_stack.back().consts.end())
                return *c;
        }
        auto c = m_globals.consts.find(key);
        if (c != m_globals.consts.end())
            return *c;
    }
    auto r = m_prog.routines.find(key);
    if (r != m_prog.routines.end()) {
        std::vector<Value> argv;
        if (call) {
            // Parâmetros var recebem a própria variável.
            for (size_t i = 0; i < call->args.size(); ++i) {
                const bool byRef = i < r->second->params.size() && r->second->params[i].byRef;
                argv.push_back(byRef ? Value() : eval(*call->args[i]));
            }
        }
        return callRoutine(*r->second, call, std::move(argv));
    }
    Value out;
    std::vector<Value> argv;
    if (call)
        argv = evalArgs(*call);
    const std::vector<Value> *a = call ? &argv : args;
    if (builtin(key, a, call, out))
        return out;
    if (m_hooks.global(*this, key, a, out))
        return out;
    error(e.pos, QCoreApplication::translate("brs::pal", "unknown name '%1'").arg(e.name));
}

Value Interpreter::callRoutine(const Routine &r, const Expr *call, std::vector<Value> args)
{
    const SrcPos at = m_pos;
    if (args.size() != r.params.size())
        error(at, QCoreApplication::translate("brs::pal", "'%1' takes %2 argument(s), got %3").arg(r.name).arg(r.params.size()).arg(args.size()));
    if (m_stack.size() >= size_t(kMaxDepth))
        error(at, QCoreApplication::translate("brs::pal", "too many nested calls (endless recursion?)"));
    Frame f;
    f.routine = &r;
    for (size_t i = 0; i < r.params.size(); ++i) {
        const Param &p = r.params[i];
        Slot s;
        s.type = p.type;
        if (p.byRef) {
            const Expr &arg = *call->args[i];
            Slot *target = arg.kind == Expr::Kind::Name ? findVar(arg.key) : nullptr;
            if (!target)
                error(arg.pos, QCoreApplication::translate("brs::pal", "argument %1 of '%2' must be a variable").arg(i + 1).arg(r.name));
            s.ref = target;
        } else {
            s.v = coerce(args[i], p.type, at);
        }
        f.vars.insert(p.key, s);
    }
    if (r.isFunction) {
        Slot res;
        res.type = r.result;
        res.v = defaultValue(r.result);
        f.vars.insert(QStringLiteral("result"), res);
    }
    m_stack.push_back(std::move(f));
    struct Pop {
        std::vector<Frame> &st;
        ~Pop() { st.pop_back(); }
    } pop{m_stack};
    declare(m_stack.back(), r.locals, r.consts);
    tick(r.pos);
    exec(*r.body);
    if (r.isFunction)
        return m_stack.back().vars.value(QStringLiteral("result")).v;
    return {};
}

Value Interpreter::binary(const Expr &e)
{
    const Value a = eval(*e.a);
    // and/or com Boolean: curto-circuito, como o Delphi.
    if (e.op == Op::And && a.type() == Type::Boolean && !a.toBool())
        return Value::boolean(false);
    if (e.op == Op::Or && a.type() == Type::Boolean && a.toBool())
        return Value::boolean(true);
    if (e.op == Op::In) {
        if (e.b->kind != Expr::Kind::SetLiteral)
            error(e.pos, QCoreApplication::translate("brs::pal", "'in' needs a set like [1, 2, 3]"));
        for (const auto &item : e.b->args) {
            const Value v = eval(*item);
            if ((a.isString() || v.isString()) ? a.toString() == v.toString() : a.toFloat() == v.toFloat())
                return Value::boolean(true);
        }
        return Value::boolean(false);
    }
    const Value b = eval(*e.b);
    const bool bothInt = a.type() == Type::Integer && b.type() == Type::Integer;
    auto needNum = [&] {
        if (!(a.isNumeric() || a.isNull()) || !(b.isNumeric() || b.isNull()))
            error(e.pos, QCoreApplication::translate("brs::pal", "operation needs numbers (got %1 and %2)").arg(Value::typeName(a.type()), Value::typeName(b.type())));
    };
    switch (e.op) {
    case Op::Add:
        if (a.isString() || b.isString())
            return Value::string(a.toString() + b.toString());
        needNum();
        if (bothInt)
            return Value::integer(a.toInt() + b.toInt());
        if (a.type() == Type::DateTime || b.type() == Type::DateTime)
            return Value::dateTime(a.toFloat() + b.toFloat());
        return Value::number(a.toFloat() + b.toFloat());
    case Op::Sub:
        needNum();
        if (bothInt)
            return Value::integer(a.toInt() - b.toInt());
        if (a.type() == Type::DateTime && b.type() != Type::DateTime)
            return Value::dateTime(a.toFloat() - b.toFloat());
        return Value::number(a.toFloat() - b.toFloat());
    case Op::Mul:
        needNum();
        return bothInt ? Value::integer(a.toInt() * b.toInt()) : Value::number(a.toFloat() * b.toFloat());
    case Op::FDiv:
        needNum();
        if (b.toFloat() == 0.0)
            error(e.pos, QCoreApplication::translate("brs::pal", "division by zero"));
        return Value::number(a.toFloat() / b.toFloat());
    case Op::IDiv:
    case Op::Mod: {
        needNum();
        const int64_t y = b.toInt();
        if (y == 0)
            error(e.pos, QCoreApplication::translate("brs::pal", "division by zero"));
        return Value::integer(e.op == Op::IDiv ? a.toInt() / y : a.toInt() % y);
    }
    case Op::And:
    case Op::Or:
    case Op::Xor:
        if (a.type() == Type::Integer && b.type() == Type::Integer) {
            const int64_t x = a.toInt(), y = b.toInt();
            return Value::integer(e.op == Op::And ? (x & y) : e.op == Op::Or ? (x | y) : (x ^ y));
        }
        if ((a.type() != Type::Boolean && !a.isNull()) || (b.type() != Type::Boolean && !b.isNull()))
            error(e.pos, QCoreApplication::translate("brs::pal", "'and', 'or' and 'xor' need Booleans"));
        return Value::boolean(e.op == Op::And ? (a.toBool() && b.toBool())
                              : e.op == Op::Or ? (a.toBool() || b.toBool())
                                               : (a.toBool() != b.toBool()));
    case Op::Shl:
    case Op::Shr:
        return Value::integer(e.op == Op::Shl ? a.toInt() << b.toInt() : a.toInt() >> b.toInt());
    case Op::Eq:
    case Op::Ne:
    case Op::Lt:
    case Op::Gt:
    case Op::Le:
    case Op::Ge: {
        int cmp;
        if (a.type() == Type::Object || b.type() == Type::Object) {
            if (e.op != Op::Eq && e.op != Op::Ne)
                error(e.pos, QCoreApplication::translate("brs::pal", "objects can only be compared with = and <>"));
            cmp = a.obj() == b.obj() ? 0 : 1;
        } else if (a.isNull() || b.isNull()) {
            cmp = (a.isNull() && b.isNull()) ? 0 : (a.isNull() ? -1 : 1);
            if (a.isNull() != b.isNull() && (a.isNumeric() || b.isNumeric()))
                cmp = a.toFloat() < b.toFloat() ? -1 : a.toFloat() > b.toFloat() ? 1 : 0;
        } else if (a.isString() && b.isString()) {
            cmp = a.toString().compare(b.toString());
        } else if (a.isString() || b.isString()) {
            bool ok1 = false, ok2 = false;
            const double x = a.toFloat(&ok1), y = b.toFloat(&ok2);
            if (!ok1 || !ok2)
                error(e.pos, QCoreApplication::translate("brs::pal", "cannot compare %1 with %2").arg(Value::typeName(a.type()), Value::typeName(b.type())));
            cmp = x < y ? -1 : x > y ? 1 : 0;
        } else {
            const double x = a.toFloat(), y = b.toFloat();
            cmp = x < y ? -1 : x > y ? 1 : 0;
        }
        switch (e.op) {
        case Op::Eq: return Value::boolean(cmp == 0);
        case Op::Ne: return Value::boolean(cmp != 0);
        case Op::Lt: return Value::boolean(cmp < 0);
        case Op::Gt: return Value::boolean(cmp > 0);
        case Op::Le: return Value::boolean(cmp <= 0);
        default: return Value::boolean(cmp >= 0);
        }
    }
    default: break;
    }
    error(e.pos, QCoreApplication::translate("brs::pal", "invalid operation"));
}

// Funções utilitárias (seção 11.2) e as constantes de linguagem.
bool Interpreter::builtin(const QString &k, const std::vector<Value> *args, const Expr *call, Value &out)
{
    const size_t n = args ? args->size() : 0;
    auto arg = [&](size_t i) -> const Value & { return (*args)[i]; };
    auto need = [&](size_t min, size_t max, const char *name) { needArgs(args, min, max, QLatin1String(name)); };
    const QDateTime now = QDateTime::currentDateTime();

    if (k == QLatin1String("true") || k == QLatin1String("false")) {
        out = Value::boolean(k == QLatin1String("true"));
    } else if (k == QLatin1String("nil") || k == QLatin1String("null") || k == QLatin1String("unassigned")) {
        out = Value();
    } else if (k == QLatin1String("now")) {
        out = Value::dateTime(now);
    } else if (k == QLatin1String("date")) {
        out = Value::dateTime(std::floor(Value::daysFromDateTime(now)));
    } else if (k == QLatin1String("time")) {
        const double d = Value::daysFromDateTime(now);
        out = Value::dateTime(d - std::floor(d));
    } else if (k == QLatin1String("inttostr")) {
        need(1, 1, "IntToStr");
        out = Value::string(QString::number(arg(0).toInt()));
    } else if (k == QLatin1String("strtoint") || k == QLatin1String("strtointdef")) {
        need(k.size() > 8 ? 2 : 1, k.size() > 8 ? 2 : 1, k.size() > 8 ? "StrToIntDef" : "StrToInt");
        bool ok = false;
        const int64_t v = arg(0).isString() ? arg(0).toString().trimmed().toLongLong(&ok) : arg(0).toInt(&ok);
        if (!ok) {
            if (n == 2)
                out = Value::integer(arg(1).toInt());
            else
                error(m_pos, QCoreApplication::translate("brs::pal", "'%1' is not a valid integer").arg(arg(0).toString()));
        } else {
            out = Value::integer(v);
        }
    } else if (k == QLatin1String("floattostr")) {
        need(1, 1, "FloatToStr");
        out = Value::string(Value::number(arg(0).toFloat()).toString());
    } else if (k == QLatin1String("strtofloat")) {
        need(1, 1, "StrToFloat");
        bool ok = false;
        const double v = arg(0).toFloat(&ok);
        if (!ok)
            error(m_pos, QCoreApplication::translate("brs::pal", "'%1' is not a valid number").arg(arg(0).toString()));
        out = Value::number(v);
    } else if (k == QLatin1String("random")) {
        need(0, 1, "Random");
        if (n == 1) {
            const int64_t m = arg(0).toInt();
            out = Value::integer(m > 0 ? int64_t(m_rng.bounded(quint64(m))) : 0);
        } else {
            out = Value::number(m_rng.generateDouble());
        }
    } else if (k == QLatin1String("randomize")) {
        out = Value();
    } else if (k == QLatin1String("uppercase")) {
        need(1, 1, "UpperCase");
        out = Value::string(arg(0).toString().toUpper());
    } else if (k == QLatin1String("lowercase")) {
        need(1, 1, "LowerCase");
        out = Value::string(arg(0).toString().toLower());
    } else if (k == QLatin1String("trim")) {
        need(1, 1, "Trim");
        out = Value::string(arg(0).toString().trimmed());
    } else if (k == QLatin1String("pos")) {
        need(2, 2, "Pos");
        out = Value::integer(arg(1).toString().indexOf(arg(0).toString()) + 1);
    } else if (k == QLatin1String("copy")) {
        need(2, 3, "Copy");
        const QString s = arg(0).toString();
        const int64_t from = std::max<int64_t>(1, arg(1).toInt());
        const int64_t count = n == 3 ? std::max<int64_t>(0, arg(2).toInt()) : int64_t(s.size());
        out = Value::string(s.mid(qsizetype(from - 1), qsizetype(count)));
    } else if (k == QLatin1String("length")) {
        need(1, 1, "Length");
        out = Value::integer(arg(0).toString().size());
    } else if (k == QLatin1String("writeln") || k == QLatin1String("write")) {
        QString line;
        for (size_t i = 0; i < n; ++i)
            line += arg(i).toString();
        m_hooks.writeLine(line);
        out = Value();
    } else if (k == QLatin1String("inc") || k == QLatin1String("dec")) {
        if (!call || call->args.empty() || call->args.size() > 2 || call->args[0]->kind != Expr::Kind::Name)
            error(m_pos, QCoreApplication::translate("brs::pal", "'%1' needs a variable").arg(QLatin1String(k == QLatin1String("inc") ? "Inc" : "Dec")));
        Slot *s = findVar(call->args[0]->key);
        if (!s)
            error(call->args[0]->pos, QCoreApplication::translate("brs::pal", "unknown variable '%1'").arg(call->args[0]->name));
        const int64_t by = n == 2 ? arg(1).toInt() : 1;
        s->v = coerce(Value::integer(s->v.toInt() + (k == QLatin1String("inc") ? by : -by)), s->type, call->pos);
        out = Value();
    } else if (k == QLatin1String("round") || k == QLatin1String("trunc")) {
        need(1, 1, k == QLatin1String("round") ? "Round" : "Trunc");
        const double v = arg(0).toFloat();
        out = Value::integer(int64_t(k == QLatin1String("round") ? std::nearbyint(v) : std::trunc(v)));
    } else if (k == QLatin1String("abs")) {
        need(1, 1, "Abs");
        out = arg(0).type() == Type::Integer ? Value::integer(std::llabs(arg(0).toInt())) : Value::number(std::fabs(arg(0).toFloat()));
    } else if (k == QLatin1String("chr")) {
        need(1, 1, "Chr");
        out = Value::string(QString(QChar(char16_t(arg(0).toInt()))));
    } else if (k == QLatin1String("ord")) {
        need(1, 1, "Ord");
        const Value &v = arg(0);
        out = Value::integer(v.isString() ? (v.toString().isEmpty() ? 0 : v.toString()[0].unicode()) : v.toInt());
    } else if (k == QLatin1String("formatdatetime")) {
        need(2, 2, "FormatDateTime");
        out = Value::string(QLocale().toString(arg(1).toDateTime(), delphiToQtFormat(arg(0).toString())));
    } else if (k == QLatin1String("datetostr")) {
        need(1, 1, "DateToStr");
        out = Value::string(arg(0).toDateTime().date().toString(QStringLiteral("dd/MM/yyyy")));
    } else if (k == QLatin1String("timetostr")) {
        need(1, 1, "TimeToStr");
        out = Value::string(arg(0).toDateTime().time().toString(QStringLiteral("HH:mm:ss")));
    } else if (k == QLatin1String("datetimetostr")) {
        need(1, 1, "DateTimeToStr");
        out = Value::string(arg(0).toDateTime().toString(QStringLiteral("dd/MM/yyyy HH:mm:ss")));
    } else if (k == QLatin1String("encodetime")) {
        need(3, 4, "EncodeTime");
        const double ms = ((arg(0).toInt() * 60 + arg(1).toInt()) * 60 + arg(2).toInt()) * 1000.0 + (n == 4 ? arg(3).toInt() : 0);
        out = Value::dateTime(ms / 86400000.0);
    } else if (k == QLatin1String("encodedate")) {
        need(3, 3, "EncodeDate");
        const QDate d(int(arg(0).toInt()), int(arg(1).toInt()), int(arg(2).toInt()));
        if (!d.isValid())
            error(m_pos, QCoreApplication::translate("brs::pal", "invalid date"));
        out = Value::dateTime(QDateTime(d, QTime(0, 0)));
    } else if (k == QLatin1String("hourof") || k == QLatin1String("minuteof") || k == QLatin1String("secondof")) {
        need(1, 1, "HourOf");
        const QTime t = arg(0).toDateTime().time();
        out = Value::integer(k == QLatin1String("hourof") ? t.hour() : k == QLatin1String("minuteof") ? t.minute() : t.second());
    } else if (k == QLatin1String("dayofweek")) {
        need(1, 1, "DayOfWeek");
        out = Value::integer(arg(0).toDateTime().date().dayOfWeek() % 7 + 1); // Delphi: 1 = domingo
    } else if (k == QLatin1String("sleep")) {
        need(1, 1, "Sleep");
        m_hooks.sleepMs(*this, std::max<int64_t>(0, arg(0).toInt()));
        out = Value();
    } else if (k == QLatin1String("vartostr")) {
        need(1, 1, "VarToStr");
        out = Value::string(arg(0).toString());
    } else if (k == QLatin1String("assigned")) {
        need(1, 1, "Assigned");
        out = Value::boolean(!arg(0).isNull());
    } else {
        return false;
    }
    return true;
}

} // namespace brs::pal
