// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/Station.h"

#include "app/ScriptHost.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QPointer>
#include <QStandardPaths>
#include <QThread>

#include <cmath>

#include "automation/QueueEntryJson.h"
#include "automation/Schedule.h"
#include "decode/TrackStream.h"
#include "library/WaveformCache.h"
#include "encode/Encoder.h"
#include "library/Playlist.h"
#include "stream/FileSink.h"
#include "stream/StreamSink.h"

namespace brs {

StationPaths StationPaths::standard()
{
    StationPaths p;
    const QString home = QDir::homePath();
    const QString data = qEnvironmentVariable("XDG_DATA_HOME", home + QStringLiteral("/.local/share"));
    const QString cache = qEnvironmentVariable("XDG_CACHE_HOME", home + QStringLiteral("/.cache"));
    const QString config = qEnvironmentVariable("XDG_CONFIG_HOME", home + QStringLiteral("/.config"));
    p.dataDir = data + QStringLiteral("/brstream");
    p.dbPath = p.dataDir + QStringLiteral("/brstream.db");
    p.cacheDir = cache + QStringLiteral("/brstream");
    p.settingsFile = config + QStringLiteral("/brstream/brstream.conf");
    p.systemLocaleDirs << sharedDir() + QStringLiteral("/locales");
#ifdef BRSTREAM_SOURCE_LOCALES
    p.systemLocaleDirs << QStringLiteral(BRSTREAM_SOURCE_LOCALES); // execução a partir da pasta de build
#endif
    return p;
}

QString StationPaths::sharedDir()
{
    const QString besideExe =
        QDir(QCoreApplication::applicationDirPath() + QStringLiteral("/../share/brstream")).canonicalPath();
    if (!besideExe.isEmpty())
        return besideExe;
    return QStringLiteral(BRSTREAM_PREFIX "/share/brstream");
}

QString historySource(const QueueEntry &e)
{
    if (e.addedBy == QLatin1String("auto") || e.addedBy == QLatin1String("emergency"))
        return QStringLiteral("auto");
    if (e.addedBy == QLatin1String("drop"))
        return QStringLiteral("drop");
    if (e.addedBy == QLatin1String("script"))
        return QStringLiteral("script");
    return QStringLiteral("manual");
}

float normalizationGain(double lufs, double peakDb)
{
    if (lufs > -0.5 || lufs < -70.0)
        return 1.0f;
    double g = std::clamp(-18.0 - lufs, -12.0, 12.0);
    g = std::min(g, -1.0 - peakDb);
    return float(std::pow(10.0, g / 20.0));
}

namespace {
OutputMode modeOf(const QString &out)
{
    if (out == QLatin1String("main"))
        return OutputMode::Main;
    if (out == QLatin1String("main_stream"))
        return OutputMode::MainStream;
    if (out == QLatin1String("stream"))
        return OutputMode::Stream;
    if (out.startsWith(QLatin1String("monitor:")))
        return OutputMode::Monitor;
    return OutputMode::None;
}
bool hasStream(const QString &out) { return outputHasStream(modeOf(out)); }
} // namespace

// ---------------------------------------------------------------------------

Station::Station(MediaProvider &media, StationPaths paths, QObject *parent)
    : QObject(parent), m_media(media), m_paths(std::move(paths))
{
    m_settings = std::make_unique<QSettings>(m_paths.settingsFile, QSettings::IniFormat);
    m_playout = std::make_unique<Playout>(m_engine, [this](const QString &p) { return m_media.decoder(p); });
    for (int p = 0; p < kNumPlayers; ++p)
        setupPlayer(p);
    m_playout->onEvent = [this](const EngineEvent &ev) { onEngineEvent(ev); };
    m_sfx = std::make_unique<SfxBoard>(m_engine, m_media);
    m_languages = std::make_unique<LanguageManager>(m_paths.systemLocaleDirs, m_paths.dataDir + QStringLiteral("/locales"));

    m_outputs = {QStringLiteral("main_stream"), QStringLiteral("main_stream"), QStringLiteral("main_stream"),
                 QStringLiteral("stream"),      QStringLiteral("main_stream"), QStringLiteral("main")};

    m_timer.setInterval(33); // ~30×/s
    connect(&m_timer, &QTimer::timeout, this, &Station::tick);
    m_slowTimer.setInterval(500);
    connect(&m_slowTimer, &QTimer::timeout, this, &Station::slowTick);
    m_stats = new StatsRelay(this);
    connect(&m_statsTimer, &QTimer::timeout, this, &Station::pollListeners);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(300);
    connect(&m_saveTimer, &QTimer::timeout, this, &Station::saveStateNow);
}

Station::~Station()
{
    // Os scripts param primeiro: as corrotinas chamam a estação.
    m_scripts.reset();
    m_timer.stop();
    m_slowTimer.stop();
    if (m_opened)
        saveStateNow();
    if (m_importer)
        m_importer->cancelAll();
    stopStream();
    stopRecording();
    stopAudio();
}

void Station::setupPlayer(int p)
{
    QueueManager &q = m_playout->player(p);
    q.onQueueChanged = [this, p] {
        scheduleQueueSave();
        Q_EMIT queueChanged(p);
    };
    q.onTrackStarted = [this, p](const QueueEntry &e) { onTrackStarted(p, e); };
    q.onTrackEnded = [this, p](const QueueEntry &, bool error) {
        if (m_historyId[size_t(p)] >= 0 && m_library)
            m_library->endHistory(m_historyId[size_t(p)], QDateTime::currentMSecsSinceEpoch());
        if (error)
            Q_EMIT message(QStringLiteral("warning"), tr("Player %1: file failed while playing; skipped").arg(p + 1));
    };
    q.onTrackFailed = [this, p](const QueueEntry &e, const QString &err) {
        Q_EMIT message(QStringLiteral("warning"), tr("Player %1: skipped %2 (%3)").arg(p + 1).arg(e.path, err));
    };
    q.onIdle = [this, p] { Q_EMIT playerIdle(p); };
    q.onPlayerStarted = [this, p] {
        // "Ao iniciar este player, encerrar o outro com fade de N s" (seção 5.4).
        const PlayerConfig &c = m_cfg[size_t(p)];
        if (c.stopOtherOnStart && player(1 - p).isPlaying())
            player(1 - p).stop(c.stopOtherFadeMs);
    };
    q.onQueueDrained = [this, p] {
        const PlayerConfig &c = m_cfg[size_t(p)];
        if (c.endAction == QueueEndAction::Restart) {
            std::vector<QueueEntry> again = m_runHistory[size_t(p)];
            m_runHistory[size_t(p)].clear();
            for (auto &e : again) {
                e.id = 0;
                player(p).autoAppend(e);
            }
        } else if (c.endAction == QueueEndAction::LoadPlaylist && !c.endPlaylist.isEmpty()) {
            QStringList w;
            openPlaylist(p, c.endPlaylist, false, &w);
        }
    };
}

bool Station::open(QString *error)
{
    QDir().mkpath(m_paths.dataDir);
    QDir().mkpath(m_paths.cacheDir);
    QDir().mkpath(playlistsDir());
    QDir().mkpath(m_paths.dataDir + QStringLiteral("/locales"));
    if (!m_db.openSqlite(m_paths.dbPath, error))
        return false;
    m_library = std::make_unique<Library>(m_db);
    m_importer = std::make_unique<Importer>(*m_library, m_media, this);
    m_importer->onDone = [this](const QString &path, int64_t id, const TrackInfo &info) { onAnalyzed(path, id, info); };
    m_rotation = std::make_unique<RotationEngine>(*m_library);
    m_clocks = std::make_unique<ClockwheelStore>(*m_library);
    m_autoDj = std::make_unique<AutoDj>(*m_library, *m_rotation, *m_clocks);
    m_autoDj->loadPlaylist = [this](const QString &path) {
        PlaylistLoad pl;
        loadPlaylistEntries(path, pl);
        return pl.entries;
    };
    m_sfx->load(*m_library);
    // A configuração de servidor único da Fase 0 vira o primeiro encoder.
    if (m_library->encoders().empty() && m_settings->contains(QStringLiteral("stream/host"))) {
        EncoderConfig e;
        e.name = tr("Main");
        e.target = ServerConfig::load(*m_settings, QStringLiteral("stream"));
        e.bitrateKbps = e.target.bitrateKbps;
        m_library->saveEncoder(e);
    }
    m_scheduler = std::make_unique<EventScheduler>(*m_library, this);
    m_scripts = std::make_unique<ScriptHost>(*this);
    QDir().mkpath(m_scripts->scriptsDir());
    m_scheduler->onFire = [this](const ScheduledEvent &e) {
        Q_EMIT message(QStringLiteral("info"), tr("Event: %1").arg(e.name));
        switch (e.action) {
        case ScheduledEvent::Action::LoadPlaylist: {
            QStringList w;
            openPlaylist(e.player, e.path, e.replace, &w);
            if (e.playNow)
                player(e.player).play();
            break;
        }
        case ScheduledEvent::Action::StartAutoDj: setAutoDjEnabled(true); break;
        case ScheduledEvent::Action::StopAutoDj: setAutoDjEnabled(false); break;
        case ScheduledEvent::Action::InsertTrack:
            dropOnQueue(e.player, {e.path}, 0, DropImportMode::Transient);
            break;
        case ScheduledEvent::Action::InsertCategory: {
            const int64_t now = QDateTime::currentMSecsSinceEpoch();
            std::optional<QueueEntry> q = m_autoDj->categoryEntry(e.refId, now, plannedMarks(e.player));
            for (const QString &l : m_autoDj->takeLog())
                Q_EMIT message(QStringLiteral("warning"), l);
            if (q) {
                q->addedBy = QStringLiteral("event");
                player(e.player).insert(0, std::move(*q));
            } else {
                Q_EMIT message(QStringLiteral("warning"), tr("Event \"%1\": no track available in the category").arg(e.name));
            }
            break;
        }
        case ScheduledEvent::Action::PlayNow: {
            // Entra no topo e toca assim que estiver carregada no deck livre.
            dropOnQueue(e.player, {e.path}, 0, DropImportMode::Transient);
            const auto &q = player(e.player).entries();
            if (!q.empty())
                m_playNow[size_t(e.player)] = PendingPlayNow{q.front().id, e.interrupt, QDateTime::currentMSecsSinceEpoch()};
            break;
        }
        case ScheduledEvent::Action::SetClockwheel: {
            std::optional<Clockwheel> cw = m_clocks->byId(e.refId);
            if (!cw) {
                Q_EMIT message(QStringLiteral("warning"), tr("Event \"%1\": clockwheel not found").arg(e.name));
                break;
            }
            setClockOverride(e.refId, e.minutes);
            break;
        }
        case ScheduledEvent::Action::StartEncoder:
            if (e.refId < 0) {
                QStringList errors;
                startAllEncoders(&errors);
                for (const QString &err : errors)
                    Q_EMIT message(QStringLiteral("error"), err);
            } else {
                QString err;
                if (!startEncoder(e.refId, &err))
                    Q_EMIT message(QStringLiteral("error"), err);
            }
            break;
        case ScheduledEvent::Action::StopEncoder:
            if (e.refId < 0)
                stopAllEncoders();
            else
                stopEncoder(e.refId);
            break;
        case ScheduledEvent::Action::StartRecording: {
            QString err;
            const QString dir = e.path.isEmpty() ? m_settings->value(QStringLiteral("recording/dir"),
                                                                     QDir::homePath() + QStringLiteral("/Gravações")).toString()
                                                 : e.path;
            if (!recording() && !startRecording(dir, m_settings->value(QStringLiteral("recording/split_hourly"), false).toBool(), &err))
                Q_EMIT message(QStringLiteral("error"), err);
            break;
        }
        case ScheduledEvent::Action::StopRecording: stopRecording(); break;
        case ScheduledEvent::Action::RunScript: {
            QString err;
            if (!m_scripts->runFile(e.path, &err))
                Q_EMIT message(QStringLiteral("error"), tr("Event \"%1\": %2").arg(e.name, err));
            break;
        }
        case ScheduledEvent::Action::Custom: break;
        }
    };
    loadConfig();

    // Recuperação: as filas voltam; a faixa interrompida fica para o usuário decidir.
    for (int p = 0; p < kNumPlayers; ++p) {
        for (auto e : m_library->loadQueue(p)) {
            e.id = 0;
            player(p).autoAppend(e);
        }
        if (auto st = m_library->playerState(p); st && !st->currentJson.isEmpty()) {
            Recovery r;
            r.player = p;
            r.entry = entryFromJson(QJsonDocument::fromJson(st->currentJson.toUtf8()).object());
            r.positionMs = st->currentPosMs;
            if (!r.entry.path.isEmpty())
                m_recovery.push_back(r);
        }
    }
    m_opened = true;
    // Agenda: "executar se perdido" conta desde a última vez que o programa rodou.
    const QDateTime lastRun = QDateTime::fromMSecsSinceEpoch(m_library->setting(QStringLiteral("app.last_alive"), 0).toLongLong());
    m_scheduler->start(lastRun.toMSecsSinceEpoch() > 0 ? lastRun : QDateTime());
    m_statsTimer.start(1000 * std::max(5, m_settings->value(QStringLiteral("stream/stats_interval"), 30).toInt()));
    if (!m_recovery.empty()) {
        if (m_settings->value(QStringLiteral("recovery/auto_resume"), false).toBool())
            QTimer::singleShot(0, this, [this] { resolveRecovery(true); });
        else
            QTimer::singleShot(0, this, [this] { Q_EMIT recoveryAvailable(); });
    }
    // Idioma: o salvo, ou o do sistema na primeira execução.
    const QString lang = m_settings->value(QStringLiteral("general/language"), m_languages->defaultLanguage()).toString();
    m_languages->apply(lang);
    m_slowTimer.start();
    return true;
}

void Station::loadConfig()
{
    QSettings &s = *m_settings;
    m_crossfadeMs = s.value(QStringLiteral("mixer/crossfade_ms"), 4000).toInt();
    {
        const QByteArray js = s.value(QStringLiteral("dsp/params")).toByteArray();
        if (!js.isEmpty())
            m_dsp = DspParams::fromJson(QJsonDocument::fromJson(js).object());
    }
    m_xfCurve = CrossfaderCurve(s.value(QStringLiteral("mixer/crossfader_curve"), 0).toInt());
    m_standbySecs = s.value(QStringLiteral("stream/standby_seconds"), 300).toInt();
    m_silenceAlertSecs = s.value(QStringLiteral("stream/silence_alert_seconds"), 10).toInt();
    m_mainDevice = s.value(QStringLiteral("audio/main_device")).toString();
    m_monitorDevice = s.value(QStringLiteral("audio/monitor_device"), QStringLiteral("main")).toString();
    m_autoPlayer = s.value(QStringLiteral("autodj/player"), 0).toInt();
    m_duckEnabled = s.value(QStringLiteral("voicefx/duck_enabled"), true).toBool();
    m_micGate = s.value(QStringLiteral("voicefx/gate"), false).toBool();
    m_micGainDb = s.value(QStringLiteral("voicefx/gain_db"), 0.0).toDouble();
    m_inputChoice[size_t(AudioInput::Mic)] = s.value(QStringLiteral("voicefx/input")).toString();
    m_inputChoice[size_t(AudioInput::Line)] = s.value(QStringLiteral("mixer/line_input"), QLatin1String(kInputManual)).toString();
    // Uso da placa principal: "studio" (padrão) põe o mic só no streaming.
    const bool transmitter = s.value(QStringLiteral("audio/main_card_use"), QStringLiteral("studio")).toString()
                             == QLatin1String("transmitter");
    m_outputs[size_t(Source::Mic)] = s.value(QStringLiteral("voicefx/output"),
                                             transmitter ? QStringLiteral("main_stream") : QStringLiteral("stream"))
                                         .toString();
    m_outputs[size_t(Source::Sfx)] = s.value(QStringLiteral("sfx/output"), QStringLiteral("main_stream")).toString();
    m_faders[size_t(Source::Sfx)] = s.value(QStringLiteral("sfx/fader"), 1.0).toDouble();
    m_faders[size_t(Source::Mic)] = s.value(QStringLiteral("voicefx/fader"), 1.0).toDouble();

    for (int p = 0; p < kNumPlayers; ++p) {
        PlayerConfig c;
        if (p == 1)
            c.duckDb = -6.0;
        else
            c.duckDb = -12.0;
        if (auto st = m_library->playerState(p)) {
            c.output = st->output.isEmpty() ? c.output : st->output;
            c.loop = LoopMode(st->loopMode);
            c.endAction = QueueEndAction(st->onQueueEnd);
            c.endPlaylist = st->endPlaylist;
            c.stopOtherOnStart = st->stopOtherOnStart;
            c.stopOtherFadeMs = st->stopOtherFadeMs > 0 ? st->stopOtherFadeMs : 3000;
            c.duckDb = st->duckDb;
            c.fader = st->fader;
        }
        m_cfg[size_t(p)] = c;
        m_outputs[size_t(p)] = c.output;
        m_faders[size_t(p)] = c.fader;
        player(p).setLoopMode(c.loop);
        player(p).setEndAction(c.endAction, c.endPlaylist);
    }
    const qlonglong emerg = m_library->setting(QStringLiteral("autodj.emergency_category"), -1).toLongLong();
    m_autoDj->setEmergencyCategory(emerg);
    m_autoDj->setMinQueue(m_library->setting(QStringLiteral("autodj.min_queue"), 3).toInt());
    SeparationRules r;
    r.titleMinutes = m_library->setting(QStringLiteral("rules.title_minutes"), 180).toInt();
    r.artistMinutes = m_library->setting(QStringLiteral("rules.artist_minutes"), 60).toInt();
    r.albumMinutes = m_library->setting(QStringLiteral("rules.album_minutes"), 30).toInt();
    m_rotation->setGlobalRules(r);
}

void Station::saveConfig(int p)
{
    if (!m_library)
        return;
    const PlayerConfig &c = m_cfg[size_t(p)];
    PlayerStateRecord st;
    if (auto old = m_library->playerState(p))
        st = *old;
    st.player = p;
    st.output = c.output;
    st.loopMode = int(c.loop);
    st.onQueueEnd = int(c.endAction);
    st.endPlaylist = c.endPlaylist;
    st.stopOtherOnStart = c.stopOtherOnStart;
    st.stopOtherFadeMs = c.stopOtherFadeMs;
    st.duckDb = c.duckDb;
    st.fader = c.fader;
    m_library->savePlayerState(st);
}

// ---------------------------------------------------------------------------
// Áudio

bool Station::startAudio(const QString &backend, QString *error)
{
    stopAudio();
    m_backend = m_media.backend(backend);
    m_backendName = backend;
    if (!m_backend) {
        if (error)
            *error = tr("unknown audio backend: %1").arg(backend);
        return false;
    }
    m_backend->setAutoConnect(m_autoConnect && m_settings->value(QStringLiteral("audio/auto_connect"), true).toBool());
    m_backend->setMainDevice(m_mainDevice); // antes de abrir: nada passa pela placa errada
    m_backend->onDevicesChanged = [this] {
        QMetaObject::invokeMethod(this, &Station::refreshDevices, Qt::QueuedConnection);
    };
    if (!m_backend->start(&m_engine)) {
        if (error)
            *error = m_backend->errorString();
        m_backend.reset();
        return false;
    }
    // Estado do mixer no motor novo.
    setCrossfade(m_crossfadeMs);
    m_engine.setDsp(m_dsp, mainCardIsTransmitter());
    setCrossfader(m_crossfader);
    setCrossfaderCurve(m_xfCurve);
    setMaster(m_master);
    setMicGainDb(m_micGainDb);
    setMicGate(m_micGate);
    setDuckEnabled(m_duckEnabled);
    for (int s = 0; s < kNumSources; ++s)
        setFader(Source(s), m_faders[size_t(s)]);
    for (int p = 0; p < kNumPlayers; ++p)
        setDuckDepth(playerSource(p), m_cfg[size_t(p)].duckDb);
    {
        const QVariant sfxDuck = m_settings->value(QStringLiteral("voicefx/sfx_duck_db"));
        setDuckDepth(Source::Sfx, sfxDuck.isValid() ? std::optional<double>(sfxDuck.toDouble()) : std::nullopt);
        setCrossfaderOnMonitors(m_settings->value(QStringLiteral("mixer/crossfader_on_monitors"), false).toBool());
    }
    m_mainMissing = false;
    checkMainDevice(true);
    m_inputMissing.fill(false);
    for (int i = 0; i < kNumInputs; ++i)
        applyInput(AudioInput(i), true);
    m_monitorSlots.clear();
    setMonitorDevice(m_monitorDevice);
    for (int s = 0; s < kNumSources; ++s)
        applyOutput(Source(s), m_outputs[size_t(s)]);
    m_lastCycles = m_engine.cycles();
    m_watchClock.start();
    m_lastWatchMs = m_lastCycleChangeMs = 0;
    m_timer.start();
    Q_EMIT message(QStringLiteral("info"), tr("Audio: %1, %2 Hz, %3 frames")
                                               .arg(backend)
                                               .arg(m_backend->sampleRate())
                                               .arg(m_backend->periodFrames()));
    // Scripts marcados para iniciar com o programa (uma vez, com o áudio já de pé).
    if (!m_autostartDone) {
        m_autostartDone = true;
        m_scripts->startAutostart();
    }
    return true;
}

void Station::stopAudio()
{
    m_timer.stop();
    if (m_backend)
        m_backend->stop();
    m_backend.reset();
}

void Station::tick()
{
    m_playout->poll();
    if (m_engine.updateSnapshot())
        Q_EMIT snapshotUpdated();
    // "Tocar já": quando a faixa do evento estiver no deck (ou depois de 10 s, de qualquer jeito).
    for (int p = 0; p < kNumPlayers; ++p) {
        auto &pn = m_playNow[size_t(p)];
        if (!pn)
            continue;
        QueueManager &q = player(p);
        const bool ready = q.isLoaded(pn->entryId);
        if (!ready && QDateTime::currentMSecsSinceEpoch() - pn->sinceMs < 10000 && q.indexOf(pn->entryId) >= 0)
            continue;
        if (q.isPlaying())
            q.next(pn->interrupt);
        else
            q.play();
        pn.reset();
    }
    // A próxima faixa já no deck fica travada quando a transição está perto.
    for (int p = 0; p < kNumPlayers; ++p) {
        const int64_t rem = remainingMs(p);
        player(p).setTransitionImminent(rem >= 0 && rem <= m_crossfadeMs + 2000);
        // "Continuar no outro player" ao terminar a fila: passagem com crossfade.
        const PlayerConfig &c = m_cfg[size_t(p)];
        if (c.endAction == QueueEndAction::ContinueOther && player(p).isPlaying() && player(p).pendingTracks() == 0
            && rem >= 0 && rem <= m_crossfadeMs && !m_handoverDone[size_t(p)]) {
            m_handoverDone[size_t(p)] = true;
            player(1 - p).play();
            player(p).next();
        }
    }
    watchdog();
}

int64_t Station::remainingMs(int p) const
{
    const EngineSnapshot &s = m_engine.snapshot();
    if (s.sampleRate <= 0)
        return -1;
    const DeckSnapshot &d = s.decks[p][s.currentDeck[p]];
    if (d.state != DeckState::Playing && d.state != DeckState::Paused)
        return -1;
    if (d.lengthFrames >= kUnknownLength)
        return -1;
    return (d.lengthFrames - d.positionFrames) * 1000 / s.sampleRate;
}

void Station::onEngineEvent(const EngineEvent &ev)
{
    switch (ev.type) {
    case EventType::Underrun:
        Q_EMIT message(QStringLiteral("warning"), tr("Underrun on player %1 (slow disk?)").arg(ev.player + 1));
        break;
    case EventType::SfxStarted:
    case EventType::SfxEnded:
        m_sfx->handleEvent(ev);
        Q_EMIT sfxChanged();
        break;
    case EventType::PreviewEnded:
        if (m_previewStream && ev.stream == m_previewStream.get())
            m_previewStream.reset();
        break;
    default:
        break;
    }
}

void Station::onTrackStarted(int p, const QueueEntry &e)
{
    ++m_tracksPlayed;
    m_handoverDone[size_t(p)] = false;
    m_runHistory[size_t(p)].push_back(e);
    const int64_t now = QDateTime::currentMSecsSinceEpoch();
    if (m_library) {
        if (m_historyId[size_t(p)] >= 0)
            m_library->endHistory(m_historyId[size_t(p)], now);
        HistoryRecord h;
        h.trackId = e.trackId;
        h.path = e.path;
        h.title = e.title;
        h.artist = e.artist;
        h.album = e.album;
        h.startedAt = now;
        h.source = historySource(e);
        h.player = p + 1;
        if (streaming())
            h.listeners = m_listeners; // ouvintes no começo da faixa (seção 12.5)
        m_historyId[size_t(p)] = m_library->addHistory(h);
        if (e.trackId >= 0)
            m_library->markPlayed(e.trackId, now);
    }
    // Metadados só do que vai ao ar.
    if (hasStream(m_outputs[size_t(p)]) && !m_deviceMissing[size_t(p)]) {
        m_lastMeta = metadataFor(e);
        for (auto &[id, out] : m_encoders)
            out->setMetadata(m_lastMeta);
    }
    scheduleQueueSave();
    Q_EMIT trackStarted(p, e);
}

QString Station::metadataFor(const QueueEntry &e) const
{
    // Jingles, comerciais e vinhetas de voz: texto fixo (seção 12.3).
    if (m_library && e.trackId >= 0) {
        const QString kind = m_library->kindOf(e.trackId);
        if (kind == QLatin1String("jingle") || kind == QLatin1String("ad") || kind == QLatin1String("voice"))
            return m_settings->value(QStringLiteral("stream/station_text"), QStringLiteral("BrStream")).toString();
    }
    QString s = m_settings->value(QStringLiteral("stream/metadata_format"), QStringLiteral("%artist% - %title%")).toString();
    s.replace(QStringLiteral("%artist%"), e.artist);
    s.replace(QStringLiteral("%title%"), e.title.isEmpty() ? QFileInfo(e.path).completeBaseName() : e.title);
    s.replace(QStringLiteral("%album%"), e.album);
    s = s.trimmed();
    if (s.startsWith(QStringLiteral("- ")))
        s = s.mid(2);
    if (s.endsWith(QStringLiteral(" -")))
        s.chop(2);
    return s;
}

void Station::slowTick()
{
    if (!m_library)
        return;
    // Auto DJ: completa a fila do player automático.
    if (m_autoDj->enabled()) {
        const int p = m_autoPlayer;
        const int added = m_autoDj->fill(player(p), queueEndMs(p), plannedMarks(p), m_crossfadeMs);
        for (const QString &l : m_autoDj->takeLog())
            Q_EMIT message(QStringLiteral("info"), tr("Auto DJ: %1").arg(l));
        if (!player(p).isPlaying() && player(p).pendingTracks() > 0)
            player(p).play();
        (void)added;
    }
    // Alerta de silêncio no ar com algum encoder ligado (seção 5.3.1).
    m_silenceAlertSecs = m_settings->value(QStringLiteral("stream/silence_alert_seconds"), 10).toInt();
    const EngineSnapshot &s = m_engine.snapshot();
    const bool encoderOn = streaming() || recording();
    const bool silent = encoderOn && s.sampleRate > 0 && s.streamSilentFrames > int64_t(m_silenceAlertSecs) * s.sampleRate;
    if (silent != m_silenceAlertOn) {
        m_silenceAlertOn = silent;
        Q_EMIT silenceAlert(silent);
    }
    // Posição atual para a recuperação (a cada ~5 s).
    static int counter = 0;
    if (++counter % 10 == 0) {
        saveStateNow();
        m_library->setSetting(QStringLiteral("app.last_alive"), QDateTime::currentMSecsSinceEpoch());
    }
}

std::vector<PlayMark> Station::plannedMarks(int p) const
{
    std::vector<PlayMark> out;
    const int64_t now = QDateTime::currentMSecsSinceEpoch();
    if (const QueueEntry *cur = m_playout->player(p).current())
        out.push_back(PlayMark{cur->trackId, cur->title, cur->artist, cur->album, now});
    const int64_t rem = remainingMs(p);
    const auto &q = m_playout->player(p).entries();
    const auto rows = predictSchedule(q, now + std::max<int64_t>(0, rem - m_crossfadeMs), m_crossfadeMs);
    for (size_t i = 0; i < q.size(); ++i)
        if (!q[i].isSeparator())
            out.push_back(PlayMark{q[i].trackId, q[i].title, q[i].artist, q[i].album, rows[i].startMs});
    return out;
}

int64_t Station::queueEndMs(int p) const
{
    const int64_t now = QDateTime::currentMSecsSinceEpoch();
    const int64_t rem = remainingMs(p);
    const int64_t start = now + std::max<int64_t>(0, rem - m_crossfadeMs);
    const int64_t end = predictedEnd(m_playout->player(p).entries(), start, m_crossfadeMs);
    return end >= 0 ? end : start;
}

// Seção 5.8: se o callback não roda por 2 s, reconecta e retoma os decks.
void Station::watchdog()
{
    if (!m_backend)
        return;
    const qint64 now = m_watchClock.elapsed();
    // Se quem parou fomos nós (janela sendo montada, computador que voltou da suspensão), a
    // contagem recomeça: o motor pode não ter tido a vez dele ainda.
    const bool late = now - m_lastWatchMs > 500;
    m_lastWatchMs = now;
    const uint64_t cycles = m_engine.cycles();
    if (cycles != m_lastCycles || late) {
        m_lastCycles = cycles;
        m_lastCycleChangeMs = now;
        return;
    }
    if (now - m_lastCycleChangeMs < 2000)
        return;
    m_lastCycleChangeMs = now;
    m_backend->stop();
    if (m_backend->start(&m_engine)) {
        ++m_watchdogRestarts;
        for (int s = 0; s < kNumSources; ++s)
            applyOutput(Source(s), m_outputs[size_t(s)]);
        Q_EMIT message(QStringLiteral("warning"), tr("Audio engine restarted by the watchdog"));
    } else {
        Q_EMIT message(QStringLiteral("error"), tr("Audio engine down: %1").arg(m_backend->errorString()));
    }
}

// ---------------------------------------------------------------------------
// Saídas e placas

QString Station::outputLabel(const QString &output)
{
    switch (modeOf(output)) {
    case OutputMode::Main: return tr("Main card");
    case OutputMode::MainStream: return tr("Main card + Streaming");
    case OutputMode::Stream: return tr("Streaming only");
    case OutputMode::Monitor: return tr("Monitor: %1").arg(output.mid(8));
    case OutputMode::None: return tr("No output");
    }
    return output;
}

QList<AudioDevice> Station::devices() const { return m_backend ? m_backend->playbackDevices() : QList<AudioDevice>{}; }

QList<AudioDevice> Station::inputDevices() const
{
    return m_backend ? m_backend->captureDevices() : QList<AudioDevice>{};
}

QString Station::inputDevice(AudioInput which) const
{
    const QString &choice = m_inputChoice[size_t(which)];
    if (choice == QLatin1String(kInputManual))
        return {};
    const QList<AudioDevice> devs = inputDevices();
    if (choice.isEmpty())
        return devs.isEmpty() ? QString() : devs.first().id;
    for (const auto &d : devs)
        if (d.id == choice)
            return d.id;
    return {};
}

void Station::setInputChoice(AudioInput which, const QString &id)
{
    m_inputChoice[size_t(which)] = id;
    m_settings->setValue(which == AudioInput::Mic ? QStringLiteral("voicefx/input") : QStringLiteral("mixer/line_input"), id);
    m_inputMissing[size_t(which)] = false;
    if (id == QLatin1String(kInputManual)) {
        if (m_backend)
            m_backend->setInputDevice(which, QString()); // solta o que o programa tinha ligado
    } else {
        applyInput(which, false);
    }
    Q_EMIT devicesChanged();
}

// Liga a entrada escolhida. Se ela sumir, o canal fica mudo (nunca troca sozinho
// para outra entrada, que poderia pôr o som da sala no ar) e volta quando a
// entrada voltar.
void Station::applyInput(AudioInput which, bool announce)
{
    const QString &choice = m_inputChoice[size_t(which)];
    if (!m_backend || choice == QLatin1String(kInputManual))
        return;
    const QString dev = inputDevice(which);
    m_backend->setInputDevice(which, dev);
    const bool missing = !choice.isEmpty() && dev.isEmpty();
    bool &was = m_inputMissing[size_t(which)];
    const bool mic = which == AudioInput::Mic;
    if (announce && missing && !was)
        Q_EMIT message(QStringLiteral("warning"), inputMissingText(which));
    else if (announce && !missing && was)
        Q_EMIT message(QStringLiteral("info"), mic ? tr("Mic input \"%1\" is back").arg(choice) : tr("Line input \"%1\" is back").arg(choice));
    was = missing;
}

int Station::monitorSlot(const QString &deviceId)
{
    if (m_monitorSlots.contains(deviceId))
        return m_monitorSlots.value(deviceId);
    for (int slot = 0; slot < kMaxMonitors; ++slot) {
        bool used = false;
        for (int v : std::as_const(m_monitorSlots))
            used |= v == slot;
        if (!used) {
            m_monitorSlots.insert(deviceId, slot);
            if (m_backend)
                m_backend->assignMonitor(slot, deviceId);
            return slot;
        }
    }
    return -1;
}

bool Station::outputIsLive(Source s) const
{
    const EngineSnapshot &snap = m_engine.snapshot();
    switch (s) {
    case Source::Player1:
    case Source::Player2: {
        const int p = int(s);
        const DeckState st = snap.decks[p][snap.currentDeck[p]].state;
        return st == DeckState::Playing || st == DeckState::Fading || m_playout->player(p).isPlaying();
    }
    case Source::Mic: return m_micOpen;
    case Source::Sfx:
        for (const auto &v : snap.sfx)
            if (v.token)
                return true;
        return false;
    default: return false;
    }
}

bool Station::applyOutput(Source s, const QString &output)
{
    Command c;
    c.type = CommandType::SetOutput;
    c.source = uint8_t(s);
    OutputMode mode = modeOf(output);
    int slot = -1;
    m_deviceMissing[size_t(s)] = false;
    if (mode == OutputMode::Monitor) {
        const QString dev = output.mid(8);
        bool present = false;
        for (const auto &d : devices())
            present |= d.id == dev;
        if (!present) {
            // Placa ausente: sem saída (mudo), nunca cai para o ar (5.3.1).
            mode = OutputMode::None;
            m_deviceMissing[size_t(s)] = true;
        } else {
            slot = monitorSlot(dev);
            if (slot < 0)
                mode = OutputMode::None;
        }
    }
    c.mode = uint8_t(mode);
    c.monitor = int8_t(slot);
    return m_engine.post(c);
}

Station::OutputResult Station::setSourceOutput(Source s, const QString &output, bool confirmed)
{
    const OutputMode mode = modeOf(output);
    if (mode == OutputMode::None && output != QLatin1String("none"))
        return OutputResult::Invalid;
    if (s == Source::Preview && outputHasStream(mode))
        return OutputResult::Invalid; // o preview nunca vai ao ar
    const QString old = m_outputs[size_t(s)];
    const bool confirmSetting = m_settings->value(QStringLiteral("audio/confirm_on_air"), true).toBool();
    if (!confirmed && confirmSetting && !hasStream(old) && hasStream(output) && outputIsLive(s))
        return OutputResult::NeedsConfirmation;
    m_outputs[size_t(s)] = output;
    applyOutput(s, output);
    if (s == Source::Player1 || s == Source::Player2) {
        m_cfg[size_t(s)].output = output;
        saveConfig(int(s));
        if (int(s) == m_autoPlayer && m_autoDj && m_autoDj->enabled() && !hasStream(output))
            Q_EMIT autoDjOutputWarning(int(s));
    } else if (s == Source::Mic) {
        m_settings->setValue(QStringLiteral("voicefx/output"), output);
    } else if (s == Source::Sfx) {
        m_settings->setValue(QStringLiteral("sfx/output"), output);
    }
    Q_EMIT outputsChanged();
    return OutputResult::Applied;
}

Station::OutputResult Station::setPlayerOutput(int p, const QString &output, bool confirmed)
{
    return setSourceOutput(playerSource(p), output, confirmed);
}

void Station::refreshDevices()
{
    // Placas que sumiram ou voltaram: a principal e as "Monitor" ficam mudas ou voltam.
    checkMainDevice(true);
    const QList<AudioDevice> devs = devices();
    auto present = [&](const QString &id) {
        for (const auto &d : devs)
            if (d.id == id)
                return true;
        return false;
    };
    for (auto it = m_monitorSlots.begin(); it != m_monitorSlots.end();) {
        if (!present(it.key()))
            it = m_monitorSlots.erase(it);
        else
            ++it;
    }
    for (int s = 0; s < kNumSources; ++s) {
        const QString &out = m_outputs[size_t(s)];
        if (modeOf(out) != OutputMode::Monitor)
            continue;
        const bool was = m_deviceMissing[size_t(s)];
        applyOutput(Source(s), out);
        if (!was && m_deviceMissing[size_t(s)])
            Q_EMIT message(QStringLiteral("warning"),
                           tr("Monitor card \"%1\" disconnected: source muted (it will NOT go on air)").arg(out.mid(8)));
        else if (was && !m_deviceMissing[size_t(s)])
            Q_EMIT message(QStringLiteral("info"), tr("Monitor card \"%1\" is back").arg(out.mid(8)));
    }
    setMonitorDevice(m_monitorDevice);
    if (m_backend)
        m_backend->restoreDevices();
    for (int i = 0; i < kNumInputs; ++i)
        applyInput(AudioInput(i), true);
    Q_EMIT devicesChanged();
    Q_EMIT outputsChanged();
}

void Station::setMainDevice(const QString &id)
{
    m_mainDevice = id;
    m_settings->setValue(QStringLiteral("audio/main_device"), id);
    if (m_backend)
        m_backend->setMainDevice(id);
    checkMainDevice(false);
}

// Sem a placa escolhida, a saída principal fica muda e avisa (nunca passa sozinha para
// outra placa); quando ela volta, é religada pelo restoreDevices().
void Station::checkMainDevice(bool announce)
{
    bool missing = m_backend && !m_mainDevice.isEmpty();
    for (const auto &d : devices())
        missing &= d.id != m_mainDevice;
    if (announce && missing && !m_mainMissing)
        Q_EMIT message(QStringLiteral("warning"), mainMissingText());
    else if (announce && !missing && m_mainMissing)
        Q_EMIT message(QStringLiteral("info"), tr("Main card \"%1\" is back").arg(m_mainDevice));
    m_mainMissing = missing;
}

QString Station::mainMissingText() const
{
    return tr("Main card \"%1\" disconnected: there is no sound on it (the streaming goes on)").arg(m_mainDevice);
}

QString Station::inputMissingText(AudioInput which) const
{
    const QString &choice = m_inputChoice[size_t(which)];
    return which == AudioInput::Mic ? tr("Mic input \"%1\" disconnected: the mic is silent").arg(choice)
                                    : tr("Line input \"%1\" disconnected: the line is silent").arg(choice);
}

void Station::announceMissingDevices()
{
    if (m_mainMissing)
        Q_EMIT message(QStringLiteral("warning"), mainMissingText());
    for (int i = 0; i < kNumInputs; ++i)
        if (m_inputMissing[size_t(i)])
            Q_EMIT message(QStringLiteral("warning"), inputMissingText(AudioInput(i)));
}

void Station::setMonitorDevice(const QString &id)
{
    m_monitorDevice = id.isEmpty() ? QStringLiteral("main") : id;
    m_settings->setValue(QStringLiteral("audio/monitor_device"), m_monitorDevice);
    Command c;
    c.type = CommandType::SetMonitorDevice;
    c.mode = uint8_t(OutputMode::Main);
    if (m_monitorDevice != QLatin1String("main")) {
        bool present = false;
        for (const auto &d : devices())
            present |= d.id == m_monitorDevice;
        const int slot = present ? monitorSlot(m_monitorDevice) : -1;
        if (slot >= 0) {
            c.mode = uint8_t(OutputMode::Monitor);
            c.monitor = int8_t(slot);
        }
    }
    m_engine.post(c);
}

// ---------------------------------------------------------------------------
// Players e mixer

void Station::setLoopMode(int p, LoopMode m)
{
    m_cfg[size_t(p)].loop = m;
    player(p).setLoopMode(m);
    saveConfig(p);
}

void Station::setEndAction(int p, QueueEndAction a, const QString &playlist)
{
    m_cfg[size_t(p)].endAction = a;
    m_cfg[size_t(p)].endPlaylist = playlist;
    player(p).setEndAction(a, playlist);
    saveConfig(p);
}

void Station::setStopOtherOnStart(int p, bool on, int fadeMs)
{
    m_cfg[size_t(p)].stopOtherOnStart = on;
    m_cfg[size_t(p)].stopOtherFadeMs = fadeMs;
    saveConfig(p);
}

void Station::setDuckDepth(Source s, std::optional<double> db)
{
    Command c;
    c.type = CommandType::SetDuckDepth;
    c.source = uint8_t(s);
    c.value = db ? float(std::pow(10.0, std::clamp(*db, -30.0, 0.0) / 20.0)) : -1.0f;
    m_engine.post(c);
    if (s == Source::Player1 || s == Source::Player2) {
        m_cfg[size_t(s)].duckDb = db;
        saveConfig(int(s));
    }
}

void Station::setFader(Source s, double gain)
{
    gain = std::clamp(gain, 0.0, 2.0); // até +6 dB
    m_faders[size_t(s)] = gain;
    Command c;
    c.type = CommandType::SetFader;
    c.source = uint8_t(s);
    c.value = float(gain);
    m_engine.post(c);
    if (s == Source::Player1 || s == Source::Player2) {
        m_cfg[size_t(s)].fader = gain;
        if (m_library)
            saveConfig(int(s));
    } else if (s == Source::Mic) {
        m_settings->setValue(QStringLiteral("voicefx/fader"), gain);
    } else if (s == Source::Sfx) {
        m_settings->setValue(QStringLiteral("sfx/fader"), gain);
    }
    Q_EMIT mixerChanged();
}

double Station::fader(Source s) const { return m_faders[size_t(s)]; }

void Station::setCue(int p, bool on)
{
    Command c;
    c.type = CommandType::SetCue;
    c.source = uint8_t(playerSource(p));
    c.flag = on;
    m_engine.post(c);
}

void Station::setCrossfader(float x, int rampMs)
{
    m_crossfader = std::clamp(x, -1.0f, 1.0f);
    Command c;
    c.type = CommandType::SetCrossfader;
    c.value = m_crossfader;
    c.a = int64_t(rampMs) * m_engine.sampleRate() / 1000;
    m_engine.post(c);
    Q_EMIT mixerChanged();
}

void Station::setCrossfaderCurve(CrossfaderCurve curve)
{
    m_xfCurve = curve;
    m_settings->setValue(QStringLiteral("mixer/crossfader_curve"), int(curve));
    Command c;
    c.type = CommandType::SetCrossfaderCurve;
    c.curveA = uint8_t(curve);
    m_engine.post(c);
}

void Station::setCrossfaderOnMonitors(bool on)
{
    Command c;
    c.type = CommandType::SetCrossfaderOnMonitors;
    c.flag = on;
    m_engine.post(c);
}

void Station::setMaster(double gain)
{
    m_master = std::clamp(gain, 0.0, 2.0);
    Command c;
    c.type = CommandType::SetMaster;
    c.value = float(m_master);
    m_engine.post(c);
    Q_EMIT mixerChanged();
}

void Station::setCrossfade(int ms, FadeCurve out, FadeCurve in)
{
    m_crossfadeMs = std::clamp(ms, 0, 15000);
    m_settings->setValue(QStringLiteral("mixer/crossfade_ms"), m_crossfadeMs);
    Command c;
    c.type = CommandType::SetCrossfade;
    c.a = int64_t(m_crossfadeMs) * m_engine.sampleRate() / 1000;
    c.curveA = uint8_t(out);
    c.curveB = uint8_t(in);
    m_engine.post(c);
}

// ---------------------------------------------------------------------------
// DSP do ar

bool Station::mainCardIsTransmitter() const
{
    return m_settings->value(QStringLiteral("audio/main_card_use"), QStringLiteral("studio")).toString()
           == QLatin1String("transmitter");
}

void Station::setDspParams(const DspParams &p)
{
    m_dsp = p;
    m_engine.setDsp(p, mainCardIsTransmitter());
    m_settings->setValue(QStringLiteral("dsp/params"), QJsonDocument(p.toJson()).toJson(QJsonDocument::Compact));
    Q_EMIT dspChanged();
}

QString Station::dspPresetLabel(const QString &name)
{
    if (name == QLatin1String("neutral"))
        return tr("Neutral");
    if (name == QLatin1String("light"))
        return tr("Light music");
    if (name == QLatin1String("loud"))
        return tr("Loud pop");
    return name;
}

QStringList Station::dspPresetNames() const
{
    QStringList out{QStringLiteral("neutral"), QStringLiteral("light"), QStringLiteral("loud")};
    for (const QFileInfo &f : QDir(dspPresetsDir()).entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name))
        out << f.completeBaseName();
    return out;
}

