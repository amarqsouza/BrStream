// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — scripts PAL ligados à estação (seções 11.3 e 13.2): os objetos
// PAL, Player1/2, AutoPlayer, OtherPlayer, Queue, Cat[], Mixer, Encoders e
// AutoDJ; a lista de scripts (tabela script + arquivos .pal) e o início
// automático com o programa.
#pragma once

#include <QObject>

#include <array>
#include <atomic>
#include <map>

#include "library/Library.h"
#include "pal/PalRuntime.h"

namespace brs {

class Station;

class ScriptHost : public QObject {
    Q_OBJECT
public:
    using Record = Library::ScriptRecord;

    explicit ScriptHost(Station &station, QObject *parent = nullptr);
    ~ScriptHost() override;

    pal::PalRuntime &runtime() { return *m_rt; }
    QString scriptsDir() const;

    // Lista de scripts (seção 13.2).
    std::vector<Record> scripts() const;
    int64_t save(Record &r);
    bool remove(int64_t id);

    // Roda um script da lista, um arquivo ou um texto. Devolve o id da execução (0 = erro).
    int run(int64_t scriptId, QString *error = nullptr);
    int runFile(const QString &path, QString *error = nullptr);
    int runSource(const QString &name, const QString &source, QString *error = nullptr);
    void stop(int64_t scriptId);
    bool running(int64_t scriptId) const;
    int runId(int64_t scriptId) const; // execução atual (0 = nenhuma)
    void startAutostart();
    void stopAll() { m_rt->stopAll(); }

    // Estado lido pelas funções de espera (atualizado na thread principal).
    int64_t playCount() const { return m_playCount.load(); }
    int queueCount(int p) const { return m_queueCount[size_t(p)].load(); }
    int autoPlayer() const { return m_autoPlayer.load(); }
    // Atualiza as contagens acima (thread principal).
    void refreshCounts();

Q_SIGNALS:
    void output(const QString &script, const QString &line);
    void scriptStateChanged(int64_t scriptId, pal::PalRuntime::State state, const QString &message);

private:
    bool resolve(pal::Interpreter &in, pal::ScriptContext &ctx, const QString &key, const std::vector<pal::Value> *args,
                 pal::Value &out);

    Station &m_station;
    std::unique_ptr<pal::PalRuntime> m_rt;
    std::map<int, QString> m_runName;      // execução → nome
    std::map<int64_t, int> m_runOfScript;  // script → execução atual
    std::atomic<int64_t> m_playCount{0};
    std::array<std::atomic<int>, 2> m_queueCount{};
    std::atomic<int> m_autoPlayer{0};
};

} // namespace brs
