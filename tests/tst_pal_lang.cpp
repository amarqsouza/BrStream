// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// PAL (seção 11.2): a linguagem — sintaxe Pascal sem diferenciar maiúsculas,
// tipos, comandos, rotinas, funções utilitárias e erros com linha e coluna.
#include <QtTest>

#include "pal/PalAst.h"
#include "pal/PalInterpreter.h"

using namespace brs::pal;

namespace {

struct Out : Hooks {
    QStringList lines;
    void writeLine(const QString &l) override { lines << l; }
};

// Roda e devolve as linhas do WriteLn; em erro, "ERRO l:c mensagem".
QStringList run(const QString &src)
{
    ScriptError err;
    auto prog = parse(src, &err);
    if (!prog)
        return {QStringLiteral("ERRO %1:%2 %3").arg(err.pos.line).arg(err.pos.col).arg(err.message)};
    Out out;
    Interpreter in(*prog, out);
    try {
        in.run();
    } catch (const ScriptError &e) {
        out.lines << QStringLiteral("ERRO %1:%2 %3").arg(e.pos.line).arg(e.pos.col).arg(e.message);
    }
    return out.lines;
}

} // namespace

class TestPalLang : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void basics()
    {
        const QStringList r = run(QStringLiteral(R"(
            { comentário de chaves }
            (* comentário de parênteses *)
            // comentário de linha
            var i, j : Integer;
                f : Float;
                s : String = 'olá';
                b : Boolean;
            var v;   // sem tipo (variant)
            const N = 10;
            i := 7 DIV 2; J := 7 mod 2;
            WriteLn(I, ' ', j);
            f := 7 / 2;
            WriteLn(f);
            s := s + ', ' + 'mundo' + #33;
            WriteLn(s);
            b := (i > 2) and not (j = 0) or False;
            WriteLn(b);
            v := 'texto'; v := 3; WriteLn(v + N);
            WriteLn($FF, ' ', 'it''s');
            WriteLn(-i * 2 + 1);
        )"));
        QCOMPARE(r, (QStringList{"3 1", "3.5", "olá, mundo!", "True", "13", "255 it's", "-5"}));
    }

    void controlFlow()
    {
        const QStringList r = run(QStringLiteral(R"(
            var i, total : Integer; s : String;
            begin
              total := 0;
              for i := 1 to 10 do
              begin
                if i mod 2 = 0 then continue;
                if i > 7 then break;
                total := total + i;
              end;
              WriteLn(total);            // 1+3+5+7
              for i := 3 downto 1 do s := s + IntToStr(i);
              WriteLn(s);
              i := 0;
              while i < 5 do Inc(i, 2);
              WriteLn(i);
              repeat Dec(i) until i <= 2;
              WriteLn(i);
              case i of
                0, 1: WriteLn('pouco');
                2..4: WriteLn('médio');
              else
                WriteLn('muito');
              end;
              case 'b' of 'a': WriteLn('A'); 'b': WriteLn('B') end;
              if i in [1, 2, 3] then WriteLn('no conjunto') else WriteLn('fora');
            end.
            isto depois do ponto final é ignorado
        )"));
        QCOMPARE(r, (QStringList{"16", "321", "6", "2", "médio", "B", "no conjunto"}));
    }

    void routines()
    {
        const QStringList r = run(QStringLiteral(R"(
            function Fat(n : Integer) : Integer;
            begin
              if n <= 1 then Result := 1 else Result := n * Fat(n - 1);
            end;
            function Dobro(x : Integer) : Integer;
            begin
              Dobro := x * 2;   // pelo nome da função, como no Pascal
            end;
            procedure Troca(var a, b : Integer);
            var t : Integer;
            begin
              t := a; a := b; b := t;
            end;
            function Primeiro(s : String) : String;
            begin
              if s = '' then Exit('(vazio)');
              Result := Copy(s, 1, 1);
            end;
            var x, y : Integer;
            x := 1; y := 2;
            Troca(x, y);
            WriteLn(x, y, ' ', Fat(5), ' ', Dobro(21), ' ', Primeiro(''), Primeiro('Rádio'));
        )"));
        QCOMPARE(r, (QStringList{"21 120 42 (vazio)R"}));
    }

    void builtins()
    {
        const QStringList r = run(QStringLiteral(R"(
            var t : DateTime; s : String;
            s := 'BrStream';
            WriteLn(Length(s), ' ', Pos('Stream', s), ' ', Copy(s, 3, 3), ' ', UpperCase(s), ' ', lowercase(s));
            WriteLn(StrToInt('42') + 1, ' ', StrToIntDef('x', 7), ' ', FloatToStr(2.5), ' ', Round(2.6), ' ', Trunc(-2.6));
            t := EncodeDate(2026, 12, 25) + EncodeTime(13, 5, 0);
            WriteLn(FormatDateTime('dd/mm/yyyy hh:nn', t));
            WriteLn(HourOf(t), ':', MinuteOf(t), ' ', DayOfWeek(t));
            t := t + 1/24;
            WriteLn(TimeToStr(t));
            WriteLn(Random(1), ' ', Ord('A'), Chr(66), ' ', s[2], ' ', Trim('  x  '));
            WriteLn(Abs(-3), ' ', 10 div 3, ' ', 2 * 3.5);
        )"));
        QCOMPARE(r, (QStringList{"8 3 Str BRSTREAM brstream", "43 7 2.5 3 -2", "25/12/2026 13:05", "13:5 6", "14:05:00",
                                 "0 65B r x", "3 3 7"}));
        // Now está perto do relógio do sistema.
        const QStringList n = run(QStringLiteral("WriteLn(FormatDateTime('hh:nn', Now))"));
        QCOMPARE(n.value(0), QTime::currentTime().toString(QStringLiteral("HH:mm")));
    }

    // Erros: linha, coluna e mensagem; o script para naquele ponto.
    void errors()
    {
        QCOMPARE(run(QStringLiteral("var i : Integer;\ni := 1;\nWriteLn(j);")).value(0), QString("ERRO 3:9 unknown name 'j'"));
        QCOMPARE(run(QStringLiteral("var i : Integer;\n  i := 'x';")).value(0),
                 QString("ERRO 2:3 type mismatch: cannot assign String to Integer"));
        QCOMPARE(run(QStringLiteral("WriteLn('a');\nWriteLn(1 div 0);\nWriteLn('b');")),
                 (QStringList{"a", "ERRO 2:11 division by zero"}));
        QCOMPARE(run(QStringLiteral("if 1 > 0 then\n  WriteLn('x')\nWriteLn('y');")).value(0),
                 QString("ERRO 3:1 expected ';' but found 'WriteLn'"));
        QCOMPARE(run(QStringLiteral("WriteLn('aberto);")).value(0), QString("ERRO 1:9 string not closed"));
        QCOMPARE(run(QStringLiteral("{ sem fim")).value(0), QString("ERRO 1:1 comment not closed"));
        QCOMPARE(run(QStringLiteral("var i : Integer;\ni = 3;")).value(0), QString("ERRO 2:3 use ':=' to assign"));
        QVERIFY(run(QStringLiteral("procedure P; begin P; end;\nP;")).value(0).contains(QStringLiteral("endless recursion")));
        // Aninhamento exagerado é erro de sintaxe, não estouro de pilha.
        QCOMPARE(run(QStringLiteral("WriteLn(") + QString(400, QLatin1Char('(')) + QStringLiteral("7") + QString(400, QLatin1Char(')'))
                     + QStringLiteral(");")).value(0), QString("7"));
        QVERIFY(run(QStringLiteral("WriteLn(") + QString(100000, QLatin1Char('(')) + QStringLiteral("7")).value(0)
                    .contains(QStringLiteral("too many nested levels")));
        QVERIFY(run(QStringLiteral("WriteLn(1") + QStringLiteral("+1").repeated(100000) + QStringLiteral(");")).value(0)
                    .contains(QStringLiteral("too many nested levels")));
        QCOMPARE(run(QStringLiteral("const C = 1;\nC := 2;")).value(0), QString("ERRO 2:1 'C' is a constant"));
        QCOMPARE(run(QStringLiteral("WriteLn(IntToStr(1, 2));")).value(0),
                 QString("ERRO 1:9 'IntToStr' takes 1 argument(s), got 2"));
        QCOMPARE(run(QStringLiteral("var s : String;\ns := 'ab';\nWriteLn(s[5]);")).value(0),
                 QString("ERRO 3:10 index 5 out of range"));
    }
};

QTEST_GUILESS_MAIN(TestPalLang)
#include "tst_pal_lang.moc"
