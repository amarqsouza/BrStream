// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automation/QueueManager.h"

#include <QFileInfo>

#include <algorithm>
#include <atomic>
#include <random>

#include "decode/TrackStream.h"
#include "engine/AudioEngine.h"

namespace brs {

QString QueueEntry::displayName() const
{
    if (!artist.isEmpty() && !title.isEmpty())
        return artist + QStringLiteral(" - ") + title;
    if (!title.isEmpty())
        return title;
    return QFileInfo(path).completeBaseName();
}

int64_t QueueEntry::playMs() const
{
    if (isSeparator())
        return 0;
    const int64_t end = cueOutMs >= 0 ? cueOutMs : durationMs;
    return end >= 0 ? std::max<int64_t>(0, end - cueInMs) : -1;
}

uint64_t QueueManager::newId()
{
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1);
}

QueueManager::QueueManager(AudioEngine &engine, int player, FileDecoderFactory factory)
    : m_engine(engine), m_player(player), m_factory(std::move(factory))
{
}

QueueManager::~QueueManager() = default;

// ---- Consulta -------------------------------------------------------------

int QueueManager::indexOf(uint64_t id) const
{
    for (size_t i = 0; i < m_queue.size(); ++i)
        if (m_queue[i].id == id)
            return int(i);
    return -1;
}

const QueueEntry *QueueManager::entry(uint64_t id) const
{
    const int i = indexOf(id);
    return i >= 0 ? &m_queue[size_t(i)] : nullptr;
}

const QueueEntry *QueueManager::frontTrack() const
{
    for (const auto &e : m_queue)
        if (!e.isSeparator())
            return &e;
    return nullptr;
}

int QueueManager::pendingTracks() const
{
    int n = 0;
    for (const auto &e : m_queue)
        n += !e.isSeparator();
    return n;
}

bool QueueManager::isLoaded(uint64_t id) const
{
    for (const auto &d : m_decks)
        if (d.busy && !d.started && d.token == id)
            return true;
    return false;
}

bool QueueManager::isPinned(uint64_t id) const { return m_transitionImminent && isLoaded(id); }

void QueueManager::changed()
{
    if (onQueueChanged)
        onQueueChanged();
}

// ---- Operações do usuário -----------------------------------------------------

uint64_t QueueManager::append(QueueEntry e) { return insert(-1, std::move(e)); }

uint64_t QueueManager::insert(int pos, QueueEntry e)
{
    std::vector<QueueEntry> one;
    one.push_back(std::move(e));
    const auto ids = insertMany(pos, std::move(one));
    return ids.empty() ? 0 : ids.front();
}

std::vector<uint64_t> QueueManager::insertMany(int pos, std::vector<QueueEntry> entries)
{
    std::vector<uint64_t> ids;
    if (entries.empty())
        return ids;
    if (pos < 0 || pos > int(m_queue.size()))
        pos = int(m_queue.size());
    // Nada entra antes de uma faixa que já está entrando no ar.
    if (const QueueEntry *front = frontTrack(); front && isPinned(front->id))
        pos = std::max(pos, indexOf(front->id) + 1);
    UndoRecord rec{UndoRecord::Kind::Insert, {}, {}};
    int at = pos;
    for (auto &e : entries) {
        if (e.id == 0)
            e.id = newId();
        ids.push_back(e.id);
        rec.after.push_back({at, e});
        m_queue.insert(m_queue.begin() + at, std::move(e));
        ++at;
    }
    pushUndo(std::move(rec));
    reconcile();
    changed();
    return ids;
}

std::vector<QueueManager::Placed> QueueManager::placedOf(const std::vector<uint64_t> &ids) const
{
    std::vector<Placed> out;
    for (uint64_t id : ids) {
        const int i = indexOf(id);
        if (i >= 0)
            out.push_back({i, m_queue[size_t(i)]});
    }
    std::sort(out.begin(), out.end(), [](const Placed &a, const Placed &b) { return a.index < b.index; });
    return out;
}

