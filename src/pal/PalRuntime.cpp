// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pal/PalRuntime.h"

#include <QCoreApplication>
#include <QMetaObject>

#include <sys/resource.h>
#include <ucontext.h>
#include <unistd.h>

#include <chrono>

namespace brs::pal {

using Clock = std::chrono::steady_clock;

struct ScriptRec final : ScriptContext, Hooks {
    PalRuntime &rt;
    int sid;
    QString name;
    std::unique_ptr<Program> prog;
    ucontext_t ctx{};
    ucontext_t caller{};
    std::unique_ptr<char[]> stack;
    std::atomic<bool> stopReq{false};
    bool started = false;
    std::atomic<bool> done{false};
    std::atomic<int> state{int(PalRuntime::State::Running)};
    QString error; // sob rt.m_mutex
    std::function<bool()> waitPred;
    bool sliceYield = false;
    uint64_t slice = 0;
    Clock::time_point sliceStart;
    std::atomic<uint64_t> steps{0};
    bool loopFlag = false;
    bool locked = false;
    // Limite do log: no máximo 200 linhas por segundo por script.
    Clock::time_point logWindow = Clock::now();
    int logLines = 0;
    int suppressed = 0;

    ScriptRec(PalRuntime &r, int id, QString n, std::unique_ptr<Program> p) : rt(r), sid(id), name(std::move(n)), prog(std::move(p)) {}

    int id() const override { return sid; }

    void setState(PalRuntime::State st, const QString &msg = {})
    {
        if (state.exchange(int(st)) == int(st) && msg.isEmpty())
            return;
        if (!msg.isEmpty()) {
            std::lock_guard lock(rt.m_mutex);
            error = msg;
        }
        Q_EMIT rt.stateChanged(sid, st, msg);
    }

    void yield()
    {
        swapcontext(&ctx, &caller);
        if (stopReq || rt.m_quit)
            throw ScriptAbort{};
    }

    // ---- Hooks ----
    void step(Interpreter &) override
    {
        ++steps;
        if (stopReq || rt.m_quit)
            throw ScriptAbort{};
        ++slice;
        // Estourou a fatia (100 000 instruções, ou 10 ms de relógio): pausa e cede a vez.
        bool over = slice >= (locked ? PalRuntime::kLockedSlice : PalRuntime::kSlice);
        if (!over && !locked && (slice & 63) == 0)
            over = Clock::now() - sliceStart >= PalRuntime::kSliceTime;
        if (over)
            yieldSlice();
    }

    // Quanto falta para o fundo da pilha desta corrotina (ela cresce para baixo).
    bool stackLow() const override
    {
        const char here = 0;
        return reinterpret_cast<uintptr_t>(&here) - reinterpret_cast<uintptr_t>(stack.get()) < PalRuntime::kStackMargin;
    }

    void yieldSlice()
    {
        slice = 0;
        sliceYield = true;
        yield();
    }

    void writeLine(const QString &line) override
    {
        const auto now = Clock::now();
        if (now - logWindow >= std::chrono::seconds(1)) {
            if (suppressed > 0)
                Q_EMIT rt.output(sid, QCoreApplication::translate("brs::pal", "(%n line(s) suppressed: too much output)", nullptr,
                                                                  suppressed));
            logWindow = now;
            logLines = 0;
            suppressed = 0;
        }
        if (++logLines > 200) {
            ++suppressed;
            return;
        }
        Q_EMIT rt.output(sid, line);
    }

    void sleepMs(Interpreter &in, int64_t ms) override
    {
        const auto until = Clock::now() + std::chrono::milliseconds(ms);
        waitUntil(in, [until] { return Clock::now() >= until; });
    }

    bool global(Interpreter &in, const QString &key, const std::vector<Value> *args, Value &out) override
    {
        return rt.m_resolver && rt.m_resolver(in, *this, key, args, out);
    }

