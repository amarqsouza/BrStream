// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — motor de áudio: decks, mixer, barramentos e medição.
//
// O callback (process) segue as regras de tempo real da seção 4.1: não aloca,
// não trava, não faz I/O. A interface fala com o motor só por comandos
// (post), lê o estado por snapshot (updateSnapshot/snapshot) e recebe
// eventos (pollEvent).
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "dsp/Curves.h"
#include "engine/EngineTypes.h"
#include "engine/RingBuffer.h"

namespace brs {

class TrackStream;

class AudioEngine {
public:
    // Ponteiros das portas de um ciclo. Qualquer um pode ser nulo.
    struct Io {
        int nframes = 0;
        const float *micL = nullptr, *micR = nullptr;
        const float *lineL = nullptr, *lineR = nullptr;
        float *streamL = nullptr, *streamR = nullptr;
        float *mainL = nullptr, *mainR = nullptr;
        float *monL[kMaxMonitors]{};
        float *monR[kMaxMonitors]{};
    };

    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine &) = delete;
    AudioEngine &operator=(const AudioEngine &) = delete;

    // Aloca os buffers internos. Chamar antes de o backend iniciar, ou com ele parado.
    void prepare(int sampleRate, int maxFrames);
    int sampleRate() const { return m_sampleRate; }
    int maxFrames() const { return m_maxFrames; }

    // ---- Controle (threads que não são de áudio) ----
    bool post(const Command &cmd);
    bool pollEvent(EngineEvent &ev);
    // Pega o snapshot mais recente; devolve true se mudou.
    bool updateSnapshot();
    const EngineSnapshot &snapshot() const { return m_snapshot.readBuffer(); }

    // Saída do barramento de streaming para encoders/gravação (PCM estéreo
    // intercalado). Devolve o índice da tomada ou -1.
    int addTap(RingBuffer<float> *ring);
    // Remove a tomada e só volta quando o callback não a usa mais.
    void removeTap(int slot);

    uint64_t cycles() const { return m_cycles.load(std::memory_order_acquire); }
    // Cadeia DSP do ar (seção 5.7): no streaming sempre; na placa principal só
    // no uso "transmissor FM". Pode ser chamado com o motor rodando.
    bool setDsp(const DspParams &p, bool alsoOnMain);
    int dspLatencyFrames() const { return m_dspStream.latencyFrames(); }

    // Alguma fonte tocando com saída para o streaming (lido pelos encoders).
    bool streamActive() const { return m_streamActive.load(std::memory_order_acquire); }

    // O backend avisa se o callback está rodando (para removeTap não esperar à toa).
    void setRunning(bool running) { m_running.store(running, std::memory_order_release); }
    bool running() const { return m_running.load(std::memory_order_acquire); }

    // ---- Backend (thread de áudio) ----
    void process(const Io &io) noexcept;
    // Aplica os comandos pendentes (o process também faz isso).
    void drainCommands() noexcept;
    // Modo offline: todos os decks carregados têm dados para n quadros e as
    // tomadas têm espaço. Chamado pela thread de áudio, antes do process.
    bool offlineReady(int nframes) const noexcept;

private:
    struct DeckRt {
        TrackStream *stream = nullptr;
        uint64_t token = 0;
        DeckState state = DeckState::Empty;
        int64_t pos = 0;       // quadros desde o cue_in
        int64_t length = 0;    // cue_in → cue_out
        int64_t fadeOutAt = -1;
        int64_t intro = 0;
        bool noFade = false;
        int startOffset = 0;   // quadros de espera no ciclo em que começa
        int64_t fadeInLen = 0; // fade-in a partir de pos 0
        FadeCurve inCurve = FadeCurve::Linear;
        bool fadeOut = false;
        int64_t fadeOutStart = 0; // em pos
        int64_t fadeOutLen = 0;
        FadeCurve outCurve = FadeCurve::Linear;
        SmoothedGain transport;   // rampas curtas de pause/resume
        bool pausing = false;
        bool underrun = false;
        bool userStop = false; // terminou por Stop/Unload: não emenda a próxima
        TrackStream *seekStream = nullptr; // busca pendente: entra quando a rampa de saída zerar
        int64_t seekPos = 0;
        float gain = 1.0f;     // normalização por faixa (seção 5.7)
        float lastEnvelope = 1.0f;
    };

    struct SfxVoiceRt {
        uint64_t token = 0; // 0 = livre
        const float *data = nullptr;
        TrackStream *stream = nullptr;
        int64_t frames = 0;
        int64_t pos = 0;
        bool loop = false;
        bool duck = false;
        bool stopping = false;
        uint64_t startedAt = 0;
        SmoothedGain gain;
    };

    struct PreviewRt {
        TrackStream *stream = nullptr;
        uint64_t token = 0;
        int64_t pos = 0;
        int64_t length = 0;
        bool stopping = false;
        SmoothedGain gain;
    };

    struct PlayerRt {
        DeckRt decks[kDecksPerPlayer];
        int current = 0;
        bool autoAdvance = true;
        bool active = false;
    };

