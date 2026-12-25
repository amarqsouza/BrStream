// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — PAL: lexer e parser (Pascal, sem diferenciar maiúsculas).
#include <QCoreApplication>

#include <algorithm>

#include "pal/PalAst.h"

namespace brs::pal {

namespace {

enum class Tok : uint8_t { Eof, Ident, Int, Float, Str, Sym };

struct Token {
    Tok t = Tok::Eof;
    QString text; // como escrito (Sym: o símbolo)
    QString key;  // minúsculas (Ident)
    int64_t i = 0;
    double f = 0.0;
    SrcPos pos;
};

struct ParseFail {
    ScriptError e;
};

[[noreturn]] void fail(SrcPos p, const QString &m) { throw ParseFail{ScriptError{p, m}}; }

class Lexer {
public:
    explicit Lexer(const QString &s) : m_s(s) {}

    std::vector<Token> run()
    {
        std::vector<Token> out;
        for (;;) {
            skipSpace();
            Token t;
            t.pos = {m_line, m_col};
            if (m_i >= m_s.size()) {
                t.t = Tok::Eof;
                out.push_back(t);
                return out;
            }
            const QChar c = m_s[m_i];
            if (c.isLetter() || c == QLatin1Char('_')) {
                QString id;
                while (m_i < m_s.size() && (m_s[m_i].isLetterOrNumber() || m_s[m_i] == QLatin1Char('_')))
                    id += take();
                t.t = Tok::Ident;
                t.text = id;
                t.key = id.toLower();
            } else if (c.isDigit() || (c == QLatin1Char('$') && m_i + 1 < m_s.size() && isHex(m_s[m_i + 1]))) {
                number(t);
            } else if (c == QLatin1Char('\'') || c == QLatin1Char('#')) {
                t.t = Tok::Str;
                t.text = stringLiteral();
            } else {
                t.t = Tok::Sym;
                static const char *two[] = {":=", "<=", ">=", "<>", ".."};
                bool done = false;
                for (const char *s2 : two)
                    if (m_s.mid(m_i, 2) == QLatin1String(s2)) {
                        t.text = QString::fromLatin1(s2);
                        take();
                        take();
                        done = true;
                        break;
                    }
                if (!done) {
                    static const QString one = QStringLiteral("+-*/=<>()[],;:.^@");
                    if (!one.contains(c))
                        fail(t.pos, QCoreApplication::translate("brs::pal", "unexpected character '%1'").arg(c));
                    t.text = QString(take());
                }
            }
            out.push_back(t);
        }
    }

private:
    static bool isHex(QChar c) { return c.isDigit() || (c.toLower() >= QLatin1Char('a') && c.toLower() <= QLatin1Char('f')); }

    QChar take()
    {
        const QChar c = m_s[m_i++];
        if (c == QLatin1Char('\n')) {
            ++m_line;
            m_col = 1;
        } else {
            ++m_col;
        }
        return c;
    }

    void skipSpace()
    {
        for (;;) {
            while (m_i < m_s.size() && m_s[m_i].isSpace())
                take();
            if (m_i >= m_s.size())
                return;
            const SrcPos start{m_line, m_col};
            if (m_s.mid(m_i, 2) == QLatin1String("//")) {
                while (m_i < m_s.size() && m_s[m_i] != QLatin1Char('\n'))
                    take();
            } else if (m_s[m_i] == QLatin1Char('{')) {
                while (m_i < m_s.size() && m_s[m_i] != QLatin1Char('}'))
                    take();
                if (m_i >= m_s.size())
                    fail(start, QCoreApplication::translate("brs::pal", "comment not closed"));
                take();
            } else if (m_s.mid(m_i, 2) == QLatin1String("(*")) {
                take();
                take();
                while (m_i < m_s.size() && m_s.mid(m_i, 2) != QLatin1String("*)"))
                    take();
                if (m_i >= m_s.size())
                    fail(start, QCoreApplication::translate("brs::pal", "comment not closed"));
                take();
                take();
            } else {
                return;
            }
        }
    }