    // ---- ScriptContext ----
    void waitUntil(Interpreter &, std::function<bool()> ready) override
    {
        if (ready())
            return;
        waitPred = std::move(ready);
        slice = 0;
        setState(PalRuntime::State::Waiting);
        struct Clear {
            ScriptRec &s;
            ~Clear() { s.waitPred = nullptr; }
        } clear{*this};
        yield();
        setState(PalRuntime::State::Running);
    }

    Value onMain(Interpreter &, std::function<Value()> fn) override
    {
        struct Call {
            std::mutex m;
            std::condition_variable cv;
            bool done = false;
            Value result;
            std::optional<ScriptError> error;
        };
        auto call = std::make_shared<Call>();
        rt.post([call, fn = std::move(fn)] {
            Value v;
            std::optional<ScriptError> err;
            try {
                v = fn();
            } catch (const ScriptError &e) {
                err = e;
            }
            std::lock_guard lock(call->m);
            call->result = v;
            call->error = err;
            call->done = true;
            call->cv.notify_all();
        });
        std::unique_lock lock(call->m);
        while (!call->done) {
            if (stopReq || rt.m_quit)
                throw ScriptAbort{};
            call->cv.wait_for(lock, std::chrono::milliseconds(10));
        }
        if (call->error)
            throw *call->error;
        // Chamadas ao programa custam tempo de verdade: também contam para a fatia.
        if (!locked && Clock::now() - sliceStart >= PalRuntime::kSliceTime) {
            lock.unlock();
            yieldSlice();
        }
        return call->result;
    }

    void setLoop(bool on) override { loopFlag = on; }
    bool loop() const override { return loopFlag; }
    void setLocked(bool on) override { locked = on; }

    // Corpo da corrotina.
    void body()
    {
        PalRuntime::State final = PalRuntime::State::Finished;
        QString msg;
        try {
            do {
                Interpreter in(*prog, *this);
                in.run();
                if (stopReq)
                    throw ScriptAbort{};
                if (loopFlag)
                    step(in); // um PAL.Loop sem espera ainda conta instruções
            } while (loopFlag);
        } catch (const ScriptError &e) {
            final = PalRuntime::State::Error;
            msg = QStringLiteral("%1:%2 %3").arg(e.pos.line).arg(e.pos.col).arg(e.message);
        } catch (const ScriptAbort &) {
            final = PalRuntime::State::Stopped;
        } catch (const std::exception &e) {
            final = PalRuntime::State::Error;
            msg = QString::fromUtf8(e.what());
        } catch (...) {
            final = PalRuntime::State::Error;
            msg = QStringLiteral("internal error");
        }
        setState(final, msg);
        done = true;
    }

