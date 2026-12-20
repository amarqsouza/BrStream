// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — fila de um player e alimentação dos seus decks internos.
//
// Roda na thread de controle (interface/automação). Mantém a próxima faixa da
// fila pré-carregada no deck livre, para o motor emendar sozinho no ponto de
// fade_out com precisão de amostra, mesmo com a interface ocupada.
#pragma once

#include <QString>
#include <QTime>

#include <cstdint>
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "decode/AudioDecoder.h"
#include "engine/EngineTypes.h"

namespace brs {

class AudioEngine;
class TrackStream;

struct QueueEntry {
    enum class Kind : uint8_t { Track, Separator };

    uint64_t id = 0;
    Kind kind = Kind::Track;
    QString path;
    QString title;  // no separador: o rótulo ("12:00 — Hora certa")
    QString artist;
    QString album;
    QString category;
    int64_t trackId = -1;  // id na biblioteca, se houver
    int64_t durationMs = -1;
    int64_t cueInMs = 0;
    int64_t introMs = 0;
    int64_t fadeOutMs = -1; // -1 = cue_out menos o crossfade
    int64_t cueOutMs = -1;  // -1 = fim do arquivo
    bool noFade = false;
    bool locked = false;    // a automação não remove
    bool missing = false;   // arquivo não encontrado: pulado na hora de tocar
    bool analyzed = false;
    float gain = 1.0f;      // normalização (seção 5.7)
    QTime scheduled;        // separador: horário marcado (inválido = sem horário)
    QString addedBy;        // "user", "auto", "script", "drop", "event"
    DecoderFactory decoder; // se vazio, usa a fábrica de arquivos do QueueManager

    bool isSeparator() const { return kind == Kind::Separator; }
    QString displayName() const;
    // Duração útil (cue_in → cue_out), -1 se desconhecida.
    int64_t playMs() const;
};

enum class LoopMode : uint8_t { Off = 0, Track = 1, Queue = 2 };
enum class QueueEndAction : uint8_t { Stop = 0, ContinueOther = 1, Restart = 2, LoadPlaylist = 3 };

class QueueManager {
public:
    using FileDecoderFactory = std::function<std::unique_ptr<AudioDecoder>(const QString &path)>;

    QueueManager(AudioEngine &engine, int player, FileDecoderFactory factory);
    ~QueueManager();

    QueueManager(const QueueManager &) = delete;
    QueueManager &operator=(const QueueManager &) = delete;

    int player() const { return m_player; }
    void setDecoderFactory(FileDecoderFactory f) { m_factory = std::move(f); }

    // ---- Fila (itens que ainda vão tocar; a primeira faixa pode já estar no deck) ----
    const std::vector<QueueEntry> &entries() const { return m_queue; }
    int indexOf(uint64_t id) const;
    const QueueEntry *entry(uint64_t id) const;

    // Operações do usuário (entram no desfazer). pos < 0 = fim.
    uint64_t append(QueueEntry e);
    uint64_t insert(int pos, QueueEntry e);
    std::vector<uint64_t> insertMany(int pos, std::vector<QueueEntry> entries);
    bool remove(uint64_t id);
    int removeMany(const std::vector<uint64_t> &ids);
    bool move(uint64_t id, int newPos);
    // Move vários itens juntos, mantendo a ordem entre eles. `row` é a linha de
    // destino na lista atual (antes da remoção), como numa soltura de arrasto.
    bool moveMany(const std::vector<uint64_t> &ids, int row);
    void clear(bool keepLocked = false);
    void shuffle(uint32_t seed);
    bool setLocked(uint64_t id, bool locked);

    // Desfazer/refazer (seção 7.1): pelo menos 50 passos.
    bool canUndo() const { return !m_undo.empty(); }
    bool canRedo() const { return !m_redo.empty(); }
    bool undo();
    bool redo();
    void setUndoLimit(size_t n) { m_undoLimit = n; }

    // Operações da automação (não entram no desfazer).
    uint64_t autoAppend(QueueEntry e);
    // Atualiza um item que ainda não foi carregado (ex.: resultado da análise).
    bool update(uint64_t id, const std::function<void(QueueEntry &)> &fn);

    // O item já está carregado num deck, pronto para entrar.
    bool isLoaded(uint64_t id) const;
    // Não pode sair do lugar: travado pelo usuário, ou carregado com a transição iminente.
    bool isPinned(uint64_t id) const;
    void setTransitionImminent(bool on) { m_transitionImminent = on; }

    // A faixa no ar neste player (a última que começou), se houver.
    const QueueEntry *current() const { return m_current ? &*m_current : nullptr; }
    bool isPlaying() const { return m_playing; }
    // Quantas faixas (não separadores) ainda vão tocar.
    int pendingTracks() const;