    void number(Token &t)
    {
        if (m_s[m_i] == QLatin1Char('$')) {
            take();
            QString h;
            while (m_i < m_s.size() && isHex(m_s[m_i]))
                h += take();
            t.t = Tok::Int;
            t.i = h.toLongLong(nullptr, 16);
            t.text = QLatin1Char('$') + h;
            return;
        }
        QString n;
        while (m_i < m_s.size() && m_s[m_i].isDigit())
            n += take();
        bool isFloat = false;
        // "1..5" é faixa, não número com ponto.
        if (m_i + 1 < m_s.size() && m_s[m_i] == QLatin1Char('.') && m_s[m_i + 1].isDigit()) {
            isFloat = true;
            n += take();
            while (m_i < m_s.size() && m_s[m_i].isDigit())
                n += take();
        }
        if (m_i < m_s.size() && m_s[m_i].toLower() == QLatin1Char('e')
            && (m_i + 1 < m_s.size() && (m_s[m_i + 1].isDigit() || m_s[m_i + 1] == QLatin1Char('-') || m_s[m_i + 1] == QLatin1Char('+')))) {
            isFloat = true;
            n += take();
            if (m_s[m_i] == QLatin1Char('-') || m_s[m_i] == QLatin1Char('+'))
                n += take();
            while (m_i < m_s.size() && m_s[m_i].isDigit())
                n += take();
        }
        t.text = n;
        if (isFloat) {
            t.t = Tok::Float;
            t.f = n.toDouble();
        } else {
            t.t = Tok::Int;
            t.i = n.toLongLong();
        }
    }

    // 'texto' com '' para aspas, e #13#10 colados formam um literal só.
    QString stringLiteral()
    {
        QString out;
        const SrcPos start{m_line, m_col};
        for (;;) {
            if (m_i < m_s.size() && m_s[m_i] == QLatin1Char('\'')) {
                take();
                for (;;) {
                    if (m_i >= m_s.size() || m_s[m_i] == QLatin1Char('\n'))
                        fail(start, QCoreApplication::translate("brs::pal", "string not closed"));
                    const QChar c = take();
                    if (c == QLatin1Char('\'')) {
                        if (m_i < m_s.size() && m_s[m_i] == QLatin1Char('\'')) {
                            out += take();
                            continue;
                        }
                        break;
                    }
                    out += c;
                }
            } else if (m_i < m_s.size() && m_s[m_i] == QLatin1Char('#')) {
                take();
                QString n;
                if (m_i < m_s.size() && m_s[m_i] == QLatin1Char('$')) {
                    take();
                    while (m_i < m_s.size() && isHex(m_s[m_i]))
                        n += take();
                    out += QChar(char16_t(n.toInt(nullptr, 16)));
                } else {
                    while (m_i < m_s.size() && m_s[m_i].isDigit())
                        n += take();
                    if (n.isEmpty())
                        fail(start, QCoreApplication::translate("brs::pal", "invalid character code"));
                    out += QChar(char16_t(n.toInt()));
                }
            } else {
                return out;
            }
        }
    }

    const QString &m_s;
    qsizetype m_i = 0;
    int m_line = 1, m_col = 1;
};

class Parser {
public:
    explicit Parser(std::vector<Token> toks) : m_t(std::move(toks)) {}

