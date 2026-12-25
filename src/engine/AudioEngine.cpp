// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/AudioEngine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

#include "decode/TrackStream.h"
#include "engine/RtGuard.h"

namespace brs {

const char *deckStateName(DeckState s)
{
    switch (s) {
    case DeckState::Empty: return "Empty";
    case DeckState::Ready: return "Ready";
    case DeckState::Playing: return "Playing";
    case DeckState::Paused: return "Paused";
    case DeckState::Fading: return "Fading";
    case DeckState::Ended: return "Ended";
    }
    return "?";
}

namespace {
constexpr float kSilenceThreshold = 0.001f; // -60 dBFS
} // namespace

AudioEngine::AudioEngine()
{
    for (auto &f : m_fader)
        f.reset(1.0f);
    for (auto &g : m_xfGain)
        g.reset(1.0f);
    m_master.reset(1.0f);
    for (auto &row : m_route)
        for (auto &r : row)
            r.reset(0.0f);
    // Saídas padrão (seção 5.3.1). O mic sai só no streaming (uso "estúdio").
    applyOutput(int(Source::Player1), OutputMode::MainStream, -1, 0);
    applyOutput(int(Source::Player2), OutputMode::MainStream, -1, 0);
    applyOutput(int(Source::Sfx), OutputMode::MainStream, -1, 0);
    applyOutput(int(Source::Mic), OutputMode::Stream, -1, 0);
    applyOutput(int(Source::Line), OutputMode::MainStream, -1, 0);
    applyOutput(int(Source::Preview), OutputMode::Main, -1, 0);
    // O mic abre pelo botão (o fader fica em 0 dB); a entrada de linha começa fechada.
    m_fader[int(Source::Line)].reset(0.0f);
    m_micGain.reset(1.0f);
    m_micOpen.reset(0.0f);
    // Ducking padrão: Player 1 -12 dB, Player 2 -6 dB, o resto não abaixa.
    for (int i = 0; i < kNumSources; ++i) {
        m_duckDepth[i] = -1.0f;
        m_duck[i].reset(1.0f);
        m_cueRoute[i].reset(0.0f);
    }
    m_duckDepth[int(Source::Player1)] = dbToGain(-12.0f);
    m_duckDepth[int(Source::Player2)] = dbToGain(-6.0f);
    for (auto &v : m_sfx)
        v.gain.reset(1.0f);
    m_preview.gain.reset(1.0f);
    m_xfade.durationFrames = 4 * m_sampleRate;
    for (auto &p : m_players)
        for (auto &d : p.decks)
            d.transport.reset(1.0f);
}

AudioEngine::~AudioEngine() = default;

void AudioEngine::prepare(int sampleRate, int maxFrames)
{
    const int oldRate = m_sampleRate;
    m_sampleRate = sampleRate;
    m_maxFrames = maxFrames;
    for (auto &b : m_srcBuf)
        b.assign(size_t(maxFrames) * 2, 0.0f);
    for (auto &b : m_busBuf)
        b.assign(size_t(maxFrames) * 2, 0.0f);
    m_deckTmp.assign(size_t(maxFrames) * 2, 0.0f);
    m_gainTmp.assign(size_t(maxFrames), 1.0f);
    m_duckTmp.assign(size_t(maxFrames), 1.0f);
    const DspParams sp = m_dspStream.params();
    const DspParams mp = m_dspMain.params();
    m_dspStream.prepare(sampleRate, maxFrames);
    m_dspMain.prepare(sampleRate, maxFrames);
    m_dspStream.setParams(sp);
    m_dspMain.setParams(mp);
    if (oldRate != sampleRate)
        m_xfade.durationFrames = m_xfade.durationFrames * sampleRate / std::max(1, oldRate);
    // Medidores: retenção do pico com queda de ~20 dB/s e RMS de ~300 ms.
    m_meterDecay = 0.0f; // recalculado por ciclo em meter()
    m_rmsCoeff = 0.0f;
}

bool AudioEngine::setDsp(const DspParams &p, bool alsoOnMain)
{
    std::lock_guard lock(m_dspMutex);
    if (!running()) {
        // Motor parado: aplica direto.
        m_dspStream.setParams(p);
        m_dspMain.setParams(p);
        m_dspMainOn = alsoOnMain;
        return true;
    }
    return m_dspQueue.push(DspUpdate{p, alsoOnMain});
}

bool AudioEngine::post(const Command &cmd)
{
    std::lock_guard lock(m_postMutex);
    return m_commands.push(cmd);
}

bool AudioEngine::pollEvent(EngineEvent &ev)
{
    std::lock_guard lock(m_pollMutex);
    return m_events.pop(ev);
}

bool AudioEngine::updateSnapshot() { return m_snapshot.update(); }

int AudioEngine::addTap(RingBuffer<float> *ring)
{
    for (int i = 0; i < kMaxTaps; ++i) {
        RingBuffer<float> *expected = nullptr;
        if (m_taps[i].compare_exchange_strong(expected, ring))
            return i;
    }
    return -1;
}

void AudioEngine::removeTap(int slot)
{
    if (slot < 0 || slot >= kMaxTaps)
        return;
    m_taps[slot].store(nullptr, std::memory_order_release);
    if (!running())
        return;
    // Espera o callback completar dois ciclos para garantir que não usa mais.
    const uint64_t start = cycles();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (cycles() < start + 2 && running() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

bool AudioEngine::offlineReady(int nframes) const noexcept
{
    for (const auto &p : m_players) {
        for (const auto &d : p.decks) {
            if (!d.stream)
                continue;
            if (d.state == DeckState::Playing || d.state == DeckState::Fading || d.state == DeckState::Ready) {
                if (d.stream->bufferedFrames() < size_t(nframes) && !d.stream->decodeDone())
                    return false;
            }
        }
    }
    for (const auto &t : m_taps) {
        const RingBuffer<float> *ring = t.load(std::memory_order_acquire);
        if (ring && ring->writeAvailable() < size_t(nframes) * 2)
            return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Comandos

void AudioEngine::drainCommands() noexcept
{
    Command cmd;
    while (m_commands.pop(cmd))
        handle(cmd);
}

// Só os players e os efeitos têm hora para soar; o microfone, a linha e a pré-escuta
// contam sempre como soando.
bool AudioEngine::sourceIsSilent(int s) const noexcept
{
    if (s == int(Source::Sfx))
        return std::all_of(std::begin(m_sfx), std::end(m_sfx), [](const SfxVoiceRt &v) { return v.token == 0; });
    if (s != int(Source::Player1) && s != int(Source::Player2))
        return false;
    const PlayerRt &pl = m_players[s == int(Source::Player1) ? 0 : 1];
    return std::none_of(std::begin(pl.decks), std::end(pl.decks),
                        [](const DeckRt &d) { return d.state == DeckState::Playing || d.state == DeckState::Fading; });
}

void AudioEngine::applyOutput(int s, OutputMode mode, int monitor, int rampFrames) noexcept
{
    m_output[s] = mode;
    m_outputMonitor[s] = int8_t(monitor);
    const bool toStream = outputHasStream(mode);
    const bool toMain = mode == OutputMode::Main || mode == OutputMode::MainStream;
    m_route[s][kBusStream].setTarget(toStream ? 1.0f : 0.0f, rampFrames);
    m_route[s][kBusMain].setTarget(toMain ? 1.0f : 0.0f, rampFrames);
    for (int m = 0; m < kMaxMonitors; ++m) {
        const bool on = mode == OutputMode::Monitor && monitor == m;
        m_route[s][kBusMonitor0 + m].setTarget(on ? 1.0f : 0.0f, rampFrames);
    }
}

void AudioEngine::handle(const Command &cmd) noexcept
{
    const int p = std::min<int>(cmd.player, kNumPlayers - 1);
    PlayerRt &pl = m_players[p];
    switch (cmd.type) {
    case CommandType::LoadDeck: {
        const int d = std::min<int>(cmd.deck, kDecksPerPlayer - 1);
        DeckRt &deck = pl.decks[d];
        if (deck.stream)
            releaseDeck(p, d, false);
        deck = DeckRt{};
        deck.transport.reset(1.0f);
        deck.stream = cmd.stream;
        deck.token = cmd.token;
        deck.length = cmd.a > 0 ? cmd.a : kUnknownLength;
        deck.fadeOutAt = cmd.b;
        deck.intro = cmd.c;
        deck.noFade = cmd.flag;
        deck.gain = cmd.value > 0.0f ? cmd.value : 1.0f;
        deck.state = DeckState::Ready;
        break;
    }
    case CommandType::SeekDeck: {
        const int d = std::min<int>(cmd.deck, kDecksPerPlayer - 1);
        DeckRt &deck = pl.decks[d];
        if (deck.token != cmd.token || deck.state == DeckState::Empty || deck.state == DeckState::Ended || !cmd.stream) {
            // O deck mudou enquanto o stream novo carregava: devolve sem usar.
            if (cmd.stream)
                handOverStream(EventType::StreamSwapped, p, d, cmd.token, cmd.stream, 0.0f);
            break;
        }
        if (deck.seekStream) // uma busca anterior ainda esperando a rampa: a nova vale
            handOverStream(EventType::StreamSwapped, p, d, deck.token, deck.seekStream, 0.0f);
        deck.seekStream = cmd.stream;
        deck.seekPos = cmd.a;
        if (deck.state == DeckState::Playing || deck.state == DeckState::Fading) {
            // 5 ms para baixo, troca, 5 ms para cima: sem estalo.
            deck.transport.setTarget(0.0f, m_sampleRate / 200);
        } else {
            applySeek(p, d); // parado ou em pausa: troca direto
        }
        break;
    }
    case CommandType::UnloadDeck: {
        const int d = std::min<int>(cmd.deck, kDecksPerPlayer - 1);
        DeckRt &deck = pl.decks[d];
        if (deck.state == DeckState::Playing || deck.state == DeckState::Fading) {
            deck.userStop = true;
            deck.pausing = false;
            fadeOutDeck(deck, m_sampleRate / 100, FadeCurve::Linear);
        } else if (deck.stream) {
            releaseDeck(p, d, false);
        }
        break;
    }
    case CommandType::Play: {
        DeckRt &cur = pl.decks[pl.current];
        DeckRt &other = pl.decks[1 - pl.current];
        bool resumed = false;
        for (auto &d : pl.decks) {
            if (d.state == DeckState::Paused || d.pausing) {
                d.state = d.fadeOut ? DeckState::Fading : DeckState::Playing;
                d.pausing = false;
                d.transport.setTarget(1.0f, m_sampleRate / 100);
                resumed = true;
            }
        }
        if (resumed)
            break;
        if (cur.state == DeckState::Ready)
            startDeck(p, pl.current, 0);
        else if ((cur.state == DeckState::Empty || cur.state == DeckState::Ended) && other.state == DeckState::Ready) {
            pl.current = 1 - pl.current;
            startDeck(p, pl.current, 0);
        }
        break;
    }
    case CommandType::Pause:
        for (auto &d : pl.decks) {
            if (d.state == DeckState::Playing || d.state == DeckState::Fading) {
                d.pausing = true;
                d.transport.setTarget(0.0f, m_sampleRate / 100);
            }
        }
        break;
    case CommandType::Stop:
        for (int d = 0; d < kDecksPerPlayer; ++d) {
            DeckRt &deck = pl.decks[d];
            if (deck.state == DeckState::Playing || deck.state == DeckState::Fading) {
                // 20 ms de fade (ou o pedido, ex.: passagem entre players); se estava
                // pausando, a rampa segue até zero junto.
                deck.userStop = true;
                deck.pausing = false;
                fadeOutDeck(deck, cmd.a > 0 ? cmd.a : m_sampleRate / 50,
                            cmd.a > 0 ? FadeCurve::SCurve : FadeCurve::Linear);
            } else if (deck.state == DeckState::Paused) {
                releaseDeck(p, d, false);
            }
        }
        break;
    case CommandType::Next: {
        DeckRt &cur = pl.decks[pl.current];
        DeckRt &other = pl.decks[1 - pl.current];
        if (cur.state == DeckState::Playing && !cur.fadeOut) {
            if (other.state == DeckState::Ready) {
                // flag = interromper (corte seco, com a rampa anti-estalo).
                const bool hardCut = cmd.flag || cur.noFade || other.noFade || m_xfade.durationFrames <= 0;
                const int64_t dur = std::min(m_xfade.durationFrames, std::max<int64_t>(1, cur.length - cur.pos));
                beginTransition(p, 0, hardCut, true, dur);
            } else {
                const int64_t len = (m_xfade.durationFrames > 0 && !cmd.flag) ? m_xfade.durationFrames : m_sampleRate / 50;
                cur.userStop = true;
                fadeOutDeck(cur, len, m_xfade.outCurve);
            }
        } else if (cur.state == DeckState::Ready || cur.state == DeckState::Paused) {
            // Parado: descarta a faixa atual e deixa a próxima pronta.
            releaseDeck(p, pl.current, false);
            if (other.state == DeckState::Ready)
                pl.current = 1 - pl.current;
        }
        break;
    }
    case CommandType::SetAutoAdvance:
        pl.autoAdvance = cmd.flag;
        break;
    case CommandType::SetFader: {
        const int s = std::min<int>(cmd.source, kNumSources - 1);
        m_fader[s].setTarget(std::max(0.0f, cmd.value), m_sampleRate / 100);
        break;
    }
    case CommandType::SetMaster:
        m_master.setTarget(std::max(0.0f, cmd.value), m_sampleRate / 100);
        break;
    case CommandType::SetCrossfader: {
        m_crossfader = std::clamp(cmd.value, -1.0f, 1.0f);
        const CrossfaderGains g = crossfaderGains(m_crossfader, m_xfCurve);
        const int ramp = int(std::max<int64_t>(cmd.a, m_sampleRate / 100));
        m_xfGain[0].setTarget(g.player1, ramp);
        m_xfGain[1].setTarget(g.player2, ramp);
        break;
    }
    case CommandType::SetCrossfaderCurve: {
        m_xfCurve = CrossfaderCurve(cmd.curveA);
        const CrossfaderGains g = crossfaderGains(m_crossfader, m_xfCurve);
        m_xfGain[0].setTarget(g.player1, m_sampleRate / 100);
        m_xfGain[1].setTarget(g.player2, m_sampleRate / 100);
        break;
    }
    case CommandType::SetOutput: {
        const int s = std::min<int>(cmd.source, kNumSources - 1);
        OutputMode mode = OutputMode(cmd.mode);
        if (s == int(Source::Preview) && outputHasStream(mode))
            mode = OutputMode::Main; // o preview nunca vai ao streaming
        // A rampa de 50 ms evita o estalo do que está soando. Em silêncio, a troca é imediata:
        // com a rampa, o começo de um play logo depois ainda sairia pela saída antiga (o que é
        // só do monitor iria ao ar).
        const int ramp = sourceIsSilent(s) ? 0 : m_sampleRate / 20;
        applyOutput(s, mode, cmd.monitor, ramp);
        updateCueRoutes(ramp);
        break;
    }
    case CommandType::SetCrossfaderOnMonitors:
        m_xfOnMonitors = cmd.flag;
        break;
    case CommandType::SetMicOpen:
        m_micOpenFlag = cmd.flag;
        m_micOpen.setTarget(cmd.flag ? 1.0f : 0.0f, m_sampleRate / 100);
        break;
    case CommandType::SetMicGain:
        m_micGain.setTarget(std::max(0.0f, cmd.value), m_sampleRate / 100);
        break;
    case CommandType::SetMicGate:
        m_micGateEnabled = cmd.flag;
        if (cmd.value > 0.0f)
            m_micGateThreshold = cmd.value;
        break;
    case CommandType::SetDuckEnabled:
        m_duckEnabled = cmd.flag;
        break;
    case CommandType::SetDuckDepth: {
        const int s = std::min<int>(cmd.source, kNumSources - 1);
        m_duckDepth[s] = cmd.value < 0.0f ? -1.0f : std::min(1.0f, cmd.value);
        break;
    }
    case CommandType::SetCue: {
        const int s = std::min<int>(cmd.source, kNumSources - 1);
        m_cue[s] = cmd.flag;
        updateCueRoutes(m_sampleRate / 50);
        break;
    }
    case CommandType::SetMonitorDevice: {
        const OutputMode mode = OutputMode(cmd.mode) == OutputMode::Monitor ? OutputMode::Monitor : OutputMode::Main;
        const int mon = std::clamp<int>(cmd.monitor, 0, kMaxMonitors - 1);
        m_cueBus = mode == OutputMode::Monitor ? kBusMonitor0 + mon : kBusMain;
        applyOutput(int(Source::Preview), mode, mon, m_sampleRate / 20);
        updateCueRoutes(m_sampleRate / 20);
        break;
    }
    case CommandType::LoadPreview:
        if (m_preview.stream)
            releasePreview();
        m_preview.stream = cmd.stream;
        m_preview.token = cmd.token;
        m_preview.pos = 0;
        m_preview.length = cmd.a > 0 ? cmd.a : kUnknownLength;
        m_preview.stopping = false;
        m_preview.gain.reset(1.0f);
        break;
    case CommandType::StopPreview:
        if (m_preview.stream) {
            m_preview.stopping = true;
            m_preview.gain.setTarget(0.0f, m_sampleRate / 50);
        }
        break;
    case CommandType::FireSfx: {
        if (cmd.curveB) {
            // "Parar as outras vinhetas" (fade de 100 ms).
            for (auto &v : m_sfx)
                if (v.token) {
                    v.stopping = true;
                    v.gain.setTarget(0.0f, m_sampleRate / 10);
                }
        }
        SfxVoiceRt *voice = nullptr;
        for (auto &v : m_sfx)
            if (!v.token) {
                voice = &v;
                break;
            }
        if (!voice) {
            // As 4 vozes ocupadas: a mais antiga dá lugar.
            voice = &m_sfx[0];
            for (auto &v : m_sfx)
                if (v.startedAt < voice->startedAt)
                    voice = &v;
            releaseSfx(*voice);
        }
        voice->token = cmd.token;
        voice->data = cmd.sfxData;
        voice->stream = cmd.stream;
        voice->frames = cmd.a > 0 ? cmd.a : (cmd.stream ? kUnknownLength : 0);
        voice->pos = 0;
        voice->loop = cmd.flag && cmd.sfxData != nullptr; // loop do disco é refeito pelo controle
        voice->duck = cmd.curveA != 0;
        voice->stopping = false;
        voice->startedAt = m_frameTime;
        voice->gain.reset(1.0f);
        EngineEvent ev;
        ev.type = EventType::SfxStarted;
        ev.token = cmd.token;
        ev.deck = uint8_t(voice - m_sfx);
        ev.frameTime = m_frameTime;
        pushEvent(ev);
        break;
    }
    case CommandType::StopSfx:
        for (auto &v : m_sfx)
            if (v.token && v.token == cmd.token) {
                v.stopping = true;
                v.gain.setTarget(0.0f, int(cmd.a > 0 ? cmd.a : m_sampleRate / 10));
            }
        break;
    case CommandType::StopAllSfx:
        for (auto &v : m_sfx)
            if (v.token) {
                v.stopping = true;
                v.gain.setTarget(0.0f, int(cmd.a > 0 ? cmd.a : m_sampleRate / 10));
            }
        break;
    case CommandType::SetCrossfade:
        m_xfade.durationFrames = std::max<int64_t>(0, cmd.a);
        m_xfade.outCurve = FadeCurve(cmd.curveA);
        m_xfade.inCurve = FadeCurve(cmd.curveB);
        break;
    }
}

// ---------------------------------------------------------------------------
// Decks

void AudioEngine::startDeck(int p, int d, int offset) noexcept
{
    DeckRt &deck = m_players[p].decks[d];
    deck.state = DeckState::Playing;
    deck.startOffset = offset;
    deck.transport.reset(1.0f);
    m_players[p].active = true;
    EngineEvent ev;
    ev.type = EventType::TrackStarted;
    ev.player = uint8_t(p);
    ev.deck = uint8_t(d);
    ev.token = deck.token;
    ev.frameTime = m_frameTime + uint64_t(offset);
    pushEvent(ev);
}

void AudioEngine::fadeOutDeck(DeckRt &d, int64_t frames, FadeCurve curve) noexcept
{
    const int64_t start = d.pos;
    // Se já está num fade mais curto que termina antes, mantém.
    if (d.fadeOut && d.fadeOutStart + d.fadeOutLen <= start + frames)
        return;
    d.fadeOut = true;
    d.fadeOutStart = start;
    d.fadeOutLen = std::max<int64_t>(1, frames);
    d.outCurve = curve;
    if (d.state == DeckState::Playing)
        d.state = DeckState::Fading;
}

void AudioEngine::beginTransition(int p, int offset, bool hardCut, bool manual, int64_t duration) noexcept
{
    PlayerRt &pl = m_players[p];
    const int outIdx = pl.current;
    const int inIdx = 1 - pl.current;
    DeckRt &out = pl.decks[outIdx];
    DeckRt &in = pl.decks[inIdx];

    in.pos = 0;
    in.fadeInLen = 0;
    if (!hardCut && m_xfade.inCurve != FadeCurve::None) {
        in.fadeInLen = std::max<int64_t>(1, duration);
        in.inCurve = m_xfade.inCurve;
    }
    if (!hardCut) {
        out.fadeOut = true;
        out.fadeOutStart = out.pos + offset;
        out.fadeOutLen = std::max<int64_t>(1, duration);
        out.outCurve = m_xfade.outCurve;
        out.state = DeckState::Fading;
    } else if (manual) {
        // Corte seco manual: um fade de 10 ms evita o estalo.
        fadeOutDeck(out, m_sampleRate / 100, FadeCurve::Linear);
    }
    pl.current = inIdx;

    EngineEvent ev;
    ev.type = EventType::CrossfadeBegan;
    ev.player = uint8_t(p);
    ev.deck = uint8_t(inIdx);
    ev.token = in.token;
    ev.tokenOut = out.token;
    ev.frameTime = m_frameTime + uint64_t(offset);
    pushEvent(ev);
    startDeck(p, inIdx, offset);
}

void AudioEngine::releaseDeck(int p, int d, bool error) noexcept
{
    DeckRt &deck = m_players[p].decks[d];
    const uint64_t token = deck.token;
    TrackStream *stream = deck.stream;
    const bool wasPlaying = deck.state == DeckState::Playing || deck.state == DeckState::Fading
                            || deck.state == DeckState::Paused || deck.state == DeckState::Ended;
    deck.stream = nullptr;
    deck.state = DeckState::Empty;
    deck.token = 0;
    deck.fadeOut = false;
    deck.pausing = false;
    deck.underrun = false;

    if (wasPlaying) {
        EngineEvent ended;
        ended.type = EventType::TrackEnded;
        ended.player = uint8_t(p);
        ended.deck = uint8_t(d);
        ended.token = token;
        ended.value = error ? 1.0f : 0.0f;
        ended.frameTime = m_frameTime;
        pushEvent(ended);
    }
    if (deck.seekStream) {
        // Uma busca que não chegou a entrar: o stream novo volta sem uso.
        handOverStream(EventType::StreamSwapped, p, d, token, deck.seekStream, 0.0f);
        deck.seekStream = nullptr;
    }
    if (stream)
        handOverStream(EventType::DeckReleased, p, d, token, stream, 0.0f);
}

void AudioEngine::handOverStream(EventType type, int p, int d, uint64_t token, TrackStream *stream, float value) noexcept
{
    EngineEvent ev;
    ev.type = type;
    ev.player = uint8_t(p);
    ev.deck = uint8_t(d);
    ev.token = token;
    ev.stream = stream;
    ev.value = value;
    ev.frameTime = m_frameTime;
    if (!m_events.push(ev) && m_pendingCount < kPendingMax)
        m_pending[m_pendingCount++] = ev;
}

// A rampa de saída zerou: o stream novo entra na posição pedida e a rampa volta a subir.
void AudioEngine::applySeek(int p, int d) noexcept
{
    DeckRt &deck = m_players[p].decks[d];
    TrackStream *old = deck.stream;
    deck.stream = deck.seekStream;
    deck.seekStream = nullptr;
    deck.pos = std::clamp<int64_t>(deck.seekPos, 0, std::max<int64_t>(0, deck.length - 1));
    deck.underrun = false;
    if (!deck.pausing && deck.state != DeckState::Paused)
        deck.transport.setTarget(1.0f, m_sampleRate / 200);
    if (old)
        handOverStream(EventType::StreamSwapped, p, d, deck.token, old, 1.0f);
}

void AudioEngine::pushEvent(const EngineEvent &ev) noexcept { m_events.push(ev); }

void AudioEngine::flushPendingReleases() noexcept
{
    int kept = 0;
    for (int i = 0; i < m_pendingCount; ++i) {
        if (!m_events.push(m_pending[i]))
            m_pending[kept++] = m_pending[i];
    }
    m_pendingCount = kept;
}

int AudioEngine::renderDeck(int p, int d, float *out, int n) noexcept
{
    DeckRt &deck = m_players[p].decks[d];
    if (deck.state != DeckState::Playing && deck.state != DeckState::Fading)
        return -1;

    const int off = std::min(deck.startOffset, n);
    deck.startOffset = 0;
    int want = n - off;
    const int64_t remain = deck.length - deck.pos;
    bool endNow = remain <= 0;
    if (!endNow && remain < want)
        want = int(remain);
    if (deck.fadeOut) {
        const int64_t fadeRemain = deck.fadeOutStart + deck.fadeOutLen - deck.pos;
        if (fadeRemain <= 0)
            endNow = true;
        else if (fadeRemain < want)
            want = int(fadeRemain);
    }
    if (endNow) {
        const bool user = deck.userStop;
        releaseDeck(p, d, false);
        return user ? -1 : off;
    }

    int got = 0;
    if (want > 0 && deck.stream)
        got = deck.stream->pull(m_deckTmp.data(), want);

    float env = 1.0f;
    for (int i = 0; i < got; ++i) {
        const int64_t pos = deck.pos + i;
        env = 1.0f;
        if (deck.fadeInLen > 0 && pos < deck.fadeInLen)
            env *= fadeInGain(deck.inCurve, float(pos) / float(deck.fadeInLen));
        if (deck.fadeOut && pos >= deck.fadeOutStart)
            env *= fadeOutGain(deck.outCurve, float(pos - deck.fadeOutStart) / float(deck.fadeOutLen));
        const float g = env * deck.transport.next() * deck.gain;
        out[(off + i) * 2] += m_deckTmp[size_t(i) * 2] * g;
        out[(off + i) * 2 + 1] += m_deckTmp[size_t(i) * 2 + 1] * g;
    }
    deck.lastEnvelope = env;
    deck.pos += got;

    // Rampa zerada (ou o stream antigo secou): a busca entra.
    if (deck.seekStream && ((!deck.transport.ramping() && deck.transport.current() <= 0.0f) || got == 0))
        applySeek(p, d);
    if (deck.pausing && !deck.transport.ramping() && deck.transport.current() <= 0.0f) {
        deck.pausing = false;
        deck.state = DeckState::Paused;
    }

    if (got < want) {
        if (!deck.stream || deck.stream->finished()) {
            // Fim do arquivo antes do cue_out, ou falha de arquivo.
            const bool error = deck.stream && deck.stream->failed();
            const bool user = deck.userStop;
            releaseDeck(p, d, error);
            return user ? -1 : off + got;
        }
        // Underrun: toca silêncio curto e segue (seção 5.8).
        ++m_underruns;
        if (!deck.underrun) {
            deck.underrun = true;
            EngineEvent ev;
            ev.type = EventType::Underrun;
            ev.player = uint8_t(p);
            ev.deck = uint8_t(d);
            ev.token = deck.token;
            ev.frameTime = m_frameTime;
            pushEvent(ev);
        }
    } else {
        deck.underrun = false;
    }

    if (deck.pos >= deck.length || (deck.fadeOut && deck.pos >= deck.fadeOutStart + deck.fadeOutLen)) {
        const bool user = deck.userStop;
        releaseDeck(p, d, false);
        return user ? -1 : off + got;
    }
    return -1;
}

void AudioEngine::renderPlayer(int p, float *out, int n) noexcept
{
    PlayerRt &pl = m_players[p];

    // Transição automática dentro do ciclo, com precisão de amostra.
    {
        DeckRt &cur = pl.decks[pl.current];
        DeckRt &nxt = pl.decks[1 - pl.current];
        if (pl.autoAdvance && cur.state == DeckState::Playing && !cur.fadeOut && !cur.pausing
            && nxt.state == DeckState::Ready) {
            const bool hardCut = cur.noFade || nxt.noFade || m_xfade.durationFrames <= 0;
            int64_t trigger;
            int64_t duration = m_xfade.durationFrames;
            if (hardCut) {
                trigger = cur.length;
            } else if (cur.fadeOutAt >= 0) {
                trigger = std::clamp<int64_t>(cur.fadeOutAt, 0, cur.length);
                duration = std::min(duration, std::max<int64_t>(1, cur.length - trigger));
            } else {
                // Faixa curta (vinheta): o crossfade fica limitado à metade dela,
                // para a próxima não entrar junto com o começo.
                duration = std::min(duration, cur.length / 2);
                trigger = cur.length - duration;
            }
            trigger = std::clamp<int64_t>(trigger, 0, cur.length);
            const int64_t k = std::max<int64_t>(0, trigger - cur.pos);
            if (k < n)
                beginTransition(p, int(k), hardCut || duration <= 0, false, duration);
        }
    }

    // O deck que sai primeiro (para a soma não depender da ordem dos índices).
    const int curIdx = pl.current;
    const int otherIdx = 1 - curIdx;
    renderDeck(p, otherIdx, out, n);
    const int endedAt = renderDeck(p, curIdx, out, n);

    // A faixa terminou sem transição (ex.: arquivo mais curto, fade_out depois
    // do cue_out): emenda a próxima no mesmo ciclo, sem buraco.
    if (endedAt >= 0 && pl.autoAdvance && pl.decks[otherIdx].state == DeckState::Ready) {
        pl.current = otherIdx;
        // Com endedAt == n a faixa começa no início do próximo ciclo.
        startDeck(p, otherIdx, endedAt);
        renderDeck(p, otherIdx, out, n);
    }

    bool active = false;
    for (const auto &d : pl.decks)
        active |= d.state == DeckState::Playing || d.state == DeckState::Fading || d.state == DeckState::Paused;
    if (pl.active && !active) {
        EngineEvent ev;
        ev.type = EventType::PlayerIdle;
        ev.player = uint8_t(p);
        ev.frameTime = m_frameTime + uint64_t(n);
        pushEvent(ev);
    }
    pl.active = active;
}

// ---------------------------------------------------------------------------
// Mixer

void AudioEngine::meter(const float *buf, int n, MeterValues &m) noexcept
{
    float pk[2] = {0.0f, 0.0f};
    double sq[2] = {0.0, 0.0};
    for (int i = 0; i < n; ++i) {
        for (int c = 0; c < 2; ++c) {
            const float v = buf[i * 2 + c];
            pk[c] = std::max(pk[c], std::fabs(v));
            sq[c] += double(v) * double(v);
        }
    }
    // Queda do pico de ~20 dB/s e média RMS de ~300 ms.
    const float dt = float(n) / float(m_sampleRate);
    const float decay = std::pow(10.0f, -20.0f * dt / 20.0f);
    const float a = 1.0f - std::exp(-dt / 0.3f);
    for (int c = 0; c < 2; ++c) {
        m.peak[c] = std::max(pk[c], m.peak[c] * decay);
        const float rms = n > 0 ? float(std::sqrt(sq[c] / n)) : 0.0f;
        m.rms[c] += a * (rms - m.rms[c]);
        if (m.rms[c] < 1e-9f)
            m.rms[c] = 0.0f;
    }
}

void AudioEngine::updateCueRoutes(int rampFrames) noexcept
{
    // A pré-escuta só soma na placa de monitoramento padrão se a fonte ainda
    // não vai para ela pela saída normal (senão dobraria o nível).
    for (int s = 0; s < kNumSources; ++s) {
        const bool normal = m_route[s][m_cueBus].target() > 0.0f;
        m_cueRoute[s].setTarget(m_cue[s] && !normal ? 1.0f : 0.0f, rampFrames);
    }
}

void AudioEngine::releaseSfx(SfxVoiceRt &v) noexcept
{
    if (!v.token)
        return;
    EngineEvent ev;
    ev.type = EventType::SfxEnded;
    ev.token = v.token;
    ev.stream = v.stream;
    ev.frameTime = m_frameTime;
    if (!m_events.push(ev) && m_pendingCount < kPendingMax)
        m_pending[m_pendingCount++] = ev;
    v = SfxVoiceRt{};
    v.gain.reset(1.0f);
}

void AudioEngine::renderSfx(float *out, int n) noexcept
{
    m_sfxDuck = false;
    for (auto &v : m_sfx) {
        if (!v.token)
            continue;
        bool ended = false;
        if (v.data) {
            for (int i = 0; i < n; ++i) {
                if (v.pos >= v.frames) {
                    if (!v.loop || v.frames <= 0) {
                        ended = true;
                        break;
                    }
                    v.pos = 0;
                }
                const float g = v.gain.next();
                out[i * 2] += v.data[size_t(v.pos) * 2] * g;
                out[i * 2 + 1] += v.data[size_t(v.pos) * 2 + 1] * g;
                ++v.pos;
            }
            if (!v.loop && v.pos >= v.frames)
                ended = true;
        } else if (v.stream) {
            const int got = v.stream->pull(m_deckTmp.data(), n);
            for (int i = 0; i < got; ++i) {
                const float g = v.gain.next();
                out[i * 2] += m_deckTmp[size_t(i) * 2] * g;
                out[i * 2 + 1] += m_deckTmp[size_t(i) * 2 + 1] * g;
            }
            v.pos += got;
            if (got < n && v.stream->finished())
                ended = true;
        } else {
            ended = true;
        }
        if (v.stopping && !v.gain.ramping() && v.gain.current() <= 0.0f)
            ended = true;
        if (ended)
            releaseSfx(v);
        else if (v.duck && !v.stopping)
            m_sfxDuck = true;
    }
}

void AudioEngine::releasePreview() noexcept
{
    if (!m_preview.stream)
        return;
    EngineEvent ev;
    ev.type = EventType::PreviewEnded;
    ev.token = m_preview.token;
    ev.stream = m_preview.stream;
    ev.frameTime = m_frameTime;
    if (!m_events.push(ev) && m_pendingCount < kPendingMax)
        m_pending[m_pendingCount++] = ev;
    m_preview.stream = nullptr;
    m_preview.token = 0;
    m_preview.pos = 0;
    m_preview.stopping = false;
}

void AudioEngine::renderPreview(float *out, int n) noexcept
{
    if (!m_preview.stream)
        return;
    const int want = int(std::min<int64_t>(n, m_preview.length - m_preview.pos));
    const int got = want > 0 ? m_preview.stream->pull(m_deckTmp.data(), want) : 0;
    for (int i = 0; i < got; ++i) {
        const float g = m_preview.gain.next();
        out[i * 2] += m_deckTmp[size_t(i) * 2] * g;
        out[i * 2 + 1] += m_deckTmp[size_t(i) * 2 + 1] * g;
    }
    m_preview.pos += got;
    const bool atEnd = m_preview.pos >= m_preview.length || (got < want && m_preview.stream->finished());
    const bool faded = m_preview.stopping && !m_preview.gain.ramping() && m_preview.gain.current() <= 0.0f;
    if (atEnd || faded)
        releasePreview();
}

void AudioEngine::renderMic(const Io &io, int n) noexcept
{
    float *dst = m_srcBuf[int(Source::Mic)].data();
    if (!io.micL && !io.micR) {
        meter(dst, n, m_micInMeter); // zeros: o VU cai
        m_micGateOpen = false;
        return;
    }
    float pk = 0.0f;
    for (int i = 0; i < n; ++i) {
        const float g = m_micGain.next();
        const float l = (io.micL ? io.micL[i] : io.micR[i]) * g;
        const float r = (io.micR ? io.micR[i] : io.micL[i]) * g;
        dst[i * 2] = l;
        dst[i * 2 + 1] = r;
        pk = std::max({pk, std::fabs(l), std::fabs(r)});
    }
    meter(dst, n, m_micInMeter);
    // Gate: segura o ducking só com voz acima do limiar (com 300 ms de retenção).
    if (pk > m_micGateThreshold) {
        m_micGateOpen = true;
        m_micGateHold = m_sampleRate * 3 / 10;
    } else if (m_micGateHold > 0) {
        m_micGateHold -= n;
        if (m_micGateHold <= 0)
            m_micGateOpen = false;
    }
    for (int i = 0; i < n; ++i) {
        const float o = m_micOpen.next();
        dst[i * 2] *= o;
        dst[i * 2 + 1] *= o;
    }
}

bool AudioEngine::sourceProducing(int s) const noexcept
{
    switch (Source(s)) {
    case Source::Player1:
    case Source::Player2:
        return m_players[s].active;
    case Source::Sfx:
        for (const auto &v : m_sfx)
            if (v.token)
                return true;
        return false;
    case Source::Mic:
        return m_micOpenFlag;
    case Source::Line:
        return m_fader[s].target() > 0.0f;
    case Source::Preview:
    case Source::Count:
        return false;
    }
    return false;
}

void AudioEngine::process(const Io &io) noexcept
{
    rt::RealtimeScope rtScope;
    const auto t0 = std::chrono::steady_clock::now();
    const int n = std::min(io.nframes, m_maxFrames);

    drainCommands();
    flushPendingReleases();
    {
        DspUpdate u;
        while (m_dspQueue.pop(u)) {
            m_dspStream.setParams(u.params);
            m_dspMain.setParams(u.params);
            if (u.onMain && !m_dspMainOn)
                m_dspMain.reset();
            m_dspMainOn = u.onMain;
        }
    }

    for (int s = 0; s < kNumSources; ++s)
        std::memset(m_srcBuf[s].data(), 0, size_t(n) * 2 * sizeof(float));
    for (int b = 0; b < kNumBuses; ++b)
        std::memset(m_busBuf[b].data(), 0, size_t(n) * 2 * sizeof(float));

    // Fontes
    for (int p = 0; p < kNumPlayers; ++p)
        renderPlayer(p, m_srcBuf[p].data(), n);
    renderSfx(m_srcBuf[int(Source::Sfx)].data(), n);
    renderPreview(m_srcBuf[int(Source::Preview)].data(), n);
    renderMic(io, n);
    if (io.lineL || io.lineR) {
        float *dst = m_srcBuf[int(Source::Line)].data();
        for (int i = 0; i < n; ++i) {
            dst[i * 2] = io.lineL ? io.lineL[i] : io.lineR[i];
            dst[i * 2 + 1] = io.lineR ? io.lineR[i] : io.lineL[i];
        }
    }

    // Ducking: mic aberto (com voz, se o gate estiver ligado) ou vinheta que abaixa a música.
    const bool micDuck = m_duckEnabled && m_micOpenFlag && (!m_micGateEnabled || m_micGateOpen);
    m_duckActive = micDuck || m_sfxDuck;
    for (int s = 0; s < kNumSources; ++s) {
        const bool active = s == int(Source::Sfx) ? micDuck : m_duckActive;
        const float target = active && m_duckDepth[s] >= 0.0f ? m_duckDepth[s] : 1.0f;
        if (target != m_duck[s].target()) {
            const bool down = target < m_duck[s].current();
            m_duck[s].setTarget(target, down ? m_sampleRate * 3 / 10 : m_sampleRate * 8 / 10);
        }
    }

    // Soma nos barramentos. No ar (streaming e principal): fader × crossfader ×
    // ducking × rota. Nos monitores: só o fader (seção 5.4.1). A pré-escuta vai
    // à placa de monitoramento padrão sem crossfader nem ducking.
    bool streamHasSources = false;
    for (int s = 0; s < kNumSources; ++s) {
        float *src = m_srcBuf[s].data();
        for (int i = 0; i < n; ++i) {
            const float g = m_fader[s].next();
            src[i * 2] *= g;
            src[i * 2 + 1] *= g;
        }
        meter(src, n, m_srcMeters[s]);

        const bool isPlayer = s < kNumPlayers;
        float *xf = m_gainTmp.data();
        float *duck = m_duckTmp.data();
        for (int i = 0; i < n; ++i) {
            xf[i] = isPlayer ? m_xfGain[s].next() : 1.0f;
            duck[i] = m_duck[s].next();
        }

        for (int b = 0; b < kNumBuses; ++b) {
            SmoothedGain &route = m_route[s][b];
            if (!route.ramping() && route.current() <= 0.0f)
                continue;
            const bool air = b == kBusStream || b == kBusMain;
            const bool applyXf = isPlayer && (air || m_xfOnMonitors);
            float *bus = m_busBuf[b].data();
            for (int i = 0; i < n; ++i) {
                float g = route.next();
                if (applyXf)
                    g *= xf[i];
                if (air)
                    g *= duck[i];
                bus[i * 2] += src[i * 2] * g;
                bus[i * 2 + 1] += src[i * 2 + 1] * g;
            }
            if (b == kBusStream && route.target() > 0.0f)
                streamHasSources |= sourceProducing(s);
        }
        SmoothedGain &cue = m_cueRoute[s];
        if (cue.ramping() || cue.current() > 0.0f) {
            float *bus = m_busBuf[m_cueBus].data();
            for (int i = 0; i < n; ++i) {
                const float g = cue.next();
                bus[i * 2] += src[i * 2] * g;
                bus[i * 2 + 1] += src[i * 2 + 1] * g;
            }
        }
    }

    // Master no ar (streaming e placa principal).
    {
        float *st = m_busBuf[kBusStream].data();
        float *mn = m_busBuf[kBusMain].data();
        for (int i = 0; i < n; ++i) {
            const float g = m_master.next();
            st[i * 2] *= g;
            st[i * 2 + 1] *= g;
            mn[i * 2] *= g;
            mn[i * 2 + 1] *= g;
        }
    }

    // Cadeia DSP do ar: depois do Master, antes dos encoders e dos medidores.
    m_dspStream.process(m_busBuf[kBusStream].data(), n);
    if (m_dspMainOn)
        m_dspMain.process(m_busBuf[kBusMain].data(), n);

    // Medidores dos barramentos e silêncio no streaming.
    for (int b = 0; b < kNumBuses; ++b)
        meter(m_busBuf[b].data(), n, m_busMeters[b]);
    {
        const float *st = m_busBuf[kBusStream].data();
        float pk = 0.0f;
        for (int i = 0; i < n * 2; ++i)
            pk = std::max(pk, std::fabs(st[i]));
        m_streamSilent = pk < kSilenceThreshold ? m_streamSilent + n : 0;
        m_streamHasSources = streamHasSources;
        m_streamActive.store(streamHasSources, std::memory_order_release);
    }

    // Saídas físicas (portas JACK).
    auto deinterleave = [n](const float *src, float *l, float *r) {
        for (int i = 0; i < n; ++i) {
            if (l)
                l[i] = src[i * 2];
            if (r)
                r[i] = src[i * 2 + 1];
        }
    };
    deinterleave(m_busBuf[kBusStream].data(), io.streamL, io.streamR);
    deinterleave(m_busBuf[kBusMain].data(), io.mainL, io.mainR);
    for (int m = 0; m < kMaxMonitors; ++m)
        if (io.monL[m] || io.monR[m])
            deinterleave(m_busBuf[kBusMonitor0 + m].data(), io.monL[m], io.monR[m]);

    // Tomadas do streaming (encoders, gravação): tudo ou nada por ciclo.
    for (auto &t : m_taps) {
        RingBuffer<float> *ring = t.load(std::memory_order_acquire);
        if (!ring)
            continue;
        if (ring->writeAvailable() >= size_t(n) * 2)
            ring->write(m_busBuf[kBusStream].data(), size_t(n) * 2);
        else
            ++m_tapOverflows;
    }

    const auto t1 = std::chrono::steady_clock::now();
    const double periodSec = double(n) / double(m_sampleRate);
    const float load = float(std::chrono::duration<double>(t1 - t0).count() / periodSec);
    m_frameTime += uint64_t(n);
    publishSnapshot(n, load);
    m_cycles.fetch_add(1, std::memory_order_acq_rel);
}

void AudioEngine::publishSnapshot(int n, float load) noexcept
{
    m_cpuLoad += 0.05f * (load - m_cpuLoad);
    EngineSnapshot &s = m_snapshot.writeBuffer();
    s.frameTime = m_frameTime;
    s.cycles = m_cycles.load(std::memory_order_relaxed) + 1;
    s.sampleRate = m_sampleRate;
    s.cpuLoad = m_cpuLoad;
    s.underruns = m_underruns;
    s.tapOverflows = m_tapOverflows;
    for (int p = 0; p < kNumPlayers; ++p) {
        s.currentDeck[p] = m_players[p].current;
        for (int d = 0; d < kDecksPerPlayer; ++d) {
            const DeckRt &deck = m_players[p].decks[d];
            DeckSnapshot &ds = s.decks[p][d];
            ds.state = deck.state;
            ds.token = deck.token;
            ds.positionFrames = deck.pos;
            ds.lengthFrames = deck.length;
            ds.introFrames = deck.intro;
            ds.envelope = deck.lastEnvelope;
        }
        s.crossfaderGain[p] = m_xfGain[p].current();
    }
    s.crossfader = m_crossfader;
    for (int i = 0; i < kNumSources; ++i) {
        s.duckGain[i] = m_duck[i].current();
        s.cue[i] = m_cue[i];
    }
    s.micInput = m_micInMeter;
    s.micOpen = m_micOpenFlag;
    s.micGateOpen = m_micGateOpen;
    s.duckActive = m_duckActive;
    for (int v = 0; v < kMaxSfxVoices; ++v) {
        s.sfx[v].token = m_sfx[v].token;
        s.sfx[v].position = m_sfx[v].pos;
        s.sfx[v].length = m_sfx[v].frames < kUnknownLength ? m_sfx[v].frames : 0;
        s.sfx[v].loop = m_sfx[v].loop;
    }
    s.dspStream = m_dspStream.meters();
    s.previewToken = m_preview.token;
    s.previewPosition = m_preview.pos;
    s.previewLength = m_preview.length < kUnknownLength ? m_preview.length : 0;
    for (int i = 0; i < kNumSources; ++i) {
        s.sources[i] = m_srcMeters[i];
        s.outputs[i] = m_output[i];
    }
    for (int b = 0; b < kNumBuses; ++b)
        s.buses[b] = m_busMeters[b];
    s.streamSilentFrames = m_streamSilent;
    s.streamHasSources = m_streamHasSources;
    (void)n;
    m_snapshot.publish();
}

} // namespace brs