    // ---- Comportamento do player (seção 5.4) ----
    LoopMode loopMode() const { return m_loop; }
    void setLoopMode(LoopMode m);
    QueueEndAction endAction() const { return m_endAction; }
    void setEndAction(QueueEndAction a, const QString &playlist = {})
    {
        m_endAction = a;
        m_endPlaylist = playlist;
    }
    QString endPlaylist() const { return m_endPlaylist; }

    // ---- Transporte ----
    void play();
    void pause();
    // fadeMs > 0: encerra com fade longo (passagem entre players).
    void stop(int fadeMs = 0);
    // cut = interromper sem crossfade (evento "tocar já, interrompendo").
    void next(bool cut = false);
    // Busca na faixa no ar (ms no arquivo), tocando ou em pausa: clicar ou arrastar
    // na forma de onda. Falso se não há faixa no ar.
    bool seek(int64_t fileMs);
    bool seekInProgress() const { return m_seek.has_value(); }

    // ---- Ligação com o motor (chamado pelo Playout) ----
    void tick();
    void handleEvent(const EngineEvent &ev);

    // Pré-carga bloqueante (testes e simulação offline): o tick espera o pré-buffer.
    void setBlockingPreload(bool on) { m_blockingPreload = on; }
    void setPrebufferSeconds(double s) { m_prebufferSeconds = s; }
    void setBufferSeconds(double s) { m_bufferSeconds = s; }

    // ---- Avisos ----
    std::function<void(const QueueEntry &)> onTrackStarted;
    std::function<void(const QueueEntry &, bool error)> onTrackEnded;
    std::function<void(const QueueEntry &, const QString &error)> onTrackFailed;
    std::function<void()> onQueueChanged;
    std::function<void()> onIdle;
    // O player começou a tocar depois de parado.
    std::function<void()> onPlayerStarted;
    // A última faixa da fila começou: nada mais para pré-carregar.
    std::function<void()> onQueueDrained;

    static uint64_t newId();

private:
    struct DeckSlot {
        bool busy = false;    // LoadDeck enviado e ainda não liberado
        bool started = false; // já tocou (TrackStarted)
        uint64_t token = 0;
        std::unique_ptr<TrackStream> stream;
        QueueEntry entry;
    };
    struct Pending {
        std::unique_ptr<TrackStream> stream;
        QueueEntry entry;
        int deck = -1;
    };
    struct Placed {
        int index;
        QueueEntry entry;
    };
    struct UndoRecord {
        enum class Kind { Insert, Remove, Move } kind;
        std::vector<Placed> before; // posições antes da operação
        std::vector<Placed> after;  // posições depois
    };

    void preload();
    void tickPreload();
    bool startSeek(int64_t fileMs);
    void tickSeek();
    void postNext(bool cut);
    bool finishPending();
    void reconcile();
    void changed();
    int freeDeck() const;
    const QueueEntry *frontTrack() const;
    void pushUndo(UndoRecord r);
    void applyRemove(const std::vector<Placed> &items);
    void applyInsert(const std::vector<Placed> &items);
    std::vector<Placed> placedOf(const std::vector<uint64_t> &ids) const;
    void consumeUpTo(uint64_t id);

    AudioEngine &m_engine;
    const int m_player;
    FileDecoderFactory m_factory;
    std::vector<QueueEntry> m_queue;
    DeckSlot m_decks[kDecksPerPlayer];
    std::optional<Pending> m_pending;
    std::optional<QueueEntry> m_current;
    std::deque<UndoRecord> m_undo;
    std::deque<UndoRecord> m_redo;
    size_t m_undoLimit = 100;
    std::set<uint64_t> m_started; // ids que já tocaram (não voltam no desfazer)
    LoopMode m_loop = LoopMode::Off;
    QueueEndAction m_endAction = QueueEndAction::Stop;
    QString m_endPlaylist;
    bool m_wantPlay = false;
    bool m_playing = false;
    struct PendingNext {
        bool cut = false;
        std::chrono::steady_clock::time_point since;
    };
    std::optional<PendingNext> m_nextPending; // "Próxima" esperando a faixa seguinte carregar
    struct PendingSeek {
        std::unique_ptr<TrackStream> stream; // o stream novo, já na posição pedida
        int deck = -1;
        uint64_t token = 0;
        int64_t posFrames = 0;
        bool posted = false; // SeekDeck enviado; espera o StreamSwapped
    };
    std::optional<PendingSeek> m_seek;
    std::optional<int64_t> m_seekQueued; // pedido feito com outro a caminho (vale o último)
    std::vector<std::unique_ptr<TrackStream>> m_orphans;
    bool m_transitionImminent = false;
    bool m_blockingPreload = false;
    double m_prebufferSeconds = 3.0;
    double m_bufferSeconds = 15.0;
};

} // namespace brs
