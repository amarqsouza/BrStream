// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — PAL: corrotinas (seção 11.1). Todos os scripts rodam numa thread
// de scripts, cada um como corrotina cooperativa (ucontext): as funções de
// espera e o limite de 100 000 instruções por fatia devolvem a vez sem
// bloquear nada. O que mexe no programa roda na thread principal (onMain).
#pragma once

#include <QObject>
#include <QString>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "pal/PalInterpreter.h"

namespace brs::pal {

class PalRuntime;
struct ScriptRec;

// O que um objeto do programa pode pedir à corrotina do script.
class ScriptContext {
public:
    virtual ~ScriptContext() = default;
    virtual int id() const = 0;
    // Suspende até `ready()` dar verdadeiro (checado na thread de scripts, ~100x/s).
    virtual void waitUntil(Interpreter &in, std::function<bool()> ready) = 0;
    // Roda `fn` na thread principal e espera o resultado.
    virtual Value onMain(Interpreter &in, std::function<Value()> fn) = 0;
    virtual void setLoop(bool on) = 0;
    virtual bool loop() const = 0;
    virtual void setLocked(bool on) = 0;
};

// Nomes globais do programa (PAL, Player1, Cat…), resolvidos pela ligação com a estação.
using GlobalResolver =
    std::function<bool(Interpreter &, ScriptContext &, const QString &key, const std::vector<Value> *args, Value &out)>;

class PalRuntime : public QObject {
    Q_OBJECT
public:
    enum class State { Stopped, Running, Waiting, Finished, Error };
    Q_ENUM(State)

    static constexpr uint64_t kSlice = 100000;          // instruções por fatia
    static constexpr uint64_t kLockedSlice = 10000000;  // com LockExecution
    static constexpr std::chrono::milliseconds kSliceTime{10}; // e no máximo 10 ms por fatia
    // Só reserva de endereços: a memória é usada conforme a pilha cresce. 200 chamadas
    // com muitos blocos aninhados passam de 3 MB em Release e de 20 MB em Debug.
    static constexpr size_t kStackBytes = 32 * 1024 * 1024;
    static constexpr size_t kStackMargin = 512 * 1024; // abaixo disso, o script para com erro

    explicit PalRuntime(QObject *parent = nullptr);
    ~PalRuntime() override;

    void setResolver(GlobalResolver r);

    // Compila e começa. Devolve o id (>0) ou 0 com o erro de sintaxe em `err`.
    int start(const QString &name, const QString &source, ScriptError *err = nullptr);
    void stop(int id);
    void stopAll();
    State state(int id) const;
    QString errorText(int id) const; // "linha:coluna mensagem"
    std::vector<int> ids() const;
    uint64_t totalSteps(int id) const;
    // Para os testes: quantas fatias o escalonador já rodou.
    uint64_t rounds() const { return m_rounds.load(); }

Q_SIGNALS:
    void output(int id, const QString &line);
    void stateChanged(int id, brs::pal::PalRuntime::State state, const QString &message);

private:
    friend struct ScriptRec;
    void schedulerLoop();
    void resume(ScriptRec &s);
    void post(std::function<void()> fn);

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::map<int, std::shared_ptr<ScriptRec>> m_scripts;
    int m_nextId = 1;
    GlobalResolver m_resolver;
    std::atomic<bool> m_quit{false};
    std::atomic<uint64_t> m_rounds{0};
    QObject *m_mainCtx = nullptr; // recebe as chamadas para a thread principal
    std::thread m_thread;
};

} // namespace brs::pal
