// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Encoders da Fase 2 (seção 12): AAC-LC e HE-AAC pelo cliente próprio no
// Icecast, SHOUTcast v1 (protocolo ICY, pela porta de compatibilidade do
// Icecast), metadados, reinício só do encoder que caiu, vários encoders ao mesmo
// tempo e a leitura de ouvintes.
#include <QtTest>

#include <QFile>
#include <QTemporaryDir>

#include <csignal>

#include "IcecastFixture.h"
#include "TestUtil.h"
#include "app/Station.h"
#include "decode/FfmpegDecoder.h"
#include "decode/TrackStream.h"
#include "encode/FdkaacProcessEncoder.h"
#include "media/DefaultMedia.h"
#include "stream/StatsRelay.h"

using namespace brs;
using namespace brs::test;

namespace {

// Ouvinte que guarda o que recebe (para decodificar depois).
struct Recorder : QObject {
    QTcpSocket sock;
    QByteArray data;
    bool headerDone = false;
    Recorder(int port, const QString &mount)
    {
        connect(&sock, &QTcpSocket::readyRead, this, [this] {
            data += sock.readAll();
            if (!headerDone) {
                const int sep = int(data.indexOf("\r\n\r\n"));
                if (sep >= 0) {
                    data = data.mid(sep + 4);
                    headerDone = true;
                }
            }
        });
        sock.connectToHost(QHostAddress::LocalHost, quint16(port));
        sock.waitForConnected(2000);
        sock.write(QStringLiteral("GET %1 HTTP/1.0\r\nHost: x\r\n\r\n").arg(mount).toLatin1());
    }
};

struct Rig {
    QTemporaryDir dir;
    DefaultMedia media;
    std::unique_ptr<Station> station;
    Icecast ice;
    Rig()
    {
        StationPaths p;
        p.dataDir = dir.filePath(QStringLiteral("d"));
        p.dbPath = p.dataDir + QStringLiteral("/b.db");
        p.cacheDir = dir.filePath(QStringLiteral("c"));
        p.settingsFile = dir.filePath(QStringLiteral("b.conf"));
        station = std::make_unique<Station>(media, p);
        QVERIFY(station->open());
        QVERIFY(station->startAudio(QStringLiteral("null")));
        QVERIFY(ice.start());
        station->setStandbyTolerance(-1);
    }
    ~Rig()
    {
        station->stopAllEncoders();
        station->stopAudio();
    }
    EncoderConfig encoder(const QString &name, const QString &format, int kbps, const QString &mount,
                          ServerConfig::Protocol proto = ServerConfig::Protocol::Icecast)
    {
        EncoderConfig e;
        e.name = name;
        e.format = format;
        e.bitrateKbps = kbps;
        e.target.protocol = proto;
        e.target.host = QStringLiteral("127.0.0.1");
        e.target.port = ice.port;
        e.target.mount = mount;
        e.target.password = ice.password;
        e.target.name = name;
        station->saveEncoder(e);
        return e;
    }
    void pump(int ms)
    {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            station->tick();
            QTest::qWait(10);
        }
    }
    void playTone()
    {
        QueueEntry e;
        e.title = QStringLiteral("Título com acento ç");
        e.artist = QStringLiteral("Artista");
        e.decoder = toneTrack(440, 60000, 0.4f);
        station->player(0).append(e);
        station->player(0).play();
    }
};

// Decodifica o que o ouvinte recebeu: a duração tem de bater com o tempo ouvindo.
double decodedSeconds(const QByteArray &bytes, const QString &ext, const QTemporaryDir &dir)
{
    const QString f = dir.filePath(QStringLiteral("rx.") + ext);
    QFile out(f);
    out.open(QIODevice::WriteOnly);
    out.write(bytes);
    out.close();
    FfmpegDecoder d(f);
    if (!d.open(48000))
        return -1;
    std::vector<float> buf(8192 * 2);
    int64_t total = 0;
    int n;
    while ((n = d.decode(buf.data(), 8192)) > 0)
        total += n;
    return double(total) / 48000.0;
}

} // namespace