bool Station::loadDspPreset(const QString &name)
{
    if (name == QLatin1String("neutral") || name == QLatin1String("light") || name == QLatin1String("loud")) {
        setDspParams(DspParams::preset(name));
        return true;
    }
    QFile f(dspPresetsDir() + QLatin1Char('/') + name + QStringLiteral(".json"));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    setDspParams(DspParams::fromJson(QJsonDocument::fromJson(f.readAll()).object()));
    return true;
}

bool Station::saveDspPreset(const QString &name, QString *error)
{
    QDir().mkpath(dspPresetsDir());
    QFile f(dspPresetsDir() + QLatin1Char('/') + playlist::fileNameFor(name) + QStringLiteral(".json"));
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(m_dsp.toJson()).toJson());
    return true;
}

bool Station::deleteDspPreset(const QString &name)
{
    return QFile::remove(dspPresetsDir() + QLatin1Char('/') + name + QStringLiteral(".json"));
}

void Station::setMicOpen(bool open)
{
    m_micOpen = open;
    Command c;
    c.type = CommandType::SetMicOpen;
    c.flag = open;
    m_engine.post(c);
    Q_EMIT mixerChanged();
}

void Station::setMicGainDb(double db)
{
    m_micGainDb = std::clamp(db, -12.0, 24.0);
    m_settings->setValue(QStringLiteral("voicefx/gain_db"), m_micGainDb);
    Command c;
    c.type = CommandType::SetMicGain;
    c.value = float(std::pow(10.0, m_micGainDb / 20.0));
    m_engine.post(c);
    Q_EMIT mixerChanged();
}