    static void entry(int hi, int lo)
    {
        auto *s = reinterpret_cast<ScriptRec *>((uintptr_t(uint32_t(hi)) << 32) | uintptr_t(uint32_t(lo)));
        s->body();
        // Volta para o escalonador pelo uc_link.
    }
};

PalRuntime::PalRuntime(QObject *parent) : QObject(parent), m_mainCtx(new QObject(this))
{
    m_thread = std::thread([this] { schedulerLoop(); });
}

PalRuntime::~PalRuntime()
{
    m_quit = true;
    m_cv.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

void PalRuntime::setResolver(GlobalResolver r)
{
    std::lock_guard lock(m_mutex);
    m_resolver = std::move(r);
}

void PalRuntime::post(std::function<void()> fn) { QMetaObject::invokeMethod(m_mainCtx, std::move(fn), Qt::QueuedConnection); }

int PalRuntime::start(const QString &name, const QString &source, ScriptError *err)
{
    ScriptError e;
    auto prog = parse(source, &e);
    if (!prog) {
        if (err)
            *err = e;
        return 0;
    }
    std::unique_lock lock(m_mutex);
    const int id = m_nextId++;
    m_scripts[id] = std::make_shared<ScriptRec>(*this, id, name, std::move(prog));
    // Guarda os registros de scripts já encerrados só até um limite.
    int finished = 0;
    for (auto it = m_scripts.rbegin(); it != m_scripts.rend(); ++it)
        finished += it->second->done;
    for (auto it = m_scripts.begin(); finished > 256 && it != m_scripts.end();) {
        if (it->second->done) {
            it = m_scripts.erase(it);
            --finished;
        } else {
            ++it;
        }
    }
    m_cv.notify_all();
    lock.unlock(); // quem recebe o sinal pode consultar o estado (mesmo mutex)
    Q_EMIT stateChanged(id, State::Running, QString());
    return id;
}

void PalRuntime::stop(int id)
{
    std::lock_guard lock(m_mutex);
    auto it = m_scripts.find(id);
    if (it != m_scripts.end())
        it->second->stopReq = true;
    m_cv.notify_all();
}

void PalRuntime::stopAll()
{
    std::lock_guard lock(m_mutex);
    for (auto &[id, s] : m_scripts)
        s->stopReq = true;
    m_cv.notify_all();
}

PalRuntime::State PalRuntime::state(int id) const
{
    std::lock_guard lock(m_mutex);
    auto it = m_scripts.find(id);
    return it == m_scripts.end() ? State::Stopped : State(it->second->state.load());
}

QString PalRuntime::errorText(int id) const
{
    std::lock_guard lock(m_mutex);
    auto it = m_scripts.find(id);
    return it == m_scripts.end() ? QString() : it->second->error;
}

std::vector<int> PalRuntime::ids() const
{
    std::lock_guard lock(m_mutex);
    std::vector<int> out;
    for (const auto &[id, s] : m_scripts)
        out.push_back(id);
    return out;
}

uint64_t PalRuntime::totalSteps(int id) const
{
    std::lock_guard lock(m_mutex);
    auto it = m_scripts.find(id);
    return it == m_scripts.end() ? 0 : it->second->steps.load();
}

void PalRuntime::resume(ScriptRec &s)
{
    if (!s.started) {
        s.stack.reset(new char[kStackBytes]);
        getcontext(&s.ctx);
        s.ctx.uc_stack.ss_sp = s.stack.get();
        s.ctx.uc_stack.ss_size = kStackBytes;
        s.ctx.uc_link = &s.caller;
        const uintptr_t p = reinterpret_cast<uintptr_t>(&s);
        makecontext(&s.ctx, reinterpret_cast<void (*)()>(&ScriptRec::entry), 2, int(uint32_t(p >> 32)), int(uint32_t(p)));
        s.started = true;
    }
    s.sliceYield = false;
    s.slice = 0;
    s.sliceStart = Clock::now();
    swapcontext(&s.caller, &s.ctx);
    if (s.done)
        s.stack.reset();
}

void PalRuntime::schedulerLoop()
{
    // Os scripts rodam com prioridade menor que a interface (o áudio já é tempo real).
    setpriority(PRIO_PROCESS, pid_t(gettid()), 5);
    while (!m_quit) {
        std::vector<std::shared_ptr<ScriptRec>> list;
        {
            std::lock_guard lock(m_mutex);
            for (auto &[id, s] : m_scripts)
                if (!s->done)
                    list.push_back(s);
        }
        bool busy = false;
        for (auto &s : list) {
            if (m_quit)
                break;
            if (s->stopReq && !s->started) {
                s->done = true;
                s->setState(State::Stopped);
                continue;
            }
            const bool run = !s->started || s->stopReq || !s->waitPred || s->waitPred();
            if (!run)
                continue;
            resume(*s);
            busy |= s->sliceYield;
        }
        ++m_rounds;
        std::unique_lock lock(m_mutex);
        // Um script que estourou a fatia volta logo, mas com uma pausa curta.
        m_cv.wait_for(lock, busy ? std::chrono::milliseconds(2) : std::chrono::milliseconds(10));
    }
    // Encerrando: cada corrotina viva desenrola com ScriptAbort.
    std::vector<std::shared_ptr<ScriptRec>> list;
    {
        std::lock_guard lock(m_mutex);
        for (auto &[id, s] : m_scripts)
            if (s->started && !s->done)
                list.push_back(s);
    }
    for (auto &s : list) {
        s->stopReq = true;
        while (!s->done)
            resume(*s);
    }
}

} // namespace brs::pal