class TestEncoders : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("icecast2")).isEmpty())
            QSKIP("icecast2 não instalado");
        TrackStream::setPollIntervalMicros(2000);
        std::signal(SIGPIPE, SIG_DFL); // a queda de um servidor não pode derrubar o processo
    }

    // Três encoders ao mesmo tempo (MP3, AAC-LC, HE-AAC) para o mesmo servidor.
    void threeEncodersAndMetadata()
    {
        Rig r;
        const EncoderConfig mp3 = r.encoder(QStringLiteral("MP3"), QStringLiteral("mp3"), 128, QStringLiteral("/mp3"));
        const EncoderConfig aac = r.encoder(QStringLiteral("AAC"), QStringLiteral("aac"), 96, QStringLiteral("/aac"));
        const bool fdk = FdkaacProcessEncoder::available();
        EncoderConfig he;
        if (fdk)
            he = r.encoder(QStringLiteral("HE"), QStringLiteral("heaac"), 48, QStringLiteral("/he"));
        QStringList errors;
        QCOMPARE(r.station->startAllEncoders(&errors), fdk ? 3 : 2);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char(';'))));
        r.playTone();
        r.pump(2500);
        Recorder lm(r.ice.port, QStringLiteral("/mp3")), la(r.ice.port, QStringLiteral("/aac"));
        std::unique_ptr<Recorder> lh;
        if (fdk)
            lh = std::make_unique<Recorder>(r.ice.port, QStringLiteral("/he"));
        r.pump(8000);
        QCOMPARE(r.station->airStatus(), Station::AirStatus::OnAir);
        // Os três decodificam com ~8 s (mais o burst inicial do servidor).
        const double sm = decodedSeconds(lm.data, QStringLiteral("mp3"), r.dir);
        const double sa = decodedSeconds(la.data, QStringLiteral("aac"), r.dir);
        qInfo("MP3 %.1f s, AAC-LC %.1f s", sm, sa);
        QVERIFY(sm > 7.0 && sm < 12.0);
        QVERIFY(sa > 7.0 && sa < 12.0);
        if (fdk) {
            const double sh = decodedSeconds(lh->data, QStringLiteral("aac"), r.dir);
            qInfo("HE-AAC %.1f s", sh);
            QVERIFY(sh > 7.0 && sh < 12.0);
        }
        // O título chegou aos três mounts (inclusive os de AAC, pelo cliente próprio).
        const QJsonObject ice = statusJson(r.ice.port);
        const QJsonArray sources = ice.value(QStringLiteral("source")).toArray();
        int withTitle = 0;
        for (const QJsonValue &v : sources)
            withTitle += v.toObject().value(QStringLiteral("title")).toString() == QStringLiteral("Artista - Título com acento ç");
        QCOMPARE(withTitle, fdk ? 3 : 2);
        // Ouvintes lidos do servidor.
        r.station->pollListeners();
        QVERIFY(QTest::qWaitFor([&] { return r.station->listeners() >= (fdk ? 3 : 2); }, 5000));
        QVERIFY(r.station->encoderStats(mp3.id).connects == 1);
        QVERIFY(r.station->encoderStats(aac.id).connects == 1);
    }

    // O fdkaac congela (não lê nem escreve): é trocado sem o servidor derrubar a conexão.
    void fdkaacFreezeKeepsTheConnection()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("fdkaac")).isEmpty())
            QSKIP("fdkaac não instalado");
        Rig r;
        const EncoderConfig he = r.encoder(QStringLiteral("HE"), QStringLiteral("heaac"), 48, QStringLiteral("/congela"));
        QCOMPARE(r.station->startAllEncoders(), 1);
        r.playTone();
        r.pump(3000);
        const auto before = r.station->encoderStats(he.id);
        QVERIFY(before.bytesSent > 0);
        QProcess pk;
        pk.start(QStringLiteral("pkill"), {QStringLiteral("-STOP"), QStringLiteral("-P"), QString::number(getpid()), QStringLiteral("fdkaac")});
        pk.waitForFinished();
        r.pump(4000);
        const auto after = r.station->encoderStats(he.id);
        QCOMPARE(after.encoderRestarts, 1);
        QCOMPARE(after.connects, 1);
        QVERIFY(after.bytesSent > before.bytesSent); // voltou a transmitir em menos de 4 s
    }

    // O fdkaac morre: só aquele encoder é reiniciado, os outros nem percebem.
    void fdkaacCrashRestartsOnlyItself()
    {
        if (!FdkaacProcessEncoder::available())
            QSKIP("fdkaac não instalado");
        Rig r;
        const EncoderConfig mp3 = r.encoder(QStringLiteral("MP3"), QStringLiteral("mp3"), 128, QStringLiteral("/mp3"));
        const EncoderConfig he = r.encoder(QStringLiteral("HE"), QStringLiteral("heaacv2"), 32, QStringLiteral("/he2"));
        QCOMPARE(r.station->startAllEncoders(), 2);
        r.playTone();
        r.pump(2000);
        // Mata o processo fdkaac filho.
        QProcess pk;
        pk.start(QStringLiteral("pkill"), {QStringLiteral("-KILL"), QStringLiteral("-P"), QString::number(getpid()), QStringLiteral("fdkaac")});
        pk.waitForFinished();
        r.pump(4000);
        QVERIFY(r.station->encoderStats(he.id).encoderRestarts >= 1);
        QCOMPARE(r.station->encoderStats(mp3.id).encoderRestarts, 0);
        QCOMPARE(r.station->encoderStats(mp3.id).connects, 1);
        QCOMPARE(r.station->encoderStats(he.id).state, StreamOutput::State::Connected);
        Recorder lh(r.ice.port, QStringLiteral("/he2"));
        r.pump(4000);
        QVERIFY(decodedSeconds(lh.data, QStringLiteral("aac"), r.dir) > 3.0);
    }

    // SHOUTcast v1 (ICY): MP3 pela libshout e AAC pelo cliente próprio, na porta + 1.
    void shoutcastV1()
    {
        Rig r;
        const EncoderConfig sc = r.encoder(QStringLiteral("SC"), QStringLiteral("aac"), 64, QString(),
                                           ServerConfig::Protocol::Shoutcast1);
        QString err;
        QVERIFY2(r.station->startEncoder(sc.id, &err), qPrintable(err));
        r.playTone();
        r.pump(3000);
        QCOMPARE(r.station->encoderStats(sc.id).state, StreamOutput::State::Connected);
        Recorder l(r.ice.port, QStringLiteral("/sc"));
        r.pump(5000);
        QVERIFY(decodedSeconds(l.data, QStringLiteral("aac"), r.dir) > 4.0);
        r.station->stopEncoder(sc.id);
        // MP3 para SHOUTcast pela libshout.
        const EncoderConfig sc2 = r.encoder(QStringLiteral("SC2"), QStringLiteral("mp3"), 128, QString(),
                                            ServerConfig::Protocol::Shoutcast1);
        QVERIFY2(r.station->startEncoder(sc2.id, &err), qPrintable(err));
        r.pump(3000);
        QCOMPARE(r.station->encoderStats(sc2.id).state, StreamOutput::State::Connected);
    }

    void statsParsers()
    {
        const auto v1 = StatsRelay::parseShoutcast1("<html><body>12,1,40,500,10,128,Artista - Faixa</body></html>");
        QVERIFY(v1.ok);
        QCOMPARE(v1.current, 12);
        QCOMPARE(v1.peak, 40);
        const auto v2 = StatsRelay::parseShoutcast2(
            "<?xml version=\"1.0\"?><SHOUTCASTSERVER><CURRENTLISTENERS>7</CURRENTLISTENERS><PEAKLISTENERS>9</PEAKLISTENERS></SHOUTCASTSERVER>");
        QVERIFY(v2.ok);
        QCOMPARE(v2.current, 7);
        QCOMPARE(v2.peak, 9);
        const auto ice = StatsRelay::parseIcecast(
            R"({"icestats":{"source":[{"listenurl":"http://x:8000/a","listeners":3,"listener_peak":5,"title": -},{"listenurl":"http://x:8000/b","listeners":1,"listener_peak":2}]}})",
            QStringLiteral("/a"));
        QVERIFY(ice.ok);
        QCOMPARE(ice.current, 3);
        QCOMPARE(ice.peak, 5);
        QVERIFY(!StatsRelay::parseShoutcast1("lixo").ok);
    }
};

QTEST_GUILESS_MAIN(TestEncoders)
#include "tst_encoders.moc"