void Station::setMicGate(bool on)
{
    m_micGate = on;
    m_settings->setValue(QStringLiteral("voicefx/gate"), on);
    Command c;
    c.type = CommandType::SetMicGate;
    c.flag = on;
    m_engine.post(c);
}

void Station::setDuckEnabled(bool on)
{
    m_duckEnabled = on;
    m_settings->setValue(QStringLiteral("voicefx/duck_enabled"), on);
    Command c;
    c.type = CommandType::SetDuckEnabled;
    c.flag = on;
    m_engine.post(c);
    Q_EMIT mixerChanged();
}

// ---------------------------------------------------------------------------
// Filas, drops e playlists

QString Station::playlistsDir() const
{
    return m_settings->value(QStringLiteral("playlists/dir"), m_paths.dataDir + QStringLiteral("/playlists")).toString();
}

std::vector<QueueEntry> Station::resolveDrop(const QStringList &paths, DropImportMode mode, DropResult &res)
{
    const Relocator relocate = [this](const QueueEntry &e) -> std::optional<QString> {
        // Sumido: a biblioteca conhece o arquivo por outro caminho?
        const auto found = m_library->search(e.title.isEmpty() ? QFileInfo(e.path).completeBaseName() : e.title, -1, 50);
        for (const auto &t : found)
            if (!t.missing && QFileInfo(t.path).fileName() == QFileInfo(e.path).fileName() && QFileInfo::exists(t.path))
                return t.path;
        return std::nullopt;
    };
    DropExpansion x = expandDrop(paths, relocate);
    res.rejected = x.rejected;
    res.warnings = x.warnings;
    res.missing = x.missing;
    res.relocated = x.relocated;
    QStringList toImport, toAnalyze;
    int quickTagged = 0;
    int64_t avulsas = -1;
    if (auto c = m_library->categoryByName(QStringLiteral("Avulsas")))
        avulsas = c->id;
    for (auto &e : x.entries) {
        if (e.isSeparator() || e.missing)
            continue;
        if (auto t = m_library->trackByPath(e.path)) {
            // Já está na biblioteca: entra com os pontos e a normalização.
            QueueEntry fromLib = entryFromTrack(*t, m_library->isNoFade(t->id));
            fromLib.addedBy = e.addedBy;
            // Pontos que vieram de um .brpl valem mais que os da biblioteca.
            if (e.cueInMs || e.fadeOutMs >= 0 || e.cueOutMs >= 0 || e.introMs) {
                fromLib.cueInMs = e.cueInMs;
                fromLib.introMs = e.introMs;
                fromLib.fadeOutMs = e.fadeOutMs;
                fromLib.cueOutMs = e.cueOutMs;
            }
            e = fromLib;
            if (!t->analyzed)
                toAnalyze << e.path;
        } else {
            // As primeiras já entram com título e artista (podem tocar logo); o resto
            // ganha as tags com a análise em segundo plano.
            if (quickTagged < 30 && e.artist.isEmpty()) {
                ++quickTagged;
                const TrackInfo t = m_media.quickTags(e.path);
                if (t.ok) {
                    if (!t.title.isEmpty())
                        e.title = t.title;
                    e.artist = t.artist;
                    e.album = t.album;
                    if (e.durationMs < 0)
                        e.durationMs = t.durationMs;
                }
            }
            if (mode == DropImportMode::Import)
                toImport << e.path;
            else
                toAnalyze << e.path;
        }
    }
    if (!toImport.isEmpty())
        m_importer->importFiles(toImport, avulsas);
    if (!toAnalyze.isEmpty())
        m_importer->analyzeOnly(toAnalyze, true);
    return std::move(x.entries);
}

