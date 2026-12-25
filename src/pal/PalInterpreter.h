// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — PAL: interpretador por árvore (seção 11.1). O programa (objetos,
// espera, log) entra pelos Hooks; a corrotina e o limite de instruções por
// fatia ficam no PalRuntime, que implementa os Hooks.
#pragma once

#include <QHash>
#include <QRandomGenerator>

#include <functional>

#include "pal/PalAst.h"

namespace brs::pal {

// Lançado pelos Hooks para parar o script (botão Parar, programa fechando).
struct ScriptAbort {};

class Interpreter;

class Hooks {
public:
    virtual ~Hooks() = default;
    // Chamado a cada instrução: conta a fatia, cede a vez, para.
    virtual void step(Interpreter &) {}
    // Pilha quase no fim: o script para com erro em vez de derrubar o programa.
    virtual bool stackLow() const { return false; }
    virtual void writeLine(const QString &) {}
    // Espera (Sleep / funções de espera do PAL): suspende a corrotina.
    virtual void sleepMs(Interpreter &, int64_t) {}
    // Nomes do programa (PAL, Player1, Cat, opMonitor…). args == nullptr = sem parênteses.
    virtual bool global(Interpreter &, const QString &key, const std::vector<Value> *args, Value &out)
    {
        Q_UNUSED(key)
        Q_UNUSED(args)
        Q_UNUSED(out)
        return false;
    }
};

class Interpreter {
public:
    Interpreter(const Program &prog, Hooks &hooks);

    // Roda o programa todo uma vez. Erros: ScriptError; parada: ScriptAbort.
    void run();

    [[noreturn]] void error(const QString &message) const;
    [[noreturn]] void error(SrcPos pos, const QString &message) const;
    SrcPos position() const { return m_pos; }
    uint64_t steps() const { return m_steps; }

    // Para os objetos do programa: confere argumentos.
    void needArgs(const std::vector<Value> *args, size_t min, size_t max, const QString &name) const;

    static constexpr int kMaxDepth = 200;

private:
    enum class Flow : uint8_t { Normal, Break, Continue, Exit };
    struct Slot {
        Value v;
        VarType type = VarType::Variant;
        Slot *ref = nullptr; // parâmetro var
    };
    struct Frame {
        QHash<QString, Slot> vars;
        QHash<QString, Value> consts;
        const Routine *routine = nullptr; // nullptr = programa principal
    };

    void checkStack(SrcPos at) const;
    Flow exec(const Stmt &s);
    Flow execList(const StmtList &l);
    Value eval(const Expr &e);
    Value evalName(const Expr &e, const std::vector<Value> *args, const Expr *call);
    Value callRoutine(const Routine &r, const Expr *call, std::vector<Value> args);
    bool builtin(const QString &key, const std::vector<Value> *args, const Expr *call, Value &out);
    Value binary(const Expr &e);
    void assign(const Expr &target, const Value &v);
    Slot *findVar(const QString &key);
    Value coerce(const Value &v, VarType t, SrcPos pos) const;
    static Value defaultValue(VarType t);
    void declare(Frame &f, const std::vector<VarDecl> &vars, const std::vector<ConstDecl> &consts);
    std::vector<Value> evalArgs(const Expr &call);
    void tick(SrcPos p);

    const Program &m_prog;
    Hooks &m_hooks;
    Frame m_globals;
    std::vector<Frame> m_stack;
    SrcPos m_pos;
    uint64_t m_steps = 0;
    QRandomGenerator m_rng{QRandomGenerator::securelySeeded()};
};

} // namespace brs::pal
