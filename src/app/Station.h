// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — a estação: junta motor, players, biblioteca, Auto DJ, vinhetas,
// saídas, envio e gravação. Usada pela interface e pelo modo --headless, e
// não depende das bibliotecas de mídia (elas vêm pelo MediaProvider).
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <array>
#include <map>
#include <memory>
#include <optional>

#include "app/Languages.h"
#include "app/MediaProvider.h"
#include "app/SfxBoard.h"
#include "automation/Playout.h"
#include "automation/EventScheduler.h"
#include "automation/PlaylistIO.h"
#include "automation/Rotation.h"
#include "engine/AudioBackend.h"
#include "engine/AudioEngine.h"
#include "library/Database.h"
#include "library/Importer.h"
#include "library/Library.h"
#include "stream/ServerConfig.h"
#include "stream/StatsRelay.h"
#include "stream/StreamOutput.h"

namespace brs {

class ScriptHost;

struct StationPaths {
    QString dbPath;         // ~/.local/share/brstream/brstream.db
    QString dataDir;        // ~/.local/share/brstream
    QString cacheDir;       // ~/.cache/brstream
    QString settingsFile;   // ~/.config/brstream/brstream.conf
    QStringList systemLocaleDirs;
    static StationPaths standard();
    // <prefixo>/share/brstream: ao lado do executável (bin/../share/brstream) se
    // existir, senão o prefixo de compilação. Vale para qualquer --prefix do deploy.sh.
    static QString sharedDir();
};

enum class DropImportMode { Import, Transient };

class Station : public QObject {
    Q_OBJECT
public:
    struct PlayerConfig {
        QString output = QStringLiteral("main_stream");
        LoopMode loop = LoopMode::Off;
        QueueEndAction endAction = QueueEndAction::Stop;
        QString endPlaylist;
        bool stopOtherOnStart = false;
        int stopOtherFadeMs = 3000;
        std::optional<double> duckDb; // vazio = não abaixar
        double fader = 1.0;
    };
    enum class OutputResult { Applied, NeedsConfirmation, Invalid };
    enum class AirStatus { Error, SilenceOnAir, Connecting, OnAir, Standby, StudioOnly, Off };
    struct DropResult {
        int added = 0;
        int missing = 0;
        QStringList rejected;
        QStringList warnings;
        QStringList relocated;
    };
    struct Recovery {
        int player = 0;
        QueueEntry entry;
        int64_t positionMs = 0;
    };

    Station(MediaProvider &media, StationPaths paths, QObject *parent = nullptr);
    ~Station() override;

    bool open(QString *error = nullptr);
    bool startAudio(const QString &backend, QString *error = nullptr);
    void stopAudio();
    QString backendName() const { return m_backendName; }
    AudioBackend *backend() { return m_backend.get(); }
    uint64_t xruns() const { return m_backend ? m_backend->xruns() : 0; }

    // ---- Componentes ----
    MediaProvider &media() { return m_media; }
    AudioEngine &engine() { return m_engine; }
    Playout &playout() { return *m_playout; }
    QueueManager &player(int p) { return m_playout->player(p); }
    Library &library() { return *m_library; }
    Importer &importer() { return *m_importer; }
    SfxBoard &sfx() { return *m_sfx; }
    AutoDj &autoDj() { return *m_autoDj; }
    // "Trocar o clockwheel" (evento da agenda ou manual): -1 volta para a grade.
    void setClockOverride(int64_t clockwheelId, int minutes);
    std::optional<Clockwheel> activeClockwheel() const;
    RotationEngine &rotation() { return *m_rotation; }
    ClockwheelStore &clockwheels() { return *m_clocks; }
    EventScheduler &scheduler() { return *m_scheduler; }
    ScriptHost &scripts() { return *m_scripts; }
    LanguageManager &languages() { return *m_languages; }
    QSettings &settings() { return *m_settings; }
    const StationPaths &paths() const { return m_paths; }
    const EngineSnapshot &snapshot() const { return m_engine.snapshot(); }
    // Processa eventos e o estado na hora (os testes chamam; a interface usa o timer).
    void tick();