Station::DropResult Station::dropOnQueue(int p, const QStringList &paths, int row, DropImportMode mode)
{
    DropResult res;
    std::vector<QueueEntry> entries = resolveDrop(paths, mode, res);
    res.added = int(entries.size());
    player(p).insertMany(row, std::move(entries));
    if (res.missing > 0)
        Q_EMIT message(QStringLiteral("warning"), tr("%n item(s) not found; they will be skipped", "", res.missing));
    if (!res.rejected.isEmpty())
        Q_EMIT message(QStringLiteral("warning"), tr("Unsupported files ignored: %1").arg(res.rejected.join(QStringLiteral(", "))));
    for (const QString &w : std::as_const(res.warnings))
        Q_EMIT message(QStringLiteral("warning"), w);
    for (const QString &r : std::as_const(res.relocated))
        Q_EMIT message(QStringLiteral("info"), tr("File found at a new location: %1").arg(r));
    return res;
}

Station::DropResult Station::dropOnPlayer(int p, const QStringList &paths, DropImportMode mode)
{
    // Player parado: o primeiro vai ao topo e fica pronto; os outros em seguida (seção 8).
    return dropOnQueue(p, paths, 0, mode);
}

int Station::enqueueTracks(int p, const std::vector<int64_t> &trackIds, int row)
{
    std::vector<QueueEntry> entries;
    for (int64_t id : trackIds)
        if (auto t = m_library->trackById(id)) {
            QueueEntry e = entryFromTrack(*t, m_library->isNoFade(id));
            e.addedBy = QStringLiteral("user");
            entries.push_back(e);
        }
    const int n = int(entries.size());
    player(p).insertMany(row, std::move(entries));
    return n;
}