bool QueueManager::remove(uint64_t id) { return removeMany({id}) == 1; }

int QueueManager::removeMany(const std::vector<uint64_t> &ids)
{
    std::vector<uint64_t> allowed;
    for (uint64_t id : ids)
        if (!isPinned(id))
            allowed.push_back(id);
    std::vector<Placed> before = placedOf(allowed);
    if (before.empty())
        return 0;
    applyRemove(before);
    const int n = int(before.size());
    pushUndo({UndoRecord::Kind::Remove, std::move(before), {}});
    reconcile();
    changed();
    return n;
}

bool QueueManager::move(uint64_t id, int newPos)
{
    const int from = indexOf(id);
    if (from < 0)
        return false;
    // newPos é a posição final; moveMany recebe a linha de soltura.
    return moveMany({id}, newPos > from ? newPos + 1 : newPos);
}

bool QueueManager::moveMany(const std::vector<uint64_t> &ids, int row)
{
    std::vector<uint64_t> allowed;
    for (uint64_t id : ids)
        if (!isPinned(id))
            allowed.push_back(id);
    std::vector<Placed> before = placedOf(allowed);
    if (before.empty())
        return false;
    row = std::clamp(row, 0, int(m_queue.size()));
    int target = row;
    for (const auto &p : before)
        if (p.index < row)
            --target;
    applyRemove(before);
    if (const QueueEntry *front = frontTrack(); front && isPinned(front->id))
        target = std::max(target, indexOf(front->id) + 1);
    target = std::clamp(target, 0, int(m_queue.size()));
    std::vector<Placed> after;
    for (size_t k = 0; k < before.size(); ++k)
        after.push_back({target + int(k), before[k].entry});
    applyInsert(after);
    bool same = true;
    for (size_t k = 0; k < before.size(); ++k)
        same &= before[k].index == after[k].index;
    if (!same)
        pushUndo({UndoRecord::Kind::Move, std::move(before), std::move(after)});
    reconcile();
    changed();
    return !same;
}

void QueueManager::clear(bool keepLocked)
{
    std::vector<uint64_t> ids;
    for (const auto &e : m_queue)
        if (!(keepLocked && e.locked))
            ids.push_back(e.id);
    removeMany(ids);
}

void QueueManager::shuffle(uint32_t seed)
{
    std::vector<uint64_t> ids;
    for (const auto &e : m_queue)
        if (!isPinned(e.id) && !e.isSeparator())
            ids.push_back(e.id);
    if (ids.size() < 2)
        return;
    std::vector<Placed> before = placedOf(ids);
    std::vector<int> slots;
    for (const auto &p : before)
        slots.push_back(p.index);
    std::vector<QueueEntry> items;
    for (const auto &p : before)
        items.push_back(p.entry);
    std::mt19937 rng(seed);
    std::shuffle(items.begin(), items.end(), rng);
    std::vector<Placed> after;
    for (size_t k = 0; k < items.size(); ++k) {
        m_queue[size_t(slots[k])] = items[k];
        after.push_back({slots[k], items[k]});
    }
    std::sort(after.begin(), after.end(), [](const Placed &a, const Placed &b) { return a.index < b.index; });
    pushUndo({UndoRecord::Kind::Move, std::move(before), std::move(after)});
    reconcile();
    changed();
}

bool QueueManager::setLocked(uint64_t id, bool locked)
{
    const int i = indexOf(id);
    if (i < 0)
        return false;
    m_queue[size_t(i)].locked = locked;
    changed();
    return true;
}

// ---- Desfazer / refazer ---------------------------------------------------------

void QueueManager::pushUndo(UndoRecord r)
{
    m_undo.push_back(std::move(r));
    while (m_undo.size() > m_undoLimit)
        m_undo.pop_front();
    m_redo.clear();
}

void QueueManager::applyRemove(const std::vector<Placed> &items)
{
    for (const auto &p : items) {
        const int i = indexOf(p.entry.id);
        if (i >= 0)
            m_queue.erase(m_queue.begin() + i);
    }
}