    std::unique_ptr<Program> program()
    {
        auto p = std::make_unique<Program>();
        if (isKw("program")) {
            next();
            ident();
            expectSym(";");
        }
        while (!at(Tok::Eof)) {
            if (isKw("uses")) {
                while (!isSym(";") && !at(Tok::Eof))
                    next();
                expectSym(";");
            } else if (isKw("var")) {
                next();
                varSection(p->globals);
            } else if (isKw("const")) {
                next();
                constSection(p->consts);
            } else if (isKw("procedure") || isKw("function")) {
                auto r = routine();
                const QString key = r->key;
                if (p->routines.count(key))
                    fail(r->pos, QCoreApplication::translate("brs::pal", "'%1' is already declared").arg(r->name));
                p->routines[key] = std::move(r);
            } else if (isKw("begin")) {
                auto b = block();
                for (auto &s : b->body)
                    p->main.push_back(std::move(s));
                if (isSym("."))
                    break; // "end." encerra o programa
                if (isSym(";"))
                    next();
            } else if (isSym(";")) {
                next();
            } else {
                p->main.push_back(statement());
                if (isSym("."))
                    break;
                if (!at(Tok::Eof))
                    expectSym(";");
            }
        }
        return p;
    }

private:
    const Token &cur() const { return m_t[m_p]; }
    const Token &peek(int n = 1) const { return m_t[std::min(m_p + size_t(n), m_t.size() - 1)]; }
    bool at(Tok t) const { return cur().t == t; }
    bool isKw(const char *k) const { return cur().t == Tok::Ident && cur().key == QLatin1String(k); }
    bool isSym(const char *s) const { return cur().t == Tok::Sym && cur().text == QLatin1String(s); }
    Token next()
    {
        Token t = cur();
        if (m_p + 1 < m_t.size())
            ++m_p;
        return t;
    }
    static bool reserved(const QString &k)
    {
        static const QStringList words = {"and", "begin", "case", "const", "div", "do", "downto", "else", "end",
                                          "for", "function", "if", "in", "mod", "not", "of", "or", "procedure",
                                          "program", "repeat", "shl", "shr", "then", "to", "until", "uses", "var",
                                          "while", "xor"};
        return words.contains(k);
    }
    QString describe(const Token &t) const
    {
        switch (t.t) {
        case Tok::Eof: return QCoreApplication::translate("brs::pal", "end of script");
        case Tok::Str: return QStringLiteral("'%1'").arg(t.text);
        default: return QStringLiteral("'%1'").arg(t.text);
        }
    }
    [[noreturn]] void expected(const QString &what) const
    {
        fail(cur().pos, QCoreApplication::translate("brs::pal", "expected %1 but found %2").arg(what, describe(cur())));
    }
    void expectSym(const char *s)
    {
        if (!isSym(s))
            expected(QStringLiteral("'%1'").arg(QLatin1String(s)));
        next();
    }
    void expectKw(const char *k)
    {
        if (!isKw(k))
            expected(QStringLiteral("'%1'").arg(QLatin1String(k)));
        next();
    }
    Token ident()
    {
        if (!at(Tok::Ident) || reserved(cur().key))
            expected(QCoreApplication::translate("brs::pal", "a name"));
        return next();
    }

    VarType type()
    {
        const Token t = ident();
        const QString k = t.key;
        if (k == "integer" || k == "int64" || k == "longint" || k == "cardinal" || k == "word" || k == "byte"
            || k == "smallint" || k == "shortint" || k == "longword")
            return VarType::Integer;
        if (k == "float" || k == "real" || k == "double" || k == "extended" || k == "single" || k == "currency")
            return VarType::Float;
        if (k == "string" || k == "ansistring" || k == "widestring" || k == "unicodestring" || k == "char")
            return VarType::String;
        if (k == "boolean")
            return VarType::Boolean;
        if (k == "datetime" || k == "tdatetime" || k == "tdate" || k == "ttime")
            return VarType::DateTime;
        // Variant e os tipos de objeto do PAL (TPlayer, TSongInfo, ...): sem tipo fixo.
        return VarType::Variant;
    }

    void varSection(std::vector<VarDecl> &out)
    {
        do {
            std::vector<Token> names{ident()};
            while (isSym(",")) {
                next();
                names.push_back(ident());
            }
            VarType t = VarType::Variant;
            if (isSym(":")) {
                next();
                t = type();
            }
            std::unique_ptr<Expr> init;
            if (isSym("=")) {
                next();
                init = expr();
            }
            expectSym(";");
            for (size_t i = 0; i < names.size(); ++i) {
                VarDecl d;
                d.name = names[i].text;
                d.key = names[i].key;
                d.type = t;
                d.pos = names[i].pos;
                if (init && i + 1 == names.size())
                    d.init = std::move(init);
                out.push_back(std::move(d));
            }
            // No PAL os comandos vêm logo depois das declarações: a seção continua
            // só se o próximo nome for seguido de ':' ou ','.
        } while (at(Tok::Ident) && !reserved(cur().key) && peek().t == Tok::Sym
                 && (peek().text == QLatin1String(":") || peek().text == QLatin1String(",")));
    }

    void constSection(std::vector<ConstDecl> &out)
    {
        do {
            const Token n = ident();
            if (isSym(":")) { // const tipada
                next();
                type();
            }
            expectSym("=");
            ConstDecl c;
            c.name = n.text;
            c.key = n.key;
            c.pos = n.pos;
            c.value = expr();
            expectSym(";");
            out.push_back(std::move(c));
        } while (at(Tok::Ident) && !reserved(cur().key) && peek().t == Tok::Sym
                 && (peek().text == QLatin1String("=") || peek().text == QLatin1String(":")));
    }