    // ---- Players (seção 5.4) ----
    const PlayerConfig &playerConfig(int p) const { return m_cfg[size_t(p)]; }
    // Troca a saída. Ir ao ar com o player tocando pede confirmação (5.3.1).
    OutputResult setPlayerOutput(int p, const QString &output, bool confirmed = false);
    void setLoopMode(int p, LoopMode m);
    void setEndAction(int p, QueueEndAction a, const QString &playlist = {});
    void setStopOtherOnStart(int p, bool on, int fadeMs);
    void setDuckDepth(Source s, std::optional<double> db);
    void setFader(Source s, double gain);
    double fader(Source s) const;
    void setCue(int p, bool on); // botão "Ouvir"
    // Restante (ms) da faixa no ar no player; -1 se nada.
    int64_t remainingMs(int p) const;

    // ---- Mixer e crossfader (seção 5.4.1) ----
    void setCrossfader(float x, int rampMs = 0);
    float crossfader() const { return m_crossfader; }
    void setCrossfaderCurve(CrossfaderCurve c);
    CrossfaderCurve crossfaderCurve() const { return m_xfCurve; }
    void setCrossfaderOnMonitors(bool on);
    void setMaster(double gain);
    double master() const { return m_master; }
    int crossfadeMs() const { return m_crossfadeMs; }
    void setCrossfade(int ms, FadeCurve out = FadeCurve::Log, FadeCurve in = FadeCurve::Linear);

    // ---- Cadeia DSP do ar (5.7) ----
    const DspParams &dspParams() const { return m_dsp; }
    void setDspParams(const DspParams &p);
    // Presets: os incluídos ("neutral", "light", "loud") e os salvos pelo usuário.
    QStringList dspPresetNames() const;
    static QString dspPresetLabel(const QString &name);
    bool loadDspPreset(const QString &name);
    bool saveDspPreset(const QString &name, QString *error = nullptr);
    bool deleteDspPreset(const QString &name);
    QString dspPresetsDir() const { return m_paths.dataDir + QStringLiteral("/dsp_presets"); }
    // A placa principal alimenta um transmissor FM: o DSP do ar vale nela também.
    bool mainCardIsTransmitter() const;

    // ---- Voice FX (5.6 / 5.6.1) ----
    void setMicOpen(bool open);
    bool micOpen() const { return m_micOpen; }
    void setMicGainDb(double db); // -12..+24
    double micGainDb() const { return m_micGainDb; }
    void setMicGate(bool on);
    bool micGate() const { return m_micGate; }
    void setDuckEnabled(bool on);
    bool duckEnabled() const { return m_duckEnabled; }
    OutputResult setSourceOutput(Source s, const QString &output, bool confirmed = false);
    QString sourceOutput(Source s) const { return m_outputs[size_t(s)]; }

    // ---- Placas (5.3) ----
    QList<AudioDevice> devices() const;
    QString mainDevice() const { return m_mainDevice; }
    // A placa principal escolhida não está ligada: a saída principal fica muda.
    bool mainDeviceMissing() const { return m_mainMissing; }
    // Repete os avisos de placas ausentes: os do começo saem antes de a janela existir.
    void announceMissingDevices();
    void setMainDevice(const QString &id);
    // Placa de monitoramento padrão ("main" = placa principal).
    QString monitorDevice() const { return m_monitorDevice; }
    void setMonitorDevice(const QString &id);
    static QString outputLabel(const QString &output);
    // Entradas físicas do computador (seção 5.3), para o microfone (painel Voice FX)
    // e a linha (mixer). A escolha guardada é o id da entrada; vazia = automática
    // (a primeira da lista; padrão do mic) ou kInputManual = não ligar, ligações
    // à mão no qpwgraph (padrão da linha).
    static constexpr const char *kInputManual = "manual";
    QList<AudioDevice> inputDevices() const;
    QString inputChoice(AudioInput which) const { return m_inputChoice[size_t(which)]; }
    void setInputChoice(AudioInput which, const QString &id);
    // A entrada ligada de fato (vazia = nenhuma) e se a escolhida sumiu.
    QString inputDevice(AudioInput which) const;
    bool inputMissing(AudioInput which) const { return m_inputMissing[size_t(which)]; }

    // ---- Filas, drops e playlists ----
    DropResult dropOnQueue(int p, const QStringList &paths, int row, DropImportMode mode = DropImportMode::Import);
    DropResult dropOnPlayer(int p, const QStringList &paths, DropImportMode mode = DropImportMode::Import);
    int enqueueTracks(int p, const std::vector<int64_t> &trackIds, int row);
    // Uma faixa da categoria no topo ou no fim da fila (scripts: Cat['x'].QueueTop/QueueBottom).
    bool queueFromCategory(int p, int64_t categoryId, SelectionMethod method, bool enforceRules, bool top,
                           const QString &addedBy = QStringLiteral("script"));
    bool openPlaylist(int p, const QString &path, bool replace, QStringList *warnings = nullptr);
    bool savePlaylist(int p, const QString &path, const std::vector<uint64_t> &onlyIds = {}, QString *error = nullptr);
    // Move/copia itens entre as filas (arrastar move; Ctrl+arrastar copia).
    bool transfer(int from, int to, const std::vector<uint64_t> &ids, int row, bool copy);
    QString playlistsDir() const;