void QueueManager::applyInsert(const std::vector<Placed> &items)
{
    // Em ordem crescente de posição: cada um cai onde estava.
    for (const auto &p : items) {
        if (m_started.count(p.entry.id) || indexOf(p.entry.id) >= 0)
            continue; // já tocou (ou já está na fila)
        const int at = std::clamp(p.index, 0, int(m_queue.size()));
        m_queue.insert(m_queue.begin() + at, p.entry);
    }
}

bool QueueManager::undo()
{
    if (m_undo.empty())
        return false;
    UndoRecord r = std::move(m_undo.back());
    m_undo.pop_back();
    switch (r.kind) {
    case UndoRecord::Kind::Insert:
        applyRemove(r.after);
        break;
    case UndoRecord::Kind::Remove:
        applyInsert(r.before);
        break;
    case UndoRecord::Kind::Move:
        applyRemove(r.after);
        applyInsert(r.before);
        break;
    }
    m_redo.push_back(std::move(r));
    reconcile();
    changed();
    return true;
}

bool QueueManager::redo()
{
    if (m_redo.empty())
        return false;
    UndoRecord r = std::move(m_redo.back());
    m_redo.pop_back();
    switch (r.kind) {
    case UndoRecord::Kind::Insert:
        applyInsert(r.after);
        break;
    case UndoRecord::Kind::Remove:
        applyRemove(r.before);
        break;
    case UndoRecord::Kind::Move:
        applyRemove(r.before);
        applyInsert(r.after);
        break;
    }
    m_undo.push_back(std::move(r));
    reconcile();
    changed();
    return true;
}

// ---- Automação ------------------------------------------------------------------

uint64_t QueueManager::autoAppend(QueueEntry e)
{
    if (e.id == 0)
        e.id = newId();
    const uint64_t id = e.id;
    m_queue.push_back(std::move(e));
    reconcile();
    changed();
    return id;
}

bool QueueManager::update(uint64_t id, const std::function<void(QueueEntry &)> &fn)
{
    if (isLoaded(id) || (m_pending && m_pending->entry.id == id))
        return false; // já no deck: os pontos novos valem na próxima vez
    const int i = indexOf(id);
    if (i < 0)
        return false;
    fn(m_queue[size_t(i)]);
    changed();
    return true;
}

// Garante que só a primeira faixa da fila fique pré-carregada.
void QueueManager::reconcile()
{
    const QueueEntry *f = frontTrack();
    const uint64_t front = f ? f->id : 0;
    if (m_pending && m_pending->entry.id != front)
        m_pending.reset();
    for (int d = 0; d < kDecksPerPlayer; ++d) {
        DeckSlot &slot = m_decks[d];
        if (slot.busy && !slot.started && slot.token != front) {
            Command cmd;
            cmd.type = CommandType::UnloadDeck;
            cmd.player = uint8_t(m_player);
            cmd.deck = uint8_t(d);
            m_engine.post(cmd);
            // O deck só fica livre quando o motor confirmar (DeckReleased).
            slot.started = true; // não conta mais como "carregado"
        }
    }
}

void QueueManager::setLoopMode(LoopMode m)
{
    if (m == m_loop)
        return;
    // Tira as cópias de loop de faixa que ainda não entraram.
    if (m_loop == LoopMode::Track) {
        std::vector<uint64_t> copies;
        for (const auto &e : m_queue)
            if (e.addedBy == QLatin1String("loop") && !isPinned(e.id))
                copies.push_back(e.id);
        for (uint64_t id : copies) {
            const int i = indexOf(id);
            if (i >= 0)
                m_queue.erase(m_queue.begin() + i);
        }
    }
    m_loop = m;
    if (m_current && m_playing) {
        QueueEntry copy = *m_current;
        copy.id = newId();
        copy.addedBy = QStringLiteral("loop");
        if (m == LoopMode::Track)
            m_queue.insert(m_queue.begin(), std::move(copy));
        else if (m == LoopMode::Queue)
            m_queue.push_back(std::move(copy));
    }
    reconcile();
    changed();
}