    std::unique_ptr<Routine> routine()
    {
        auto r = std::make_unique<Routine>();
        r->isFunction = isKw("function");
        r->pos = cur().pos;
        next();
        const Token n = ident();
        r->name = n.text;
        r->key = n.key;
        if (isSym("(")) {
            next();
            while (!isSym(")")) {
                bool byRef = false;
                if (isKw("var") || isKw("out")) {
                    byRef = true;
                    next();
                } else if (isKw("const")) {
                    next();
                }
                std::vector<Token> names{ident()};
                while (isSym(",")) {
                    next();
                    names.push_back(ident());
                }
                VarType t = VarType::Variant;
                if (isSym(":")) {
                    next();
                    t = type();
                }
                for (const Token &pn : names)
                    r->params.push_back(Param{pn.text, pn.key, t, byRef});
                if (isSym(";"))
                    next();
                else if (!isSym(")"))
                    expected(QStringLiteral("')'"));
            }
            next();
        }
        if (r->isFunction) {
            expectSym(":");
            r->result = type();
        }
        expectSym(";");
        for (;;) {
            if (isKw("var")) {
                next();
                varSection(r->locals);
            } else if (isKw("const")) {
                next();
                constSection(r->consts);
            } else {
                break;
            }
        }
        if (!isKw("begin"))
            expected(QStringLiteral("'begin'"));
        r->body = block();
        expectSym(";");
        return r;
    }

    std::unique_ptr<Stmt> block()
    {
        auto s = std::make_unique<Stmt>();
        s->kind = Stmt::Kind::Block;
        s->pos = cur().pos;
        expectKw("begin");
        statements(s->body, {"end"});
        expectKw("end");
        return s;
    }

    void statements(StmtList &out, std::initializer_list<const char *> enders)
    {
        auto atEnd = [&] {
            for (const char *e : enders)
                if (isKw(e))
                    return true;
            return at(Tok::Eof);
        };
        while (!atEnd()) {
            out.push_back(statement());
            if (atEnd())
                break;
            expectSym(";");
        }
    }

    std::unique_ptr<Stmt> statement()
    {
        const Nesting nesting(*this);
        auto s = std::make_unique<Stmt>();
        s->pos = cur().pos;
        if (isSym(";") || isKw("end") || isKw("until") || isKw("else")) {
            s->kind = Stmt::Kind::Empty;
            return s;
        }
        if (isKw("begin"))
            return block();
        if (isKw("if")) {
            next();
            s->kind = Stmt::Kind::If;
            s->expr = expr();
            expectKw("then");
            s->thenS = statement();
            if (isKw("else")) {
                next();
                s->elseS = statement();
            }
            return s;
        }
        if (isKw("while")) {
            next();
            s->kind = Stmt::Kind::While;
            s->expr = expr();
            expectKw("do");
            s->thenS = statement();
            return s;
        }
        if (isKw("repeat")) {
            next();
            s->kind = Stmt::Kind::Repeat;
            statements(s->body, {"until"});
            expectKw("until");
            s->expr = expr();
            return s;
        }
        if (isKw("for")) {
            next();
            s->kind = Stmt::Kind::For;
            const Token v = ident();
            s->var = v.text;
            s->varKey = v.key;
            expectSym(":=");
            s->from = expr();
            if (isKw("downto")) {
                s->down = true;
                next();
            } else {
                expectKw("to");
            }
            s->to = expr();
            expectKw("do");
            s->thenS = statement();
            return s;
        }
        if (isKw("case")) {
            next();
            s->kind = Stmt::Kind::Case;
            s->expr = expr();
            expectKw("of");
            while (!isKw("end") && !isKw("else")) {
                CaseArm arm;
                for (;;) {
                    auto a = expr();
                    std::unique_ptr<Expr> b;
                    if (isSym("..")) {
                        next();
                        b = expr();
                    }
                    arm.labels.emplace_back(std::move(a), std::move(b));
                    if (!isSym(","))
                        break;
                    next();
                }
                expectSym(":");
                arm.body = statement();
                s->arms.push_back(std::move(arm));
                if (isSym(";"))
                    next();
                else if (!isKw("end") && !isKw("else"))
                    expected(QStringLiteral("';'"));
            }
            if (isKw("else")) {
                next();
                auto e = std::make_unique<Stmt>();
                e->kind = Stmt::Kind::Block;
                e->pos = cur().pos;
                statements(e->body, {"end"});
                s->elseS = std::move(e);
            }
            expectKw("end");
            return s;
        }
        if (isKw("exit") || isKw("break") || isKw("continue")) {
            s->kind = isKw("exit") ? Stmt::Kind::Exit : isKw("break") ? Stmt::Kind::Break : Stmt::Kind::Continue;
            next();
            if (s->kind == Stmt::Kind::Exit && isSym("(")) {
                next();
                if (!isSym(")"))
                    s->expr = expr();
                expectSym(")");
            }
            return s;
        }
        if (!at(Tok::Ident) || reserved(cur().key))
            expected(QCoreApplication::translate("brs::pal", "a statement"));
        auto target = postfix(primary());
        if (isSym(":=")) {
            next();
            if (target->kind != Expr::Kind::Name && target->kind != Expr::Kind::Member && target->kind != Expr::Kind::Index)
                fail(target->pos, QCoreApplication::translate("brs::pal", "cannot assign to this expression"));
            s->kind = Stmt::Kind::Assign;
            s->target = std::move(target);
            s->expr = expr();
            return s;
        }
        if (isSym("="))
            fail(cur().pos, QCoreApplication::translate("brs::pal", "use ':=' to assign"));
        s->kind = Stmt::Kind::Call;
        s->expr = std::move(target);
        return s;
    }