bool Station::openPlaylist(int p, const QString &path, bool replace, QStringList *warnings)
{
    DropResult res;
    PlaylistLoad pl;
    if (!loadPlaylistEntries(path, pl)) {
        if (warnings)
            *warnings << pl.warnings;
        return false;
    }
    std::vector<QueueEntry> entries = resolveDrop({path}, DropImportMode::Transient, res);
    for (auto &e : entries)
        e.addedBy = QStringLiteral("user");
    if (replace) {
        player(p).clear();
        // As configurações do .brpl só valem ao substituir (seção 8).
        if (pl.settings) {
            setLoopMode(p, pl.settings->loop);
            setEndAction(p, pl.settings->endAction, pl.settings->endPlaylist);
            if (!pl.settings->output.isEmpty())
                setPlayerOutput(p, pl.settings->output, /*confirmed*/ !player(p).isPlaying());
        }
    }
    player(p).insertMany(-1, std::move(entries));
    if (warnings) {
        *warnings << pl.warnings;
        if (!pl.missing.isEmpty())
            *warnings << tr("%n file(s) not found: %1", "", int(pl.missing.size())).arg(pl.missing.join(QStringLiteral(", ")));
    }
    if (!pl.missing.isEmpty())
        Q_EMIT message(QStringLiteral("warning"), tr("%n file(s) not found in the playlist", "", int(pl.missing.size())));
    // Recentes (últimas 15).
    QStringList recent = m_settings->value(QStringLiteral("playlists/recent")).toStringList();
    recent.removeAll(path);
    recent.prepend(path);
    m_settings->setValue(QStringLiteral("playlists/recent"), recent.mid(0, 15));
    return true;
}

