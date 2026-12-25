// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/Headless.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSocketNotifier>
#include <QTextStream>
#include <QTimer>

#include <csignal>
#include <unistd.h>

#include "app/Logger.h"
#include "app/Station.h"

namespace brs {

namespace {

int g_sigPipe[2] = {-1, -1};

void onSignal(int)
{
    const char c = 1;
    [[maybe_unused]] auto r = ::write(g_sigPipe[1], &c, 1);
}

double rssMb()
{
    QFile f(QStringLiteral("/proc/self/statm"));
    if (!f.open(QIODevice::ReadOnly))
        return 0.0;
    const QList<QByteArray> parts = f.readAll().split(' ');
    return parts.size() > 1 ? double(parts[1].toLongLong() * sysconf(_SC_PAGESIZE)) / 1048576.0 : 0.0;
}

const char *stateName(StreamOutput::State s)
{
    switch (s) {
    case StreamOutput::State::Stopped: return "stopped";
    case StreamOutput::State::Connecting: return "connecting";
    case StreamOutput::State::Connected: return "connected";
    case StreamOutput::State::Retrying: return "retrying";
    case StreamOutput::State::Standby: return "standby";
    }
    return "?";
}

} // namespace

int runHeadless(MediaProvider &media, const StationPaths &paths, const HeadlessOptions &opt)
{
    QTextStream out(stdout);
    QTextStream err(stderr);
    Logger logger(Logger::standardDir());
    Station station(media, paths);
    QObject::connect(&station, &Station::message, [&](const QString &level, const QString &text) {
        out << QDateTime::currentDateTime().toString(Qt::ISODate) << ' ' << level << ": " << text << Qt::endl;
        logger.log(level, text);
    });

    QString error;
    if (!station.open(&error)) {
        err << "BrStream: " << error << Qt::endl;
        return 2;
    }
    // Sem interface: a recuperação retoma sozinha.
    station.resolveRecovery(true);
    station.setAutoConnect(opt.connectCards);
    if (!station.startAudio(opt.audio, &error)) {
        err << "BrStream: " << error << Qt::endl;
        return 2;
    }
    station.setCrossfade(opt.crossfadeMs);
    station.setStandbyTolerance(opt.standbySec);
    // O player 1 vai ao ar.
    station.setPlayerOutput(0, QStringLiteral("main_stream"), true);

    auto refill = [&] {
        QueueManager &q = station.player(0);
        if (q.pendingTracks() >= 3)
            return;
        if (!opt.loop && station.tracksPlayed() > 0)
            return;
        station.dropOnQueue(0, opt.sources, -1, DropImportMode::Transient);
    };
    refill();
    if (station.player(0).pendingTracks() == 0) {
        err << "BrStream: nenhuma faixa nas fontes / no tracks found" << Qt::endl;
        return 3;
    }

    if (!opt.streamUrl.isEmpty()) {
        ServerConfig cfg = ServerConfig::fromUrl(opt.streamUrl, &error);
        if (!error.isEmpty()) {
            err << "BrStream: " << error << Qt::endl;
            return 4;
        }
        cfg.bitrateKbps = opt.bitrateKbps;
        if (!station.startStream(cfg, &error)) {
            err << "BrStream: " << error << Qt::endl;
            return 5;
        }
    }
    for (const QString &spec : opt.encoders) {
        // formato:kbps:url — a URL tem dois-pontos próprios, então só as duas primeiras partes.
        const int c1 = int(spec.indexOf(QLatin1Char(':')));
        const int c2 = c1 < 0 ? -1 : int(spec.indexOf(QLatin1Char(':'), c1 + 1));
        if (c2 < 0) {
            err << "BrStream: --encoder formato:kbps:url" << Qt::endl;
            return 4;
        }
        ServerConfig cfg = ServerConfig::fromUrl(spec.mid(c2 + 1), &error);
        if (!error.isEmpty()) {
            err << "BrStream: " << error << Qt::endl;
            return 4;
        }
        cfg.bitrateKbps = spec.mid(c1 + 1, c2 - c1 - 1).toInt();
        if (station.startAdhocEncoder(spec.left(c1), cfg, &error) == 0) {
            err << "BrStream: " << error << Qt::endl;
            return 5;
        }
    }
    station.player(0).play();

    // Métricas para o soak.sh.
    QElapsedTimer uptime;
    uptime.start();
    double maxSilentSec = 0.0;
    // O começo (até o primeiro áudio no stream) não conta como silêncio no ar:
    // é medido à parte, em startup_silence_s.
    bool seenAudio = false;
    double startupSilentSec = 0.0;
    auto sampleSilence = [&] {
        const EngineSnapshot &s = station.snapshot();
        if (!s.sampleRate)
            return;
        const double silent = double(s.streamSilentFrames) / s.sampleRate;
        if (!seenAudio) {
            startupSilentSec = std::max(startupSilentSec, silent);
            seenAudio = station.tracksPlayed() > 0 && s.streamSilentFrames == 0;
            return;
        }
        maxSilentSec = std::max(maxSilentSec, silent);
    };
    double rssStart = 0.0, rssMax = 0.0;
    auto writeReport = [&] {
        const EngineSnapshot &s = station.snapshot();
        const double silent = s.sampleRate ? double(s.streamSilentFrames) / s.sampleRate : 0.0;
        sampleSilence();
        const double rss = rssMb();
        if (rssStart == 0.0 && uptime.elapsed() > 60000)
            rssStart = rss;
        rssMax = std::max(rssMax, rss);
        auto statsJson = [](const StreamOutput::Stats &st) {
            return QJsonObject{{"state", stateName(st.state)},
                               {"target", st.target},
                               {"connects", st.connects},
                               {"failures", st.failures},
                               {"encoder_restarts", st.encoderRestarts},
                               {"bytes", double(st.bytesSent)},
                               {"kbps", st.kbps},
                               {"silence_filled_frames", double(st.silenceFilledFrames)},
                               {"dropped_frames", double(st.droppedFrames)},
                               {"last_error", st.lastError},
                               {"metadata", st.metadata}};
        };
        const QJsonObject stream = statsJson(station.streamStats());
        QJsonArray encoders;
        for (int64_t id : station.runningEncoderIds())
            encoders.append(statsJson(station.encoderStats(id)));
        QJsonObject o{{"uptime_s", uptime.elapsed() / 1000.0},
                      {"tracks_played", station.tracksPlayed()},
                      {"underruns", double(s.underruns)},
                      {"xruns", double(station.xruns())},
                      {"tap_overflows", double(s.tapOverflows)},
                      {"cpu_load", s.cpuLoad},
                      {"watchdog_restarts", station.watchdogRestarts()},
                      {"stream_silent_s", silent},
                      {"max_stream_silent_s", maxSilentSec},
                      {"startup_silence_s", startupSilentSec},
                      {"rss_mb", rss},
                      {"rss_start_mb", rssStart},
                      {"rss_max_mb", rssMax},
                      {"stream", stream},
                      {"encoders", encoders}};
        if (!opt.reportPath.isEmpty()) {
            QSaveFile f(opt.reportPath);
            if (f.open(QIODevice::WriteOnly)) {
                f.write(QJsonDocument(o).toJson());
                f.commit();
            }
        }
    };

    QTimer housekeeping;
    housekeeping.setInterval(1000);
    int seconds = 0;
    QObject::connect(&housekeeping, &QTimer::timeout, [&] {
        refill();
        sampleSilence();
        if (++seconds % 10 == 0)
            writeReport();
        if (opt.durationSec > 0 && seconds >= opt.durationSec)
            QCoreApplication::quit();
    });
    housekeeping.start();

    // SIGINT/SIGTERM encerram de forma limpa.
    if (::pipe(g_sigPipe) == 0) {
        std::signal(SIGINT, onSignal);
        std::signal(SIGTERM, onSignal);
    }
    QSocketNotifier sigNotifier(g_sigPipe[0], QSocketNotifier::Read);
    QObject::connect(&sigNotifier, &QSocketNotifier::activated, [] { QCoreApplication::quit(); });

    const int rc = QCoreApplication::exec();
    writeReport();
    station.stopStream();
    station.stopAudio();
    return rc;
}

} // namespace brs