    // ---- Preview (escuta prévia) ----
    void preview(const QString &path, int64_t fromMs = 0);
    void stopPreview();
    bool previewing() const { return m_previewStream != nullptr; }

    // ---- Auto DJ (7.2) ----
    void setAutoDjEnabled(bool on);
    bool autoDjEnabled() const { return m_autoDj->enabled(); }
    int autoDjPlayer() const { return m_autoPlayer; }
    void setAutoDjPlayer(int p);

    // ---- Transmissão (vários encoders, seção 12) e gravação ----
    std::vector<EncoderConfig> encoders() const { return m_library->encoders(); }
    int64_t saveEncoder(EncoderConfig &e);
    bool removeEncoder(int64_t id);
    bool startEncoder(int64_t id, QString *error = nullptr);
    void stopEncoder(int64_t id);
    // Liga todos os encoders habilitados; devolve quantos ligaram.
    int startAllEncoders(QStringList *errors = nullptr);
    void stopAllEncoders();
    bool encoderRunning(int64_t id) const;
    StreamOutput::Stats encoderStats(int64_t id) const;
    QStringList encoderFormats() const { return m_media.encoderFormats(); }
    static QString formatLabel(const QString &format);
    // Encoder avulso, fora do banco (modo headless, testes): devolve a chave (negativa) ou 0.
    int64_t startAdhocEncoder(const QString &format, const ServerConfig &cfg, QString *error = nullptr);
    std::vector<int64_t> runningEncoderIds() const;
    // Atalho: um encoder MP3 avulso.
    bool startStream(const ServerConfig &cfg, QString *error = nullptr)
    {
        return startAdhocEncoder(QStringLiteral("mp3"), cfg, error) != 0;
    }
    void stopStream() { stopAllEncoders(); }
    bool streaming() const;
    // Estado do encoder "principal" (o primeiro ligado) — para o status geral, use airStatus().
    StreamOutput::Stats streamStats() const;
    void setStandbyTolerance(int seconds) { m_standbySecs = seconds; }
    bool startRecording(const QString &dir, bool splitHourly, QString *error = nullptr);
    void stopRecording();
    bool recording() const { return m_recorder && m_recorder->isStarted(); }
    QString recordingFile() const;

    AirStatus airStatus() const;
    // Ouvintes (soma dos servidores dos encoders ligados) e o pico.
    int listeners() const { return m_listeners; }
    int listenerPeak() const { return m_listenerPeak; }
    void pollListeners();
    int silenceAlertSeconds() const { return m_silenceAlertSecs; }

    // ---- Recuperação após queda (5.8) ----
    std::vector<Recovery> pendingRecovery() const { return m_recovery; }
    void resolveRecovery(bool resume);
    void saveStateNow();

    // Bipe curto na placa de monitoramento (aviso de ERRO / SILÊNCIO NO AR).
    void beep();

    int tracksPlayed() const { return m_tracksPlayed; }
    // --no-connect: vale só para esta execução. Chame antes do startAudio().
    void setAutoConnect(bool on) { m_autoConnect = on; }
    int watchdogRestarts() const { return m_watchdogRestarts; }

Q_SIGNALS:
    void queueChanged(int player);
    void trackStarted(int player, const brs::QueueEntry &entry);
    void playerIdle(int player);
    void snapshotUpdated();
    void message(const QString &level, const QString &text);
    void outputsChanged();
    void devicesChanged();
    void silenceAlert(bool on);
    void autoDjChanged(bool on);
    void autoDjOutputWarning(int player);
    void recoveryAvailable();
    void sfxChanged();
    void mixerChanged();
    void libraryChanged();
    void dspChanged();
    void encodersChanged();
    void clockOverrideChanged();
    void listenersChanged(int current, int peak);

private:
    void setupPlayer(int p);
    void onTrackStarted(int p, const QueueEntry &e);
    void onEngineEvent(const EngineEvent &ev);
    void onAnalyzed(const QString &path, int64_t trackId, const TrackInfo &info);
    void slowTick();
    void watchdog();
    void refreshDevices();
    bool applyOutput(Source s, const QString &output);
    int monitorSlot(const QString &deviceId);
    bool outputIsLive(Source s) const;
    QString metadataFor(const QueueEntry &e) const;
    std::vector<QueueEntry> resolveDrop(const QStringList &paths, DropImportMode mode, DropResult &res);
    void loadConfig();
    void saveConfig(int p);
    void scheduleQueueSave();
    std::vector<PlayMark> plannedMarks(int p) const;
    int64_t queueEndMs(int p) const;