bool Station::savePlaylist(int p, const QString &path, const std::vector<uint64_t> &onlyIds, QString *error)
{
    std::vector<QueueEntry> entries;
    for (const auto &e : player(p).entries())
        if (onlyIds.empty() || std::find(onlyIds.begin(), onlyIds.end(), e.id) != onlyIds.end())
            entries.push_back(e);
    PlayerSettings st;
    st.loop = m_cfg[size_t(p)].loop;
    st.endAction = m_cfg[size_t(p)].endAction;
    st.endPlaylist = m_cfg[size_t(p)].endPlaylist;
    st.output = m_cfg[size_t(p)].output;
    return savePlaylistEntries(path, entries, st, error);
}

bool Station::transfer(int from, int to, const std::vector<uint64_t> &ids, int row, bool copy)
{
    if (from == to)
        return copy ? false : player(from).moveMany(ids, row);
    std::vector<QueueEntry> items;
    std::vector<uint64_t> movable;
    for (uint64_t id : ids)
        if (const QueueEntry *e = player(from).entry(id)) {
            if (!copy && player(from).isPinned(id))
                continue;
            QueueEntry c = *e;
            c.id = 0;
            items.push_back(c);
            movable.push_back(id);
        }
    if (items.empty())
        return false;
    player(to).insertMany(row, std::move(items));
    if (!copy)
        player(from).removeMany(movable);
    return true;
}