// ---- Transporte -----------------------------------------------------------

void QueueManager::play()
{
    m_wantPlay = true;
    Command cmd;
    cmd.type = CommandType::Play;
    cmd.player = uint8_t(m_player);
    m_engine.post(cmd);
}

void QueueManager::pause()
{
    Command cmd;
    cmd.type = CommandType::Pause;
    cmd.player = uint8_t(m_player);
    m_engine.post(cmd);
}

void QueueManager::stop(int fadeMs)
{
    m_wantPlay = false;
    m_nextPending.reset();
    Command cmd;
    cmd.type = CommandType::Stop;
    cmd.player = uint8_t(m_player);
    cmd.a = int64_t(std::max(0, fadeMs)) * m_engine.sampleRate() / 1000;
    m_engine.post(cmd);
}

void QueueManager::next(bool cut)
{
    // Com uma próxima faixa na fila que ainda não está no deck livre (no meio de
    // um crossfade ou ainda carregando), o "Próxima" espera por ela: mandar já
    // faria o motor só encerrar a atual, e o player pararia.
    if (m_playing) {
        const QueueEntry *front = frontTrack();
        if (front && !isLoaded(front->id)) {
            m_nextPending = PendingNext{cut, std::chrono::steady_clock::now()};
            return;
        }
    }
    postNext(cut);
}

void QueueManager::postNext(bool cut)
{
    m_nextPending.reset();
    Command cmd;
    cmd.type = CommandType::Next;
    cmd.player = uint8_t(m_player);
    cmd.flag = cut;
    m_engine.post(cmd);
}

// ---- Pré-carga --------------------------------------------------------------

int QueueManager::freeDeck() const
{
    for (int d = 0; d < kDecksPerPlayer; ++d)
        if (!m_decks[d].busy)
            return d;
    return -1;
}

bool QueueManager::seek(int64_t fileMs)
{
    if (m_seek && m_seek->posted) {
        m_seekQueued = fileMs; // a troca anterior ainda está no motor
        return true;
    }
    return startSeek(fileMs);
}

bool QueueManager::startSeek(int64_t fileMs)
{
    if (!m_current)
        return false;
    int d = -1;
    for (int i = 0; i < kDecksPerPlayer; ++i)
        if (m_decks[i].busy && m_decks[i].started && m_decks[i].entry.id == m_current->id && m_decks[i].stream)
            d = i;
    if (d < 0)
        return false;
    const DeckSlot &slot = m_decks[d];
    const QueueEntry &e = slot.entry;
    const int64_t endMs = e.cueOutMs >= 0 ? e.cueOutMs : slot.stream->durationMs();
    const int64_t lo = std::max<int64_t>(0, e.cueInMs);
    const int64_t hi = endMs > lo ? std::max(lo, endMs - 300) : lo;
    const int64_t ms = std::clamp(fileMs, lo, hi);
    std::unique_ptr<AudioDecoder> decoder = e.decoder ? e.decoder() : (m_factory ? m_factory(e.path) : nullptr);
    if (!decoder)
        return false;
    auto stream = std::make_unique<TrackStream>(std::move(decoder), m_engine.sampleRate(), m_bufferSeconds);
    stream->start(ms, e.cueOutMs);
    const int64_t pos = (ms - lo) * m_engine.sampleRate() / 1000;
    m_seek = PendingSeek{std::move(stream), d, slot.token, pos, false};
    if (m_blockingPreload)
        m_seek->stream->waitPrebuffer(0.25, 30000);
    tickSeek();
    return true;
}

// Manda a troca quando o stream novo já tem um pouco decodificado (sem buraco).
void QueueManager::tickSeek()
{
    if (!m_seek || m_seek->posted)
        return;
    TrackStream &st = *m_seek->stream;
    if (st.failed()) {
        m_seek.reset();
        return;
    }
    if (!st.prebuffered(0.25) && !st.decodeDone())
        return;
    Command cmd;
    cmd.type = CommandType::SeekDeck;
    cmd.player = uint8_t(m_player);
    cmd.deck = uint8_t(m_seek->deck);
    cmd.token = m_seek->token;
    cmd.stream = m_seek->stream.get();
    cmd.a = m_seek->posFrames;
    if (m_engine.post(cmd))
        m_seek->posted = true;
}

