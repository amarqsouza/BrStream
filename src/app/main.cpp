// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — automação de rádio para Linux.
#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFileInfo>
#include <QMessageBox>
#include <QSettings>
#include <QTextStream>

#include <csignal>
#include <functional>
#include <memory>

#include "app/Headless.h"
#include "app/Languages.h"
#include "app/Logger.h"
#include "app/MainWindow.h"
#include "app/SingleInstance.h"
#include "app/Station.h"
#ifdef BRS_WITH_MEDIA
#include "media/DefaultMedia.h"
#endif

using namespace brs;

#ifdef BRS_WITH_MEDIA
#include <QByteArray>
#include <QFileInfo>
#include <unistd.h>

// No PipeWire (alvo da seção 3), o JACK vem do pipewire-jack, cuja libjack fica
// fora do caminho padrão. Em vez de exigir "pw-jack brstream", o programa se
// reabre com esse caminho. BRSTREAM_JACK=native usa o JACK puro (jackd).
static void useJackFromPipeWire(char **argv)
{
    static const char *kDir = "/usr/lib/x86_64-linux-gnu/pipewire-0.3/jack";
    const QByteArray mode = qgetenv("BRSTREAM_JACK");
    const QByteArray ld = qgetenv("LD_LIBRARY_PATH");
    if (mode == "native" || ld.contains(kDir) || !QFileInfo::exists(QString::fromLatin1(kDir) + QStringLiteral("/libjack.so.0")))
        return;
    const QByteArray next = ld.isEmpty() ? QByteArray(kDir) : QByteArray(kDir) + ':' + ld;
    qputenv("LD_LIBRARY_PATH", next);
    execv("/proc/self/exe", argv); // só volta se falhar: segue com a libjack padrão
}
#endif