    void handle(const Command &cmd) noexcept;
    void startDeck(int p, int d, int offset) noexcept;
    void beginTransition(int p, int offset, bool hardCut, bool manual, int64_t duration) noexcept;
    void fadeOutDeck(DeckRt &d, int64_t frames, FadeCurve curve) noexcept;
    // Renderiza o deck; devolve o quadro do ciclo em que terminou (ou -1).
    int renderDeck(int p, int d, float *out, int n) noexcept;
    void renderPlayer(int p, float *out, int n) noexcept;
    void releaseDeck(int p, int d, bool error) noexcept;
    // Devolve um stream à thread principal (fila de eventos, com reserva se ela encher).
    void handOverStream(EventType type, int p, int d, uint64_t token, TrackStream *stream, float value) noexcept;
    void applySeek(int p, int d) noexcept;
    void pushEvent(const EngineEvent &ev) noexcept;
    void flushPendingReleases() noexcept;
    bool sourceIsSilent(int s) const noexcept;
    void applyOutput(int s, OutputMode mode, int monitor, int rampFrames) noexcept;
    void meter(const float *buf, int n, MeterValues &m) noexcept;
    void renderSfx(float *out, int n) noexcept;
    void releaseSfx(SfxVoiceRt &v) noexcept;
    void renderPreview(float *out, int n) noexcept;
    void releasePreview() noexcept;
    void renderMic(const Io &io, int n) noexcept;
    void updateCueRoutes(int rampFrames) noexcept;
    bool sourceProducing(int s) const noexcept;
    void publishSnapshot(int n, float load) noexcept;

    int m_sampleRate = 48000;
    int m_maxFrames = 0;
    uint64_t m_frameTime = 0;
    std::atomic<uint64_t> m_cycles{0};
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_streamActive{false};

    SpscQueue<Command> m_commands{1024};
    SpscQueue<EngineEvent> m_events{4096};
    std::mutex m_postMutex;
    std::mutex m_pollMutex;
    TripleBuffer<EngineSnapshot> m_snapshot;

    PlayerRt m_players[kNumPlayers];
    CrossfadeParams m_xfade;

    // Mixer
    SmoothedGain m_fader[kNumSources];
    SmoothedGain m_route[kNumSources][kNumBuses];
    SmoothedGain m_xfGain[kNumPlayers];
    SmoothedGain m_master;
    float m_crossfader = 0.0f;
    CrossfaderCurve m_xfCurve = CrossfaderCurve::Linear;
    bool m_xfOnMonitors = false;
    OutputMode m_output[kNumSources]{};
    int8_t m_outputMonitor[kNumSources]{};

    // Pré-escuta ("Ouvir") e placa de monitoramento padrão.
    bool m_cue[kNumSources]{};
    int m_cueBus = kBusMain;
    SmoothedGain m_cueRoute[kNumSources];

    // Ducking (seção 5.6): profundidade por fonte, ataque 300 ms, liberação 800 ms.
    bool m_duckEnabled = true;
    float m_duckDepth[kNumSources]{};   // ganho linear; < 0 = não abaixar
    SmoothedGain m_duck[kNumSources];
    bool m_duckActive = false;

    // Mic (seção 5.6.1)
    SmoothedGain m_micGain;
    SmoothedGain m_micOpen;
    bool m_micOpenFlag = false;
    bool m_micGateEnabled = false;
    float m_micGateThreshold = 0.00316f; // -50 dBFS
    int64_t m_micGateHold = 0;
    bool m_micGateOpen = false;
    MeterValues m_micInMeter;

    // DSP do ar
    struct DspUpdate {
        DspParams params;
        bool onMain = false;
    };
    SpscQueue<DspUpdate> m_dspQueue{8};
    std::mutex m_dspMutex;
    DspChain m_dspStream;
    DspChain m_dspMain;
    bool m_dspMainOn = false;

    // Vinhetas e preview
    SfxVoiceRt m_sfx[kMaxSfxVoices];
    bool m_sfxDuck = false;
    PreviewRt m_preview;

    // Medidores (atualizados no callback, copiados para o snapshot).
    MeterValues m_srcMeters[kNumSources];
    MeterValues m_busMeters[kNumBuses];
    float m_meterDecay = 0.99f;
    float m_rmsCoeff = 0.1f;
    int64_t m_streamSilent = 0;
    bool m_streamHasSources = false;
    uint64_t m_underruns = 0;
    uint64_t m_tapOverflows = 0;
    float m_cpuLoad = 0.0f;

    // Buffers de trabalho (alocados em prepare).
    std::vector<float> m_srcBuf[kNumSources]; // estéreo intercalado
    std::vector<float> m_busBuf[kNumBuses];
    std::vector<float> m_deckTmp;
    std::vector<float> m_gainTmp;
    std::vector<float> m_duckTmp;

    std::atomic<RingBuffer<float> *> m_taps[kMaxTaps]{};

    // Liberações que não couberam na fila de eventos.
    static constexpr int kPendingMax = 16;
    EngineEvent m_pending[kPendingMax];
    int m_pendingCount = 0;
};

} // namespace brs