void Station::onAnalyzed(const QString &path, int64_t trackId, const TrackInfo &info)
{
    // A análise chegou: guarda a forma de onda e atualiza os itens das filas
    // que ainda não estão no deck.
    if (!info.waveform.empty())
        waveform::save(m_paths.cacheDir, path, info.waveform);
    std::optional<TrackRecord> rec;
    if (trackId >= 0) {
        rec = m_library->trackById(trackId);
        Q_EMIT libraryChanged();
    }
    for (int p = 0; p < kNumPlayers; ++p) {
        QueueManager &q = player(p);
        std::vector<uint64_t> ids;
        for (const auto &e : q.entries())
            if (!e.isSeparator() && e.path == path && !e.analyzed)
                ids.push_back(e.id);
        for (uint64_t id : ids)
            q.update(id, [&](QueueEntry &e) {
                const bool userCues = e.cueInMs || e.cueOutMs >= 0 || e.fadeOutMs >= 0;
                if (rec) {
                    QueueEntry fresh = entryFromTrack(*rec, m_library->isNoFade(rec->id));
                    fresh.id = e.id;
                    fresh.addedBy = e.addedBy;
                    fresh.locked = e.locked;
                    if (userCues) {
                        fresh.cueInMs = e.cueInMs;
                        fresh.introMs = e.introMs;
                        fresh.fadeOutMs = e.fadeOutMs;
                        fresh.cueOutMs = e.cueOutMs;
                    }
                    e = fresh;
                } else if (info.ok) {
                    if (!info.title.isEmpty())
                        e.title = info.title;
                    if (!info.artist.isEmpty())
                        e.artist = info.artist;
                    e.album = info.album;
                    e.durationMs = info.durationMs;
                    if (!userCues) {
                        e.cueInMs = info.cueInMs;
                        e.cueOutMs = info.cueOutMs;
                    }
                    e.gain = normalizationGain(info.loudnessLufs, info.peakDb);
                }
                e.analyzed = info.ok;
            });
    }
}

// ---------------------------------------------------------------------------
// Preview

void Station::preview(const QString &path, int64_t fromMs)
{
    stopPreview();
    auto dec = m_media.decoder(path);
    if (!dec)
        return;
    m_previewStream = std::make_unique<TrackStream>(std::move(dec), m_engine.sampleRate(), 5.0);
    m_previewStream->start(fromMs, -1);
    m_previewStream->waitPrebuffer(0.3, 1500);
    m_previewToken = QueueManager::newId();
    Command c;
    c.type = CommandType::LoadPreview;
    c.stream = m_previewStream.get();
    c.token = m_previewToken;
    m_engine.post(c);
}

void Station::beep()
{
    stopPreview();
    m_previewStream = std::make_unique<TrackStream>(std::make_unique<ToneDecoder>(880.0, 250, 0.3f), m_engine.sampleRate(), 1.0);
    m_previewStream->start();
    m_previewStream->waitPrebuffer(0.2, 500);
    m_previewToken = QueueManager::newId();
    Command c;
    c.type = CommandType::LoadPreview;
    c.stream = m_previewStream.get();
    c.token = m_previewToken;
    m_engine.post(c);
}

void Station::stopPreview()
{
    if (!m_previewStream)
        return;
    Command c;
    c.type = CommandType::StopPreview;
    m_engine.post(c);
    // O stream é liberado no PreviewEnded; se o motor não estiver rodando, já.
    if (!m_engine.running())
        m_previewStream.reset();
}

// ---------------------------------------------------------------------------
// Auto DJ

void Station::setAutoDjEnabled(bool on)
{
    m_autoDj->setEnabled(on);
    if (on && !hasStream(m_outputs[size_t(m_autoPlayer)]))
        Q_EMIT autoDjOutputWarning(m_autoPlayer); // o Auto DJ só funciona com streaming
    if (on)
        slowTick();
    Q_EMIT autoDjChanged(on);
}

void Station::setAutoDjPlayer(int p)
{
    m_autoPlayer = std::clamp(p, 0, kNumPlayers - 1);
    m_settings->setValue(QStringLiteral("autodj/player"), m_autoPlayer);
}

// ---------------------------------------------------------------------------
// Transmissão e gravação

QString Station::formatLabel(const QString &format)
{
    if (format == QLatin1String("aac"))
        return QStringLiteral("AAC-LC");
    if (format == QLatin1String("heaac"))
        return QStringLiteral("HE-AAC v1");
    if (format == QLatin1String("heaacv2"))
        return QStringLiteral("HE-AAC v2");
    return QStringLiteral("MP3");
}

namespace {
std::unique_ptr<StreamOutput> makeOutput(AudioEngine &engine, MediaProvider &media, const QString &format,
                                         const ServerConfig &cfg, int bitrate, int standbySecs)
{
    auto out = std::make_unique<StreamOutput>(engine, media.encoder(format), media.sink(cfg, format, engine.sampleRate(), 2),
                                              bitrate);
    out->setStandbyTolerance(standbySecs < 0 ? std::chrono::milliseconds(-1)
                                             : std::chrono::milliseconds(int64_t(standbySecs) * 1000));
    return out;
}
} // namespace

bool Station::startEncoder(int64_t id, QString *error)
{
    if (encoderRunning(id))
        return true;
    for (const EncoderConfig &e : m_library->encoders()) {
        if (e.id != id)
            continue;
        if (!m_media.encoderFormats().contains(e.format)) {
            if (error)
                *error = e.format.startsWith(QLatin1String("heaac")) ? tr("install the fdkaac package")
                                                                      : tr("format not available: %1").arg(e.format);
            return false;
        }
        ServerConfig cfg = e.target;
        cfg.bitrateKbps = e.bitrateKbps;
        auto out = makeOutput(m_engine, m_media, e.format, cfg, e.bitrateKbps, m_standbySecs);
        if (!out->start()) {
            if (error)
                *error = out->stats().lastError;
            return false;
        }
        if (!m_lastMeta.isEmpty())
            out->setMetadata(m_lastMeta);
        m_encoders[id] = std::move(out);
        Q_EMIT message(QStringLiteral("info"), tr("Encoder \"%1\" (%2 %3 kbps) → %4")
                                                   .arg(e.name, formatLabel(e.format))
                                                   .arg(e.bitrateKbps)
                                                   .arg(cfg.toDisplayUrl()));
        Q_EMIT encodersChanged();
        return true;
    }
    if (error)
        *error = tr("encoder not found");
    return false;
}

void Station::stopEncoder(int64_t id)
{
    auto it = m_encoders.find(id);
    if (it == m_encoders.end())
        return;
    it->second->stop();
    m_encoders.erase(it);
    Q_EMIT encodersChanged();
}

int Station::startAllEncoders(QStringList *errors)
{
    int n = 0;
    for (const EncoderConfig &e : m_library->encoders()) {
        if (!e.enabled)
            continue;
        QString err;
        if (startEncoder(e.id, &err))
            ++n;
        else if (errors)
            *errors << QStringLiteral("%1: %2").arg(e.name, err);
    }
    return n;
}

void Station::stopAllEncoders()
{
    for (auto &[id, out] : m_encoders)
        out->stop();
    const bool had = !m_encoders.empty();
    m_encoders.clear();
    if (had)
        Q_EMIT encodersChanged();
}

int64_t Station::saveEncoder(EncoderConfig &e)
{
    const int64_t id = m_library->saveEncoder(e);
    Q_EMIT encodersChanged();
    return id;
}

bool Station::removeEncoder(int64_t id)
{
    stopEncoder(id);
    const bool ok = m_library->removeEncoder(id);
    Q_EMIT encodersChanged();
    return ok;
}

bool Station::encoderRunning(int64_t id) const
{
    auto it = m_encoders.find(id);
    return it != m_encoders.end() && it->second->isStarted();
}

StreamOutput::Stats Station::encoderStats(int64_t id) const
{
    auto it = m_encoders.find(id);
    return it != m_encoders.end() ? it->second->stats() : StreamOutput::Stats{};
}

bool Station::streaming() const
{
    for (const auto &[id, out] : m_encoders)
        if (out->isStarted())
            return true;
    return false;
}