void QueueManager::tick()
{
    tickPreload();
    tickSeek();
    if (!m_nextPending)
        return;
    if (!m_playing) {
        m_nextPending.reset();
        return;
    }
    const QueueEntry *front = frontTrack();
    // Pronta (ou a fila esvaziou, ou a carga travou por 10 s): manda o "Próxima".
    if (!front || isLoaded(front->id) || std::chrono::steady_clock::now() - m_nextPending->since > std::chrono::seconds(10))
        postNext(m_nextPending->cut);
}

void QueueManager::tickPreload()
{
    // Até duas rodadas: termina uma pré-carga e já começa a seguinte, se couber.
    for (int round = 0; round < 2; ++round) {
        if (m_pending && !finishPending())
            return;
        const QueueEntry *front = frontTrack();
        if (!front || isLoaded(front->id))
            return;
        preload();
        if (!m_pending)
            return;
    }
}

void QueueManager::preload()
{
    for (;;) {
        const QueueEntry *front = frontTrack();
        if (!front)
            return;
        const int d = freeDeck();
        if (d < 0)
            return;
        QueueEntry entry = *front;
        std::unique_ptr<AudioDecoder> decoder;
        QString why;
        if (entry.missing) {
            why = QStringLiteral("not found");
        } else {
            decoder = entry.decoder ? entry.decoder() : (m_factory ? m_factory(entry.path) : nullptr);
            if (!decoder)
                why = QStringLiteral("unsupported");
        }
        if (!decoder) {
            // Pulado na hora de tocar (seção 7.5); os separadores antes dele saem junto.
            consumeUpTo(entry.id);
            if (onTrackFailed)
                onTrackFailed(entry, why);
            changed();
            continue;
        }
        auto stream = std::make_unique<TrackStream>(std::move(decoder), m_engine.sampleRate(), m_bufferSeconds);
        stream->start(entry.cueInMs, entry.cueOutMs);
        m_pending = Pending{std::move(stream), std::move(entry), d};
        if (m_blockingPreload)
            m_pending->stream->waitPrebuffer(m_prebufferSeconds, 30000);
        return;
    }
}

// Remove da fila o item `id` e os separadores antes dele.
void QueueManager::consumeUpTo(uint64_t id)
{
    const int i = indexOf(id);
    if (i < 0)
        return;
    int first = i;
    while (first > 0 && m_queue[size_t(first - 1)].isSeparator())
        --first;
    m_queue.erase(m_queue.begin() + first, m_queue.begin() + i + 1);
}