int main(int argc, char **argv)
{
#ifdef BRS_WITH_MEDIA
    useJackFromPipeWire(argv);
#endif
    std::signal(SIGPIPE, SIG_IGN); // servidor que cai não pode derrubar o programa
    bool headless = false;
    bool listLanguages = false;
    for (int i = 1; i < argc; ++i) {
        // Estes não abrem janela (funcionam no chroot, sem sessão gráfica).
        if (qstrcmp(argv[i], "--headless") == 0 || qstrcmp(argv[i], "--version") == 0 || qstrcmp(argv[i], "-v") == 0
            || qstrcmp(argv[i], "--help") == 0 || qstrcmp(argv[i], "-h") == 0)
            headless = true;
        if (qstrcmp(argv[i], "--list-languages") == 0)
            headless = listLanguages = true;
    }

    std::unique_ptr<QCoreApplication> app;
    if (headless)
        app = std::make_unique<QCoreApplication>(argc, argv);
    else
        app = std::make_unique<QApplication>(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("brstream"));
    QCoreApplication::setApplicationName(QStringLiteral("brstream"));
    QCoreApplication::setApplicationVersion(QStringLiteral(BRSTREAM_VERSION));
    // No Wayland, o KDE liga a janela ao atalho (e ao ícone) por este nome.
    if (!headless)
        QGuiApplication::setDesktopFileName(QStringLiteral(BRSTREAM_APP_ID));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("BrStream — radio automation"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption headlessOpt(QStringLiteral("headless"), QStringLiteral("Run without the user interface."));
    QCommandLineOption langsOpt(QStringLiteral("list-languages"),
                                QStringLiteral("List the translations found (code, percent, name, file) and exit."));
    QCommandLineOption audioOpt(QStringLiteral("audio"), QStringLiteral("Audio backend: jack (default) or null."),
                                QStringLiteral("backend"), QStringLiteral("jack"));
    QCommandLineOption sourceOpt(QStringList{QStringLiteral("f"), QStringLiteral("folder")},
                                 QStringLiteral("Folder, file or playlist to queue on Player 1 (repeatable)."),
                                 QStringLiteral("path"));
    QCommandLineOption streamOpt(QStringLiteral("stream"),
                                 QStringLiteral("Stream to icecast://source:password@host:port/mount."), QStringLiteral("url"));
    QCommandLineOption encoderOpt(QStringLiteral("encoder"),
                                  QStringLiteral("Extra encoder format:kbps:url, format mp3|aac|heaac|heaacv2 (repeatable)."),
                                  QStringLiteral("spec"));
    QCommandLineOption bitrateOpt(QStringLiteral("bitrate"), QStringLiteral("MP3 bitrate in kbps (default 128)."),
                                  QStringLiteral("kbps"), QStringLiteral("128"));
    QCommandLineOption durationOpt(QStringLiteral("duration"), QStringLiteral("Headless: stop after N seconds."),
                                   QStringLiteral("seconds"), QStringLiteral("0"));
    QCommandLineOption reportOpt(QStringLiteral("report"), QStringLiteral("Headless: write metrics JSON here."),
                                 QStringLiteral("file"));
    QCommandLineOption standbyOpt(QStringLiteral("standby"),
                                  QStringLiteral("Seconds of silence tolerance before the stream disconnects (-1 = never)."),
                                  QStringLiteral("seconds"), QStringLiteral("300"));
    QCommandLineOption crossfadeOpt(QStringLiteral("crossfade"), QStringLiteral("Crossfade in ms (default 4000)."),
                                    QStringLiteral("ms"), QStringLiteral("4000"));
    QCommandLineOption noConnectOpt(QStringLiteral("no-connect"),
                                    QStringLiteral("Don't connect the outputs to the sound cards (tests, manual routing)."));
    QCommandLineOption dataOpt(QStringLiteral("data-dir"),
                               QStringLiteral("Use this folder for the database, settings and cache (tests)."),
                               QStringLiteral("dir"));
    parser.addOptions({headlessOpt, langsOpt, audioOpt, sourceOpt, streamOpt, encoderOpt, bitrateOpt, durationOpt, reportOpt, standbyOpt,
                       crossfadeOpt, dataOpt, noConnectOpt});
    parser.process(*app);

#ifdef BRS_WITH_MEDIA
    DefaultMedia media;
    const QString defaultAudio = parser.value(audioOpt);
#else
    // Sem as bibliotecas de mídia: só WAV e sem placa de som.
    BasicMediaProvider media;
    const QString defaultAudio = QStringLiteral("null");
#endif
    StationPaths paths = StationPaths::standard();
    if (listLanguages) {
        LanguageManager mgr(paths.systemLocaleDirs, paths.dataDir + QStringLiteral("/locales"));
        QTextStream out(stdout);
        for (const LanguageInfo &l : mgr.scan())
            out << l.code << '\t' << l.percent << '\t' << l.nativeName << '\t' << (l.valid ? l.file : l.error) << '\n';
        return 0;
    }
    if (parser.isSet(dataOpt)) {
        const QString d = parser.value(dataOpt);
        paths.dataDir = d + QStringLiteral("/data");
        paths.dbPath = paths.dataDir + QStringLiteral("/brstream.db");
        paths.cacheDir = d + QStringLiteral("/cache");
        paths.settingsFile = d + QStringLiteral("/brstream.conf");
    }

    // Caminhos completos: a outra instância tem outra pasta atual.
    QStringList files;
    for (const QString &f : parser.values(sourceOpt) + parser.positionalArguments())
        files << (f.contains(QStringLiteral("://")) ? f : QFileInfo(f).absoluteFilePath());
    // Dois programas não podem brigar pelo mesmo banco e pelas mesmas placas.
    SingleInstance instance(paths.dataDir);
    if (!instance.acquire()) {
        if (!headless && instance.forward(files))
            return 0;
        const QString text = QObject::tr("BrStream is already open with this data folder:\n%1").arg(paths.dataDir);
        if (headless)
            QTextStream(stderr) << text << Qt::endl;
        else
            QMessageBox::warning(nullptr, QStringLiteral("BrStream"), text);
        return 6;
    }
    // Quem abrir o programa de novo é atendido desde já; os arquivos esperam a janela.
    std::function<void(const QStringList &)> onOpen;
    QStringList early;
    bool wanted = false;
    if (!headless)
        instance.listen([&](const QStringList &more) {
            if (onOpen)
                onOpen(more);
            else
                early << more, wanted = true;
        });

    if (headless) {
        HeadlessOptions o;
        o.sources = parser.values(sourceOpt) + parser.positionalArguments();
        o.streamUrl = parser.value(streamOpt);
        o.encoders = parser.values(encoderOpt);
        o.bitrateKbps = parser.value(bitrateOpt).toInt();
        o.audio = defaultAudio;
        o.connectCards = !parser.isSet(noConnectOpt);
        o.durationSec = parser.value(durationOpt).toInt();
        o.reportPath = parser.value(reportOpt);
        o.standbySec = parser.value(standbyOpt).toInt();
        o.crossfadeMs = parser.value(crossfadeOpt).toInt();
        return runHeadless(media, paths, o);
    }

    Logger logger(Logger::standardDir());
    Station station(media, paths);
    QString error;
    if (!station.open(&error)) {
        QMessageBox::critical(nullptr, QStringLiteral("BrStream"), error);
        return 1;
    }
    station.setAutoConnect(!parser.isSet(noConnectOpt));
    if (!station.startAudio(defaultAudio, &error)) {
        QMessageBox::critical(nullptr, QObject::tr("BrStream"),
                              QObject::tr("Could not start audio:\n%1\n\nStarting without a sound card.").arg(error));
        station.startAudio(QStringLiteral("null"));
    }
#ifndef BRS_WITH_MEDIA
    QMessageBox::information(nullptr, QObject::tr("BrStream"),
                             QObject::tr("This build has no media libraries: it only plays WAV files and has no sound "
                                         "card (null audio). Install the dependencies and rebuild for the full program."));
#endif
    MainWindow w(station, &logger);
    if (!files.isEmpty())
        station.dropOnQueue(0, files, -1);
    // Abrir o programa de novo traz esta janela e põe os arquivos na fila do Player 1.
    onOpen = [&](const QStringList &more) {
        w.setWindowState((w.windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
        w.show();
        w.raise();
        w.activateWindow();
        if (!more.isEmpty())
            station.dropOnQueue(0, more, -1);
    };
    w.showInitial();
    if (wanted)
        onOpen(early);
    return app->exec();
}
