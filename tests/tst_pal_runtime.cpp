// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// PAL (seção 11.1): corrotinas cooperativas, fatias de 100 000 instruções,
// espera sem bloquear, erro que para só aquele script e o laço infinito que
// não atrapalha os outros scripts nem a thread principal.
#include <QtTest>

#include <QThread>

#include "pal/PalRuntime.h"

using namespace brs::pal;
using State = PalRuntime::State;

namespace {

struct Collector : QObject {
    std::map<int, QStringList> lines;
    std::map<int, State> states;
    explicit Collector(PalRuntime &rt)
    {
        connect(&rt, &PalRuntime::output, this, [this](int id, const QString &l) { lines[id] << l; });
        connect(&rt, &PalRuntime::stateChanged, this, [this](int id, State s, const QString &) { states[id] = s; });
    }
};

} // namespace

class TestPalRuntime : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void infiniteLoopDoesNotBlock()
    {
        PalRuntime rt;
        Collector c(rt);
        const int loop = rt.start(QStringLiteral("laço"), QStringLiteral("var i : Integer; while True do i := i + 1;"));
        const int other = rt.start(QStringLiteral("outro"), QStringLiteral(
            "var k : Integer; for k := 1 to 5 do begin WriteLn(k); Sleep(100); end;"));
        QVERIFY(loop > 0 && other > 0);
        // A thread principal segue respondendo: um timer de 20 ms não atrasa.
        QElapsedTimer t;
        t.start();
        qint64 last = 0, worst = 0;
        QTimer timer;
        connect(&timer, &QTimer::timeout, this, [&] {
            worst = std::max(worst, t.elapsed() - last - 20);
            last = t.elapsed();
        });
        timer.start(20);
        QVERIFY(QTest::qWaitFor([&] { return c.states[other] == State::Finished; }, 3000));
        const qint64 took = t.elapsed();
        timer.stop();
        qInfo("o outro script terminou em %lld ms (5 x 100 ms); pior atraso do timer %lld ms; laço: %llu instruções",
              took, worst, (unsigned long long)rt.totalSteps(loop));
        QCOMPARE(c.lines[other], (QStringList{"1", "2", "3", "4", "5"}));
        QVERIFY(took < 900);
        QVERIFY(worst < 60);
        QVERIFY(rt.totalSteps(loop) > 100000); // o laço também andou (em fatias)
        QCOMPARE(rt.state(loop), State::Running);
        // Parar o laço: sai na hora.
        t.restart();
        rt.stop(loop);
        QVERIFY(QTest::qWaitFor([&] { return rt.state(loop) == State::Stopped; }, 1000));
        qInfo("parou em %lld ms", t.elapsed());
    }

    void errorStopsOnlyThatScript()
    {
        PalRuntime rt;
        Collector c(rt);
        const int bad = rt.start(QStringLiteral("ruim"), QStringLiteral("WriteLn('antes');\nSleep(50);\nWriteLn(1 div 0);\nWriteLn('depois');"));
        const int good = rt.start(QStringLiteral("bom"), QStringLiteral("Sleep(200); WriteLn('ok');"));
        QVERIFY(QTest::qWaitFor([&] { return c.states[good] == State::Finished; }, 2000));
        QCOMPARE(rt.state(bad), State::Error);
        QCOMPARE(rt.errorText(bad), QString("3:11 division by zero"));
        QCOMPARE(c.lines[bad], QStringList{"antes"});
        QCOMPARE(c.lines[good], QStringList{"ok"});
        // Erro de sintaxe: nem começa.
        ScriptError e;
        QCOMPARE(rt.start(QStringLiteral("x"), QStringLiteral("if then"), &e), 0);
        QCOMPARE(e.pos.line, 1);
    }

    // Objetos do programa: resolvidos na thread de scripts, executados na principal.
    void resolverAndMainThread()
    {
        PalRuntime rt;
        Collector c(rt);
        int counter = 0;
        bool onMainThread = true;
        int waitTarget = 0;
        rt.setResolver([&](Interpreter &in, ScriptContext &ctx, const QString &key, const std::vector<Value> *args, Value &out) {
            if (key == QLatin1String("bump")) {
                out = ctx.onMain(in, [&] {
                    onMainThread &= QThread::currentThread() == qApp->thread();
                    return Value::integer(++counter);
                });
                return true;
            }
            if (key == QLatin1String("waitcounter")) {
                in.needArgs(args, 1, 1, QStringLiteral("WaitCounter"));
                const int64_t n = (*args)[0].toInt();
                ctx.waitUntil(in, [&waitTarget, n] { return waitTarget >= n; });
                return true;
            }
            if (key == QLatin1String("setloop")) {
                ctx.setLoop((*args)[0].toBool());
                return true;
            }
            return false;
        });
        const int id = rt.start(QStringLiteral("r"), QStringLiteral(
            "var i : Integer; for i := 1 to 50 do Bump; WriteLn(Bump); WaitCounter(3); WriteLn('liberado');"));
        QVERIFY(QTest::qWaitFor([&] { return c.lines[id].size() == 1; }, 3000));
        QCOMPARE(c.lines[id].value(0), QString("51"));
        QVERIFY(onMainThread);
        QTest::qWait(100);
        QCOMPARE(rt.state(id), State::Waiting);
        waitTarget = 3;
        QVERIFY(QTest::qWaitFor([&] { return c.states[id] == State::Finished; }, 1000));
        QCOMPARE(c.lines[id].value(1), QString("liberado"));
        // Laço do PAL: o script recomeça do topo (variáveis zeradas).
        const int lp = rt.start(QStringLiteral("loop"), QStringLiteral(
            "var n : Integer; SetLoop(True); n := n + 1; WriteLn(n); Sleep(30);"));
        QVERIFY(QTest::qWaitFor([&] { return c.lines[lp].size() >= 3; }, 2000));
        QCOMPARE(c.lines[lp].mid(0, 3), (QStringList{"1", "1", "1"}));
        rt.stop(lp);
        QVERIFY(QTest::qWaitFor([&] { return rt.state(lp) == State::Stopped; }, 1000));
    }

    void outputFloodIsLimited()
    {
        PalRuntime rt;
        Collector c(rt);
        const int id = rt.start(QStringLiteral("flood"), QStringLiteral("while True do WriteLn('x');"));
        QTest::qWait(2300);
        rt.stop(id);
        QVERIFY(QTest::qWaitFor([&] { return rt.state(id) == State::Stopped; }, 1000));
        QTest::qWait(50);
        const auto &l = c.lines[id];
        qInfo("%lld linhas em ~2,3 s", qlonglong(l.size()));
        QVERIFY(l.size() <= 3 * 201);
        QVERIFY(std::any_of(l.begin(), l.end(), [](const QString &s) { return s.contains(QStringLiteral("suppressed")); }));
    }

    void deepRecursionIsAnErrorNotACrash()
    {
        PalRuntime rt;
        const int id = rt.start(QStringLiteral("rec"), QStringLiteral(
            "function F(n : Integer) : Integer; begin Result := F(n + 1) + 1; end;\nWriteLn(F(0));"));
        QVERIFY(QTest::qWaitFor([&] { return rt.state(id) == State::Error; }, 2000));
        QVERIFY(rt.errorText(id).contains(QStringLiteral("endless recursion")));
        // 150 níveis de verdade cabem na pilha da corrotina.
        Collector c(rt);
        const int ok = rt.start(QStringLiteral("ok"), QStringLiteral(
            "function S(n : Integer) : Integer; begin if n = 0 then Result := 0 else Result := n + S(n - 1); end;\nWriteLn(S(150));"));
        QVERIFY(QTest::qWaitFor([&] { return c.states[ok] == State::Finished; }, 2000));
        QCOMPARE(c.lines[ok], QStringList{"11325"});
    }

    // Cada chamada gasta muita pilha (blocos aninhados): antes das 200 chamadas, o
    // script para com erro, e o programa segue.
    void heavyStackUseIsAnErrorNotACrash()
    {
        QString heavy = QStringLiteral("procedure P(n : Integer); var i : Integer; begin ");
        for (int i = 0; i < 200; ++i)
            heavy += QStringLiteral("if n >= 0 then begin for i := 1 to 1 do begin ");
        heavy += QStringLiteral("P(n + 1); ");
        for (int i = 0; i < 200; ++i)
            heavy += QStringLiteral("end; end; ");
        heavy += QStringLiteral("end;\nP(0);");
        PalRuntime rt;
        const int id = rt.start(QStringLiteral("pesado"), heavy);
        QVERIFY(id > 0);
        QVERIFY(QTest::qWaitFor([&] { return rt.state(id) == State::Error || rt.state(id) == State::Finished; }, 10000));
        QCOMPARE(rt.state(id), State::Error);
        QVERIFY(rt.errorText(id).contains(QStringLiteral("endless recursion")));
        // Uma soma comprida (mas possível) roda até o fim.
        Collector sum(rt);
        const int longSum = rt.start(QStringLiteral("soma"), QStringLiteral("WriteLn(1") + QStringLiteral("+1").repeated(4000) + QStringLiteral(");"));
        QVERIFY(longSum > 0);
        QVERIFY(QTest::qWaitFor([&] { return sum.states[longSum] == State::Finished; }, 5000));
        QCOMPARE(sum.lines[longSum], QStringList{"4001"});
        // E o próximo script roda normalmente.
        Collector c(rt);
        const int ok = rt.start(QStringLiteral("ok"), QStringLiteral("WriteLn('vivo');"));
        QVERIFY(QTest::qWaitFor([&] { return c.states[ok] == State::Finished; }, 2000));
        QCOMPARE(c.lines[ok], QStringList{"vivo"});
    }

    // Fechar o programa com scripts em laço, esperando e chamando a thread principal.
    void shutdownWithRunningScripts()
    {
        QElapsedTimer t;
        {
            auto rt = std::make_unique<PalRuntime>();
            rt->setResolver([](Interpreter &in, ScriptContext &ctx, const QString &key, const std::vector<Value> *, Value &out) {
                if (key != QLatin1String("slowmain"))
                    return false;
                out = ctx.onMain(in, [] { return Value::integer(1); });
                return true;
            });
            rt->start(QStringLiteral("a"), QStringLiteral("while True do;"));
            rt->start(QStringLiteral("b"), QStringLiteral("Sleep(100000);"));
            rt->start(QStringLiteral("c"), QStringLiteral("while True do SlowMain;"));
            QTest::qWait(200);
            t.start();
        }
        qInfo("encerrou em %lld ms", t.elapsed());
        QVERIFY(t.elapsed() < 1000);
    }
};

QTEST_GUILESS_MAIN(TestPalRuntime)
#include "tst_pal_runtime.moc"