    MediaProvider &m_media;
    StationPaths m_paths;
    std::unique_ptr<QSettings> m_settings;
    AudioEngine m_engine;
    std::unique_ptr<AudioBackend> m_backend;
    QString m_backendName;
    std::unique_ptr<Playout> m_playout;
    Database m_db;
    std::unique_ptr<Library> m_library;
    std::unique_ptr<Importer> m_importer;
    std::unique_ptr<RotationEngine> m_rotation;
    std::unique_ptr<ClockwheelStore> m_clocks;
    std::unique_ptr<AutoDj> m_autoDj;
    struct PendingPlayNow {
        uint64_t entryId = 0;
        bool interrupt = false;
        int64_t sinceMs = 0;
    };
    std::array<std::optional<PendingPlayNow>, kNumPlayers> m_playNow;
    std::unique_ptr<EventScheduler> m_scheduler;
    std::unique_ptr<ScriptHost> m_scripts;
    bool m_autostartDone = false;
    std::unique_ptr<SfxBoard> m_sfx;
    std::unique_ptr<LanguageManager> m_languages;
    std::map<int64_t, std::unique_ptr<StreamOutput>> m_encoders; // encoders ligados
    std::unique_ptr<StreamOutput> m_recorder;
    class FileSink *m_recorderSink = nullptr;
    QTimer m_timer;
    QTimer m_slowTimer;
    QTimer m_saveTimer;
    QTimer m_statsTimer;
    StatsRelay *m_stats = nullptr;
    int m_listeners = 0;
    int m_listenerPeak = 0;
    std::map<int64_t, ServerConfig> m_adhocTargets; // encoders avulsos (chaves negativas)
    std::map<int64_t, ListenerStats> m_listenerStats;

    std::array<PlayerConfig, kNumPlayers> m_cfg;
    std::array<QString, kNumSources> m_outputs;
    std::array<bool, kNumSources> m_deviceMissing{};
    std::array<QString, kNumInputs> m_inputChoice;
    std::array<bool, kNumInputs> m_inputMissing{};
    void applyInput(AudioInput which, bool announce);
    std::array<int64_t, kNumPlayers> m_historyId{-1, -1};
    std::array<bool, kNumPlayers> m_handoverDone{};
    std::array<std::vector<QueueEntry>, kNumPlayers> m_runHistory;
    QHash<QString, int> m_monitorSlots;
    QString m_mainDevice;
    bool m_mainMissing = false;
    void checkMainDevice(bool announce);
    QString mainMissingText() const;
    QString inputMissingText(AudioInput which) const;
    QString m_monitorDevice = QStringLiteral("main");
    float m_crossfader = 0.0f;
    CrossfaderCurve m_xfCurve = CrossfaderCurve::Linear;
    double m_master = 1.0;
    int m_crossfadeMs = 4000;
    DspParams m_dsp = DspParams::preset(QStringLiteral("neutral"));
    bool m_micOpen = false;
    double m_micGainDb = 0.0;
    bool m_micGate = false;
    bool m_duckEnabled = true;
    std::array<double, kNumSources> m_faders{1, 1, 1, 1, 0, 1};
    int m_autoPlayer = 0;
    int m_standbySecs = 300;
    int m_silenceAlertSecs = 10;
    bool m_silenceAlertOn = false;
    QString m_lastMeta;
    int m_tracksPlayed = 0;
    int m_watchdogRestarts = 0;
    uint64_t m_lastCycles = 0;
    qint64 m_lastCycleChangeMs = 0; // no m_watchClock, que não pula quando a hora é acertada
    qint64 m_lastWatchMs = 0;
    QElapsedTimer m_watchClock;
    bool m_autoConnect = true;
    std::vector<Recovery> m_recovery;
    std::unique_ptr<TrackStream> m_previewStream;
    uint64_t m_previewToken = 0;
    bool m_opened = false;
};

QString historySource(const QueueEntry &e);
float normalizationGain(double lufs, double peakDb);

} // namespace brs