    // ---- Expressões ----
    std::unique_ptr<Expr> binary(Op op, SrcPos p, std::unique_ptr<Expr> a, std::unique_ptr<Expr> b)
    {
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Binary;
        e->op = op;
        e->pos = p;
        e->depth = 1 + std::max(a->depth, b->depth);
        e->a = std::move(a);
        e->b = std::move(b);
        checkDepth(*e);
        return e;
    }

    std::unique_ptr<Expr> expr()
    {
        const Nesting nesting(*this);
        auto a = simple();
        for (;;) {
            Op op = Op::None;
            if (isSym("="))
                op = Op::Eq;
            else if (isSym("<>"))
                op = Op::Ne;
            else if (isSym("<"))
                op = Op::Lt;
            else if (isSym(">"))
                op = Op::Gt;
            else if (isSym("<="))
                op = Op::Le;
            else if (isSym(">="))
                op = Op::Ge;
            else if (isKw("in"))
                op = Op::In;
            if (op == Op::None)
                return a;
            const SrcPos p = next().pos;
            a = binary(op, p, std::move(a), simple());
        }
    }

    std::unique_ptr<Expr> simple()
    {
        auto a = term();
        for (;;) {
            Op op = Op::None;
            if (isSym("+"))
                op = Op::Add;
            else if (isSym("-"))
                op = Op::Sub;
            else if (isKw("or"))
                op = Op::Or;
            else if (isKw("xor"))
                op = Op::Xor;
            if (op == Op::None)
                return a;
            const SrcPos p = next().pos;
            a = binary(op, p, std::move(a), term());
        }
    }

    std::unique_ptr<Expr> term()
    {
        auto a = unary();
        for (;;) {
            Op op = Op::None;
            if (isSym("*"))
                op = Op::Mul;
            else if (isSym("/"))
                op = Op::FDiv;
            else if (isKw("div"))
                op = Op::IDiv;
            else if (isKw("mod"))
                op = Op::Mod;
            else if (isKw("and"))
                op = Op::And;
            else if (isKw("shl"))
                op = Op::Shl;
            else if (isKw("shr"))
                op = Op::Shr;
            if (op == Op::None)
                return a;
            const SrcPos p = next().pos;
            a = binary(op, p, std::move(a), unary());
        }
    }

    std::unique_ptr<Expr> unary()
    {
        const Nesting nesting(*this);
        Op op = Op::None;
        if (isKw("not"))
            op = Op::Not;
        else if (isSym("-"))
            op = Op::Neg;
        else if (isSym("+"))
            op = Op::Plus;
        if (op == Op::None)
            return postfix(primary());
        auto e = std::make_unique<Expr>();
        e->kind = Expr::Kind::Unary;
        e->op = op;
        e->pos = next().pos;
        e->a = unary();
        e->depth = 1 + e->a->depth;
        return e;
    }

