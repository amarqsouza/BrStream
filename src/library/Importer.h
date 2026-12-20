// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — importação e análise em segundo plano (seção 6.2). Nada aqui
// bloqueia a interface: os arquivos são lidos em threads de prioridade baixa e
// o resultado é gravado no banco pela thread principal, em lotes.
#pragma once

#include <QObject>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>

#include "app/MediaProvider.h"

namespace brs {

class Library;

class Importer : public QObject {
    Q_OBJECT
public:
    Importer(Library &lib, MediaProvider &media, QObject *parent = nullptr);
    ~Importer() override;

    // Expande pastas (recursivo, ordem natural) e listas, em arquivos de áudio.
    // Playlists dentro de pastas não são expandidas (seção 8).
    static QStringList expand(const QStringList &paths, int nestDepth = 3, QStringList *warnings = nullptr);

    // Importa para a biblioteca (opcionalmente numa categoria) e analisa.
    void importFiles(const QStringList &files, int64_t categoryId = -1);
    // Só analisa (arquivo avulso fora da biblioteca, modo "transient").
    void analyzeOnly(const QStringList &files, bool urgent = true);
    // Reanalisa as faixas da biblioteca que ainda não foram analisadas.
    void analyzePending(int limit = 500);

    int pending() const { return m_pending.load(); }
    // Testes: espera esvaziar (processando os resultados).
    bool waitForIdle(int timeoutMs);
    void cancelAll();

    // Resultado de cada arquivo (thread principal). trackId = -1 se não entrou na biblioteca.
    std::function<void(const QString &path, int64_t trackId, const TrackInfo &info)> onDone;
    std::function<void(int remaining)> onProgress;

private:
    struct Result {
        QString path;
        int64_t categoryId;
        bool toLibrary;
        TrackInfo info;
    };
    void submit(const QString &path, int64_t categoryId, bool toLibrary, int priority);
    void flushResults();

    Library &m_lib;
    MediaProvider &m_media;
    QThreadPool m_pool;
    QTimer m_flush;
    std::mutex m_mutex;
    std::deque<Result> m_results;
    std::atomic<int> m_pending{0};
    std::atomic<bool> m_cancel{false};
};

} // namespace brs