int64_t Station::startAdhocEncoder(const QString &format, const ServerConfig &cfg, QString *error)
{
    if (!m_media.encoderFormats().contains(format)) {
        if (error)
            *error = format.startsWith(QLatin1String("heaac")) ? tr("install the fdkaac package")
                                                                : tr("format not available: %1").arg(format);
        return 0;
    }
    int64_t id = -1;
    while (m_encoders.count(id))
        --id;
    auto out = makeOutput(m_engine, m_media, format, cfg, cfg.bitrateKbps, m_standbySecs);
    if (!out->start()) {
        if (error)
            *error = out->stats().lastError;
        return 0;
    }
    if (!m_lastMeta.isEmpty())
        out->setMetadata(m_lastMeta);
    m_encoders[id] = std::move(out);
    m_adhocTargets[id] = cfg;
    Q_EMIT message(QStringLiteral("info"), tr("Encoder %1 %2 kbps → %3").arg(formatLabel(format)).arg(cfg.bitrateKbps).arg(cfg.toDisplayUrl()));
    Q_EMIT encodersChanged();
    return id;
}

std::vector<int64_t> Station::runningEncoderIds() const
{
    std::vector<int64_t> ids;
    for (const auto &[id, out] : m_encoders)
        if (out->isStarted())
            ids.push_back(id);
    return ids;
}

StreamOutput::Stats Station::streamStats() const
{
    for (const auto &[id, out] : m_encoders)
        if (out->isStarted())
            return out->stats();
    return StreamOutput::Stats{};
}

bool Station::startRecording(const QString &dir, bool splitHourly, QString *error)
{
    stopRecording();
    const QString pattern = m_settings->value(QStringLiteral("recording/pattern"),
                                              QStringLiteral("'brstream-'yyyy-MM-dd_HH-mm-ss")).toString();
    std::unique_ptr<Encoder> enc = m_media.encoder(QStringLiteral("mp3"));
    const bool pcm = enc->formatName() == QLatin1String("PCM");
    auto sink = std::make_unique<FileSink>(dir, pattern, pcm ? QStringLiteral("wav") : QStringLiteral("mp3"),
                                           m_engine.sampleRate(), splitHourly);
    m_recorderSink = sink.get();
    const int kbps = m_settings->value(QStringLiteral("recording/bitrate"), 192).toInt();
    m_recorder = std::make_unique<StreamOutput>(m_engine, std::move(enc), std::move(sink), kbps);
    m_recorder->setStandbyTolerance(std::chrono::milliseconds(-1)); // grava tudo, até o silêncio
    m_recorder->setBackoff({1});
    if (!m_recorder->start()) {
        if (error)
            *error = m_recorder->stats().lastError;
        m_recorder.reset();
        m_recorderSink = nullptr;
        return false;
    }
    return true;
}

void Station::stopRecording()
{
    if (m_recorder) {
        m_recorder->stop();
        m_recorder.reset();
        m_recorderSink = nullptr;
    }
}

QString Station::recordingFile() const { return m_recorderSink ? m_recorderSink->currentFile() : QString(); }

void Station::pollListeners()
{
    // Um pedido por servidor de encoder ligado.
    std::vector<std::pair<int64_t, ServerConfig>> targets;
    for (const EncoderConfig &e : m_library->encoders())
        if (encoderRunning(e.id))
            targets.emplace_back(e.id, e.target);
    for (const auto &[id, cfg] : m_adhocTargets)
        if (encoderRunning(id))
            targets.emplace_back(id, cfg);
    for (auto it = m_listenerStats.begin(); it != m_listenerStats.end();)
        it = encoderRunning(it->first) ? std::next(it) : m_listenerStats.erase(it);
    for (const auto &[id, cfg] : targets) {
        if (cfg.host.isEmpty())
            continue;
        QPointer<Station> self(this);
        m_stats->poll(cfg, [self, id = id](const ListenerStats &st) {
            if (!self)
                return;
            self->m_listenerStats[id] = st;
            int cur = 0, peak = 0;
            for (const auto &[k, v] : self->m_listenerStats)
                if (v.ok) {
                    cur += v.current;
                    peak += v.peak;
                }
            self->m_listeners = cur;
            self->m_listenerPeak = std::max(self->m_listenerPeak, std::max(peak, cur));
            Q_EMIT self->listenersChanged(self->m_listeners, self->m_listenerPeak);
        });
    }
}

void Station::setClockOverride(int64_t clockwheelId, int minutes)
{
    if (clockwheelId < 0) {
        m_autoDj->setOverride(std::nullopt);
        Q_EMIT message(QStringLiteral("info"), tr("Clockwheel: back to the weekly grid"));
        Q_EMIT clockOverrideChanged();
        return;
    }
    std::optional<Clockwheel> cw = m_clocks->byId(clockwheelId);
    if (!cw)
        return;
    const int64_t until = minutes > 0 ? QDateTime::currentMSecsSinceEpoch() + int64_t(minutes) * 60000 : 0;
    m_autoDj->setOverride(cw, until);
    Q_EMIT message(QStringLiteral("info"),
                   minutes > 0 ? tr("Clockwheel \"%1\" for %n minute(s)", nullptr, minutes).arg(cw->name)
                               : tr("Clockwheel \"%1\" until changed").arg(cw->name));
    Q_EMIT clockOverrideChanged();
}

std::optional<Clockwheel> Station::activeClockwheel() const
{
    return m_autoDj->clockFor(QDateTime::currentMSecsSinceEpoch());
}

bool Station::queueFromCategory(int p, int64_t categoryId, SelectionMethod method, bool enforceRules, bool top,
                                const QString &addedBy)
{
    std::optional<QueueEntry> e =
        m_autoDj->categoryEntry(categoryId, QDateTime::currentMSecsSinceEpoch(), plannedMarks(p), method, enforceRules);
    for (const QString &l : m_autoDj->takeLog())
        Q_EMIT message(QStringLiteral("warning"), l);
    if (!e)
        return false;
    e->addedBy = addedBy;
    if (top)
        player(p).insert(0, std::move(*e));
    else
        player(p).append(std::move(*e));
    return true;
}

Station::AirStatus Station::airStatus() const
{
    const EngineSnapshot &snap = m_engine.snapshot();
    const double silentSec = snap.sampleRate ? double(snap.streamSilentFrames) / snap.sampleRate : 0.0;
    const bool mainPlaying = snap.buses[kBusMain].peak[0] > 0.001f || snap.buses[kBusMain].peak[1] > 0.001f;
    int connected = 0, connecting = 0, standby = 0, failing = 0, running = 0;
    for (const auto &[id, out] : m_encoders) {
        if (!out->isStarted())
            continue;
        ++running;
        const auto st = out->stats();
        switch (st.state) {
        case StreamOutput::State::Connected: ++connected; break;
        case StreamOutput::State::Standby: ++standby; break;
        case StreamOutput::State::Connecting: ++connecting; break;
        case StreamOutput::State::Retrying:
            if (st.retryingForMs > 60000)
                ++failing;
            else
                ++connecting;
            break;
        case StreamOutput::State::Stopped: break;
        }
    }
    // Prioridade da tabela da seção 13.1.1.
    if (running > 0 && failing == running)
        return AirStatus::Error;
    if (connected > 0 && silentSec > m_silenceAlertSecs)
        return AirStatus::SilenceOnAir;
    if (connecting > 0 && connected == 0)
        return AirStatus::Connecting;
    if (connected > 0)
        return AirStatus::OnAir;
    if (running > 0 && standby > 0)
        return AirStatus::Standby;
    if (mainPlaying)
        return AirStatus::StudioOnly;
    return AirStatus::Off;
}

// ---------------------------------------------------------------------------
// Recuperação e salvamento

void Station::scheduleQueueSave()
{
    if (m_opened)
        m_saveTimer.start();
}

void Station::saveStateNow()
{
    if (!m_library)
        return;
    const EngineSnapshot &snap = m_engine.snapshot();
    for (int p = 0; p < kNumPlayers; ++p) {
        m_library->saveQueue(p, player(p).entries());
        PlayerStateRecord st;
        if (auto old = m_library->playerState(p))
            st = *old;
        st.player = p;
        const PlayerConfig &c = m_cfg[size_t(p)];
        st.output = c.output;
        st.loopMode = int(c.loop);
        st.onQueueEnd = int(c.endAction);
        st.endPlaylist = c.endPlaylist;
        st.stopOtherOnStart = c.stopOtherOnStart;
        st.stopOtherFadeMs = c.stopOtherFadeMs;
        st.duckDb = c.duckDb;
        st.fader = c.fader;
        const QueueEntry *cur = player(p).current();
        const DeckSnapshot &d = snap.decks[p][snap.currentDeck[p]];
        if (cur && player(p).isPlaying() && snap.sampleRate > 0) {
            st.currentJson = QString::fromUtf8(QJsonDocument(entryToJson(*cur)).toJson(QJsonDocument::Compact));
            st.currentPosMs = d.positionFrames * 1000 / snap.sampleRate;
        } else {
            st.currentJson.clear();
            st.currentPosMs = 0;
        }
        m_library->savePlayerState(st);
    }
}

void Station::resolveRecovery(bool resume)
{
    std::vector<Recovery> rec;
    rec.swap(m_recovery);
    if (!resume)
        return;
    for (const auto &r : rec) {
        // Retoma de onde parou: a faixa entra no topo começando na posição salva.
        QueueEntry e = r.entry;
        e.id = 0;
        e.cueInMs += r.positionMs;
        if (e.introMs && e.introMs < e.cueInMs)
            e.introMs = 0;
        e.addedBy = QStringLiteral("user");
        player(r.player).insertMany(0, {e});
        player(r.player).play();
    }
}

} // namespace brs