// Envia a pré-carga ao motor quando o pré-buffer estiver pronto.
bool QueueManager::finishPending()
{
    Pending &pend = *m_pending;
    TrackStream &stream = *pend.stream;
    if (stream.failed()) {
        const QueueEntry entry = pend.entry;
        const QString err = stream.errorString();
        m_pending.reset();
        consumeUpTo(entry.id);
        if (onTrackFailed)
            onTrackFailed(entry, err);
        changed();
        return true;
    }
    if (!stream.prebuffered(m_prebufferSeconds))
        return false;

    const int sr = m_engine.sampleRate();
    const QueueEntry &e = pend.entry;
    const int64_t endMs = e.cueOutMs >= 0 ? e.cueOutMs : stream.durationMs();
    int64_t lengthFrames = 0; // 0 = desconhecido
    if (endMs > e.cueInMs)
        lengthFrames = (endMs - e.cueInMs) * sr / 1000;
    int64_t fadeAt = -1;
    if (e.fadeOutMs >= 0)
        fadeAt = std::max<int64_t>(0, e.fadeOutMs - e.cueInMs) * sr / 1000;
    const int64_t intro = e.introMs > e.cueInMs ? (e.introMs - e.cueInMs) * sr / 1000 : 0;

    Command cmd;
    cmd.type = CommandType::LoadDeck;
    cmd.player = uint8_t(m_player);
    cmd.deck = uint8_t(pend.deck);
    cmd.stream = pend.stream.get();
    cmd.token = e.id;
    cmd.a = lengthFrames;
    cmd.b = fadeAt;
    cmd.c = intro;
    cmd.flag = e.noFade;
    cmd.value = e.gain > 0.0f ? e.gain : 1.0f;
    if (!m_engine.post(cmd))
        return false; // fila de comandos cheia: tenta no próximo tick

    DeckSlot &slot = m_decks[pend.deck];
    slot.busy = true;
    slot.started = false;
    slot.token = e.id;
    slot.entry = e;
    if (slot.entry.durationMs < 0)
        slot.entry.durationMs = stream.durationMs();
    slot.stream = std::move(pend.stream);
    m_pending.reset();

    // O usuário pediu play antes de a faixa estar pronta.
    if (m_wantPlay && !m_playing) {
        Command play;
        play.type = CommandType::Play;
        play.player = uint8_t(m_player);
        m_engine.post(play);
    }
    return true;
}

// ---- Eventos do motor -------------------------------------------------------

void QueueManager::handleEvent(const EngineEvent &ev)
{
    if (ev.player != m_player)
        return;
    const int d = std::min<int>(ev.deck, kDecksPerPlayer - 1);
    DeckSlot &slot = m_decks[d];
    switch (ev.type) {
    case EventType::TrackStarted: {
        if (!slot.busy || slot.token != ev.token)
            break;
        slot.started = true;
        const bool wasPlaying = m_playing;
        m_playing = true;
        m_current = slot.entry;
        m_started.insert(ev.token);
        consumeUpTo(ev.token);
        // Loop de faixa: a mesma faixa volta já como a próxima, com o mesmo crossfade.
        // Loop de fila: ela volta para o fim.
        if (m_loop != LoopMode::Off) {
            QueueEntry copy = slot.entry;
            copy.id = newId();
            copy.addedBy = QStringLiteral("loop");
            if (m_loop == LoopMode::Track)
                m_queue.insert(m_queue.begin(), std::move(copy));
            else
                m_queue.push_back(std::move(copy));
        }
        if (!wasPlaying && onPlayerStarted)
            onPlayerStarted();
        if (onTrackStarted)
            onTrackStarted(slot.entry);
        if (pendingTracks() == 0 && onQueueDrained)
            onQueueDrained();
        changed();
        break;
    }
    case EventType::TrackEnded:
        if (slot.token == ev.token && onTrackEnded)
            onTrackEnded(slot.entry, ev.value > 0.0f);
        break;
    case EventType::StreamSwapped:
        if (m_seek && m_seek->posted) {
            if (ev.value > 0.5f) {
                if (slot.stream.get() == ev.stream)
                    slot.stream = std::move(m_seek->stream); // o antigo sai daqui; o motor já não o usa
                else // não deveria acontecer: o motor usa o novo; guarda até ele liberar
                    m_orphans.push_back(std::move(m_seek->stream));
            }
            m_seek.reset(); // recusada: o stream novo some
            if (m_seekQueued) {
                const int64_t again = *m_seekQueued;
                m_seekQueued.reset();
                startSeek(again);
            }
        }
        break;
    case EventType::DeckReleased:
        for (auto it = m_orphans.begin(); it != m_orphans.end(); ++it)
            if (it->get() == ev.stream) {
                m_orphans.erase(it);
                break;
            }
        if (slot.stream.get() == ev.stream) {
            slot.stream.reset();
            slot.busy = false;
            slot.started = false;
            slot.token = 0;
        }
        break;
    case EventType::PlayerIdle:
        m_playing = false;
        m_wantPlay = false;
        m_current.reset();
        if (onIdle)
            onIdle();
        break;
    default:
        break;
    }
}

} // namespace brs
