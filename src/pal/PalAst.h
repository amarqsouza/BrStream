// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — PAL: árvore sintática (seção 11.1).
#pragma once

#include <QString>

#include <map>
#include <memory>
#include <vector>

#include "pal/PalValue.h"

namespace brs::pal {

enum class Op : uint8_t {
    None,
    Add, Sub, Mul, FDiv, IDiv, Mod, And, Or, Xor, Shl, Shr,
    Eq, Ne, Lt, Gt, Le, Ge, In,
    Neg, Not, Plus,
};

struct Expr {
    enum class Kind : uint8_t { Literal, Name, Member, Index, Call, Unary, Binary, SetLiteral };
    Kind kind = Kind::Literal;
    SrcPos pos;
    int depth = 1; // altura da árvore: limitada no parser (kMaxExprDepth)
    Value literal;
    QString name; // Name / Member (como escrito)
    QString key;  // minúsculas
    Op op = Op::None;
    std::unique_ptr<Expr> a, b;
    std::vector<std::unique_ptr<Expr>> args; // Call / Index / SetLiteral
};

struct Stmt;
using StmtList = std::vector<std::unique_ptr<Stmt>>;

struct CaseArm {
    std::vector<std::pair<std::unique_ptr<Expr>, std::unique_ptr<Expr>>> labels; // b != nullptr = faixa a..b
    std::unique_ptr<Stmt> body;
};

struct Stmt {
    enum class Kind : uint8_t { Empty, Assign, Call, Block, If, While, Repeat, For, Case, Exit, Break, Continue };
    Kind kind = Kind::Empty;
    SrcPos pos;
    std::unique_ptr<Expr> target; // Assign
    std::unique_ptr<Expr> expr;   // Assign (valor), Call, If/While/Repeat (condição), Case (seletor), Exit (resultado)
    StmtList body;                // Block, Repeat
    std::unique_ptr<Stmt> thenS;  // If, While, For
    std::unique_ptr<Stmt> elseS;  // If, Case (else)
    QString var, varKey;          // For
    std::unique_ptr<Expr> from, to;
    bool down = false;
    std::vector<CaseArm> arms;
};

enum class VarType : uint8_t { Variant, Integer, Float, String, Boolean, DateTime };

struct VarDecl {
    QString name, key;
    VarType type = VarType::Variant;
    std::unique_ptr<Expr> init;
    SrcPos pos;
};

struct ConstDecl {
    QString name, key;
    std::unique_ptr<Expr> value;
    SrcPos pos;
};

struct Param {
    QString name, key;
    VarType type = VarType::Variant;
    bool byRef = false;
};

struct Routine {
    QString name, key;
    bool isFunction = false;
    std::vector<Param> params;
    VarType result = VarType::Variant;
    std::vector<VarDecl> locals;
    std::vector<ConstDecl> consts;
    std::unique_ptr<Stmt> body;
    SrcPos pos;
};

struct Program {
    std::vector<VarDecl> globals;
    std::vector<ConstDecl> consts;
    std::map<QString, std::unique_ptr<Routine>> routines;
    StmtList main;
};

// Analisa o texto. Em erro, devolve nullptr e preenche `err`.
std::unique_ptr<Program> parse(const QString &source, ScriptError *err);

} // namespace brs::pal