    std::unique_ptr<Expr> primary()
    {
        auto e = std::make_unique<Expr>();
        e->pos = cur().pos;
        switch (cur().t) {
        case Tok::Int:
            e->literal = Value::integer(next().i);
            return e;
        case Tok::Float:
            e->literal = Value::number(next().f);
            return e;
        case Tok::Str:
            e->literal = Value::string(next().text);
            return e;
        case Tok::Ident: {
            if (reserved(cur().key))
                expected(QCoreApplication::translate("brs::pal", "an expression"));
            const Token t = next();
            e->kind = Expr::Kind::Name;
            e->name = t.text;
            e->key = t.key;
            return e;
        }
        case Tok::Sym:
            if (isSym("(")) {
                next();
                auto inner = expr();
                expectSym(")");
                return inner;
            }
            if (isSym("[")) {
                next();
                e->kind = Expr::Kind::SetLiteral;
                while (!isSym("]")) {
                    e->args.push_back(expr());
                    if (isSym(".."))
                        fail(cur().pos, QCoreApplication::translate("brs::pal", "ranges in sets are not supported"));
                    if (!isSym(","))
                        break;
                    next();
                }
                expectSym("]");
                return e;
            }
            break;
        case Tok::Eof: break;
        }
        expected(QCoreApplication::translate("brs::pal", "an expression"));
    }

    std::unique_ptr<Expr> postfix(std::unique_ptr<Expr> e)
    {
        for (;;) {
            if (isSym(".")) {
                // "end." no fim do programa não é membro.
                if (peek().t != Tok::Ident)
                    return e;
                next();
                const Token m = next();
                auto n = std::make_unique<Expr>();
                n->kind = Expr::Kind::Member;
                n->pos = m.pos;
                n->name = m.text;
                n->key = m.key;
                n->depth = 1 + e->depth;
                n->a = std::move(e);
                checkDepth(*n);
                e = std::move(n);
            } else if (isSym("[")) {
                auto n = std::make_unique<Expr>();
                n->kind = Expr::Kind::Index;
                n->pos = next().pos;
                n->depth = 1 + e->depth;
                n->a = std::move(e);
                checkDepth(*n);
                addArg(*n);
                while (isSym(",")) {
                    next();
                    addArg(*n);
                }
                expectSym("]");
                e = std::move(n);
            } else if (isSym("(")) {
                auto n = std::make_unique<Expr>();
                n->kind = Expr::Kind::Call;
                n->pos = next().pos;
                n->depth = 1 + e->depth;
                n->a = std::move(e);
                checkDepth(*n);
                while (!isSym(")")) {
                    addArg(*n);
                    if (!isSym(","))
                        break;
                    next();
                }
                expectSym(")");
                e = std::move(n);
            } else {
                return e;
            }
        }
    }

    // Parênteses, operadores e blocos aninhados viram recursão: sem limite, um script
    // malformado estouraria a pilha da thread principal e derrubaria o programa.
    static constexpr int kMaxNesting = 1000;
    struct Nesting {
        Parser &p;
        explicit Nesting(Parser &parser) : p(parser)
        {
            if (p.m_nesting >= kMaxNesting)
                fail(p.cur().pos, QCoreApplication::translate("brs::pal", "too many nested levels"));
            ++p.m_nesting;
        }
        ~Nesting() { --p.m_nesting; }
        Nesting(const Nesting &) = delete;
        Nesting &operator=(const Nesting &) = delete;
    };

    // Uma soma de milhares de parcelas não aninha no texto, mas vira uma árvore funda,
    // e percorrer ou liberar essa árvore também é recursivo.
    static constexpr int kMaxExprDepth = 5000;
    void addArg(Expr &e)
    {
        e.args.push_back(expr());
        e.depth = std::max(e.depth, 1 + e.args.back()->depth);
        checkDepth(e);
    }
    static void checkDepth(const Expr &e)
    {
        if (e.depth > kMaxExprDepth)
            fail(e.pos, QCoreApplication::translate("brs::pal", "too many nested levels"));
    }

    std::vector<Token> m_t;
    size_t m_p = 0;
    int m_nesting = 0;
};

} // namespace

std::unique_ptr<Program> parse(const QString &source, ScriptError *err)
{
    try {
        Lexer lx(source);
        Parser p(lx.run());
        return p.program();
    } catch (const ParseFail &f) {
        if (err)
            *err = f.e;
        return nullptr;
    }
}

} // namespace brs::pal
