// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — tipos compartilhados entre o motor e o resto do programa.
#pragma once

#include <cstdint>

#include "dsp/Curves.h"
#include "dsp/DspChain.h"

namespace brs {

class TrackStream;

inline constexpr int kNumPlayers = 2;
inline constexpr int kDecksPerPlayer = 2;
inline constexpr int kMaxMonitors = 8;
inline constexpr int kMaxTaps = 8;
inline constexpr int kMaxSfxVoices = 4;
inline constexpr int64_t kUnknownLength = INT64_MAX / 4;

// Fontes do mixer.
enum class Source : uint8_t {
    Player1 = 0,
    Player2 = 1,
    Sfx = 2,
    Mic = 3,
    Line = 4,
    Preview = 5,
    Count = 6,
};
inline constexpr int kNumSources = int(Source::Count);

inline constexpr Source playerSource(int player) { return player == 0 ? Source::Player1 : Source::Player2; }

// Barramentos de saída: streaming, placa principal e placas de monitoramento.
inline constexpr int kBusStream = 0;
inline constexpr int kBusMain = 1;
inline constexpr int kBusMonitor0 = 2;
inline constexpr int kNumBuses = kBusMonitor0 + kMaxMonitors;

// Saída escolhida no dropdown de cada fonte (seção 5.3.1).
enum class OutputMode : uint8_t {
    None = 0,       // sem saída (ex.: placa de monitoramento removida)
    Main = 1,       // só a placa principal ("SÓ ESTÚDIO")
    MainStream = 2, // placa principal + streaming ("NO AR")
    Stream = 3,     // apenas streaming ("NO AR")
    Monitor = 4,    // uma placa de monitoramento ("MONITOR")
};

inline constexpr bool outputHasStream(OutputMode m)
{
    return m == OutputMode::MainStream || m == OutputMode::Stream;
}

enum class DeckState : uint8_t {
    Empty = 0,
    Ready = 1,   // carregado, parado no cue_in
    Playing = 2,
    Paused = 3,
    Fading = 4,  // tocando o fade-out de uma transição ou de um stop
    Ended = 5,
};

const char *deckStateName(DeckState s);

// Parâmetros do crossfade automático (seção 5.5).
struct CrossfadeParams {
    int64_t durationFrames = 0;
    FadeCurve outCurve = FadeCurve::Log;
    FadeCurve inCurve = FadeCurve::Linear;
};

// ---- Comandos (interface → motor) ----------------------------------------

enum class CommandType : uint8_t {
    LoadDeck,          // player, deck, stream, token, length, fadeOutAt, intro, noFade
    UnloadDeck,        // player, deck
    Play,              // player
    Pause,             // player
    Stop,              // player
    Next,              // player: crossfade imediato ("Próxima"); flag = cortar sem crossfade
    SetAutoAdvance,    // player, flag: emendar sozinho na faixa do deck livre
    SetFader,          // source, value (ganho linear)
    SetMaster,         // value (ganho linear)
    SetCrossfader,     // value (-1..+1), rampFrames
    SetCrossfaderCurve,// value (CrossfaderCurve)
    SetOutput,         // source, mode, monitor
    SetCrossfade,      // durationFrames, outCurve, inCurve
    SetCrossfaderOnMonitors, // flag
    // Voice FX (seções 5.6 e 5.6.1)
    SetMicOpen,        // flag
    SetMicGain,        // value (ganho linear de entrada)
    SetMicGate,        // flag, value (limiar linear)
    SetDuckEnabled,    // flag
    SetDuckDepth,      // source, value (ganho linear; < 0 = não abaixar)
    // Pré-escuta e monitoramento
    SetCue,            // source, flag: "Ouvir" também na placa de monitoramento padrão
    SetMonitorDevice,  // mode (Main ou Monitor), monitor
    LoadPreview,       // stream, token, a = length: toca na placa de monitoramento
    StopPreview,
    // Quadro de vinhetas (seção 9.1)
    FireSfx,           // token, sfxData + a (quadros) ou stream; flag = loop; curveA = duck; curveB = parar as outras
    StopSfx,           // token, a = fade em quadros
    StopAllSfx,        // a = fade em quadros
    // Busca na faixa: troca o stream do deck por outro já posicionado, com rampa curta.
    SeekDeck,          // player, deck, token (o do deck), stream (novo), a = nova posição em quadros desde o cue_in
};

struct Command {
    CommandType type{};
    uint8_t player = 0;
    uint8_t deck = 0;
    uint8_t source = 0;
    uint8_t mode = 0;
    int8_t monitor = -1;
    bool flag = false;
    uint8_t curveA = 0;
    uint8_t curveB = 0;
    float value = 0.0f;
    uint64_t token = 0;
    int64_t a = 0; // length (LoadDeck), rampFrames, durationFrames
    int64_t b = 0; // fadeOutAt (LoadDeck)
    int64_t c = 0; // intro (LoadDeck)
    TrackStream *stream = nullptr;
    const float *sfxData = nullptr; // vinheta na RAM (estéreo intercalado)
};

// ---- Eventos (motor → interface) -----------------------------------------

enum class EventType : uint8_t {
    TrackStarted,   // player, deck, token
    TrackEnded,     // player, deck, token, value = 1 se terminou por erro de arquivo
    CrossfadeBegan, // player, deck (que entra), token (que entra), tokenOut
    DeckReleased,   // player, deck, token, stream: o motor não usa mais o stream
    PlayerIdle,     // player: nada mais tocando nesse player
    Underrun,       // player, deck, token
    SfxStarted,     // token, deck = voz
    SfxEnded,       // token, stream: a voz não usa mais os dados/stream
    PreviewEnded,   // token, stream
    StreamSwapped,  // player, deck, token, stream que o motor largou; value = 1 se a busca valeu (largou o antigo)
};

struct EngineEvent {
    EventType type{};
    uint8_t player = 0;
    uint8_t deck = 0;
    float value = 0.0f;
    uint64_t token = 0;
    uint64_t tokenOut = 0;
    uint64_t frameTime = 0;
    TrackStream *stream = nullptr;
};

// ---- Snapshot de estado (motor → interface, ~30×/s) ----------------------

struct MeterValues {
    float peak[2]{0.0f, 0.0f}; // pico com retenção/queda
    float rms[2]{0.0f, 0.0f};
};

struct DeckSnapshot {
    DeckState state = DeckState::Empty;
    uint64_t token = 0;
    int64_t positionFrames = 0; // desde o cue_in
    int64_t lengthFrames = 0;   // do cue_in ao cue_out
    int64_t introFrames = 0;
    float envelope = 1.0f;
};

struct EngineSnapshot {
    uint64_t frameTime = 0;
    uint64_t cycles = 0;
    int sampleRate = 0;
    float cpuLoad = 0.0f; // fração do período usada pelo callback
    uint64_t underruns = 0;
    uint64_t tapOverflows = 0;
    DeckSnapshot decks[kNumPlayers][kDecksPerPlayer];
    int currentDeck[kNumPlayers]{0, 0};
    MeterValues sources[kNumSources];
    MeterValues buses[kNumBuses];
    float crossfaderGain[kNumPlayers]{1.0f, 1.0f};
    float crossfader = 0.0f;
    float duckGain[kNumSources]{1, 1, 1, 1, 1, 1}; // redução atual pelo ducking (1 = nenhuma)
    MeterValues micInput;  // VU de entrada do mic (depois do ganho, antes do fader)
    bool micOpen = false;
    bool micGateOpen = false;
    bool duckActive = false;
    bool cue[kNumSources]{};
    struct SfxVoice {
        uint64_t token = 0; // 0 = livre
        int64_t position = 0;
        int64_t length = 0; // 0 = desconhecido (do disco)
        bool loop = false;
    } sfx[kMaxSfxVoices];
    DspMeters dspStream; // redução de ganho da cadeia do ar (medidores do painel DSP)
    uint64_t previewToken = 0;
    int64_t previewPosition = 0;
    int64_t previewLength = 0;
    OutputMode outputs[kNumSources]{};
    // Quantos frames seguidos o barramento de streaming está em silêncio.
    int64_t streamSilentFrames = 0;
    bool streamHasSources = false; // alguma fonte tocando com saída para o streaming
};

} // namespace brs
