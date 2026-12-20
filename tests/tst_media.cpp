// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Mídia real: decodificação FFmpeg dos formatos da seção 6.2, posicionamento,
// análise (Gap Killer), tags e o encoder MP3.
#include <QtTest>

#include <QDir>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cmath>
#include <vector>

#include "decode/FfmpegDecoder.h"
#include "decode/TrackStream.h"
#include "dsp/SilenceDetector.h"
#include "encode/LameEncoder.h"
#include "media/DefaultMedia.h"
#include "library/TagReader.h"

using namespace brs;

namespace {

// Gera um arquivo com o ffmpeg de linha de comando: silêncio + tom + silêncio.
bool makeTone(const QString &path, double headSec, double toneSec, double tailSec, int rate = 44100,
              int channels = 2, const QStringList &extra = {})
{
    // Uma expressão por canal: o estéreo sai direto, sem o -3 dB do upmix do ffmpeg.
    const QString expr = QStringLiteral("if(between(t,%1,%2),0.5*sin(2*PI*440*t),0)").arg(headSec).arg(headSec + toneSec);
    const QString filter = QStringLiteral("aevalsrc='%1':s=%2:d=%3")
                               .arg(channels == 1 ? expr : expr + QLatin1Char('|') + expr)
                               .arg(rate)
                               .arg(headSec + toneSec + tailSec);
    QStringList args{QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                     QStringLiteral("-y"), QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"), filter};
    args << extra << path;
    QProcess p;
    p.start(QStringLiteral("ffmpeg"), args);
    p.waitForFinished(60000);
    return p.exitCode() == 0 && QFileInfo::exists(path);
}

std::vector<float> decodeAll(const QString &path, int rate, int64_t *durationMs = nullptr)
{
    FfmpegDecoder d(path);
    std::vector<float> out;
    if (!d.open(rate))
        return out;
    if (durationMs)
        *durationMs = d.durationMs();
    std::vector<float> buf(4096 * 2);
    int n;
    while ((n = d.decode(buf.data(), 4096)) > 0)
        out.insert(out.end(), buf.begin(), buf.begin() + n * 2);
    return out;
}

float rms(const std::vector<float> &v, size_t fromFrame, size_t frames)
{
    double sq = 0;
    for (size_t i = fromFrame; i < fromFrame + frames && i * 2 < v.size(); ++i)
        sq += double(v[i * 2]) * v[i * 2];
    return float(std::sqrt(sq / double(frames)));
}

} // namespace

class TestMedia : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;

private Q_SLOTS:
    void initTestCase()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty())
            QSKIP("ffmpeg (linha de comando) não instalado");
        QVERIFY(m_dir.isValid());
    }

    void formats_data()
    {
        QTest::addColumn<QString>("ext");
        QTest::addColumn<QStringList>("args");
        QTest::newRow("mp3") << "mp3" << QStringList{"-c:a", "libmp3lame", "-b:a", "192k"};
        QTest::newRow("flac") << "flac" << QStringList{};
        QTest::newRow("ogg") << "ogg" << QStringList{"-c:a", "libvorbis"};
        QTest::newRow("opus") << "opus" << QStringList{"-c:a", "libopus"};
        QTest::newRow("wav") << "wav" << QStringList{};
        QTest::newRow("m4a") << "m4a" << QStringList{"-c:a", "aac", "-b:a", "192k"};
    }

    // Seção 6.2: todos os formatos decodificam na taxa do motor, com a duração certa.
    void formats()
    {
        QFETCH(QString, ext);
        QFETCH(QStringList, args);
        const QString path = m_dir.filePath(QStringLiteral("tone.") + ext);
        if (!makeTone(path, 1.0, 3.0, 1.0, 44100, 2, args))
            QSKIP(qPrintable(QStringLiteral("ffmpeg não gerou %1").arg(ext)));
        int64_t dur = -1;
        const std::vector<float> pcm = decodeAll(path, 48000, &dur);
        const double secs = double(pcm.size() / 2) / 48000.0;
        QVERIFY2(std::fabs(secs - 5.0) < 0.06, qPrintable(QString::number(secs)));
        QVERIFY(std::fabs(double(dur) / 1000.0 - 5.0) < 0.1);
        // Silêncio no começo, tom de amplitude 0,5 (RMS 0,354) no meio.
        QVERIFY(rms(pcm, 4800, 24000) < 0.01f);
        QVERIFY2(std::fabs(rms(pcm, 48000 * 2, 48000) - 0.3536f) < 0.02f, qPrintable(QString::number(rms(pcm, 96000, 48000))));
    }

    // Gap Killer: os pontos de cue caem nas bordas do silêncio.
    void analyzerFindsCuePoints()
    {
        const QString path = m_dir.filePath(QStringLiteral("gap.flac"));
        QVERIFY(makeTone(path, 1.5, 4.0, 2.0));
        DefaultMedia media;
        const TrackInfo a = media.analyze(path);
        QVERIFY2(a.ok, qPrintable(a.error));
        // Tom de amplitude 0,5 nos dois canais: perto de -6 LUFS (o silêncio fica fora pelo gate).
        QVERIFY2(a.loudnessLufs < -5.5f && a.loudnessLufs > -8.0f, qPrintable(QString::number(a.loudnessLufs)));
        QVERIFY(a.waveform.size() > 700);
        QVERIFY(std::abs(a.durationMs - 7500) < 30);
        QVERIFY2(std::abs(a.cueInMs - 1500) <= 20, qPrintable(QString::number(a.cueInMs)));
        QVERIFY2(std::abs(a.cueOutMs - 5500) <= 20, qPrintable(QString::number(a.cueOutMs)));
        QVERIFY(std::fabs(a.peakDb + 6.02f) < 0.3f);
    }

    // Posicionamento exato no cue_in (descarta até a amostra certa).
    void seekIsSampleAccurate()
    {
        const QString path = m_dir.filePath(QStringLiteral("seek.mp3"));
        QVERIFY(makeTone(path, 2.0, 3.0, 0.0, 48000, 2, {"-c:a", "libmp3lame", "-b:a", "256k"}));
        FfmpegDecoder d(path);
        QVERIFY(d.open(48000));
        QVERIFY(d.seekMs(1990));
        std::vector<float> buf(48000 * 2);
        const int n = d.decode(buf.data(), 48000);
        QCOMPARE(n, 48000);
        // 10 ms de silêncio e depois o tom (tolerância de 2 ms pelo MP3).
        float maxFirst = 0.0f;
        for (int i = 0; i < 380; ++i)
            maxFirst = std::max(maxFirst, std::fabs(buf[size_t(i) * 2]));
        QVERIFY2(maxFirst < 0.02f, qPrintable(QString::number(maxFirst)));
        float maxAfter = 0.0f;
        for (int i = 600; i < 2000; ++i)
            maxAfter = std::max(maxAfter, std::fabs(buf[size_t(i) * 2]));
        QVERIFY(maxAfter > 0.4f);
    }

    void monoIsCenteredAtFullLevel()
    {
        const QString path = m_dir.filePath(QStringLiteral("mono.wav"));
        QVERIFY(makeTone(path, 0.0, 2.0, 0.0, 44100, 1));
        const std::vector<float> pcm = decodeAll(path, 48000);
        QVERIFY(pcm.size() > 48000 * 2);
        float l = 0, r = 0;
        for (size_t i = 24000; i < 48000; ++i) {
            l = std::max(l, std::fabs(pcm[i * 2]));
            r = std::max(r, std::fabs(pcm[i * 2 + 1]));
        }
        QVERIFY2(std::fabs(l - 0.5f) < 0.02f, qPrintable(QString::number(l)));
        QVERIFY(std::fabs(r - 0.5f) < 0.02f);
    }

    // Arquivo sumido ou corrompido: falha limpa, sem travar (seção 5.8).
    void brokenFiles()
    {
        FfmpegDecoder missing(m_dir.filePath(QStringLiteral("nao-existe.mp3")));
        QVERIFY(!missing.open(48000));
        QVERIFY(!missing.errorString().isEmpty());

        const QString junk = m_dir.filePath(QStringLiteral("lixo.mp3"));
        QFile f(junk);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QByteArray bytes(64 * 1024, '\0');
        for (int i = 0; i < bytes.size(); ++i)
            bytes[i] = char((i * 7919) & 0xff);
        f.write(bytes);
        f.close();
        TrackStream ts(FfmpegDecoder::create(junk), 48000);
        ts.start();
        ts.waitPrebuffer(1.0, 5000);
        QVERIFY(ts.decodeDone());

        // Truncado no meio: toca o que dá e termina.
        const QString full = m_dir.filePath(QStringLiteral("inteiro.mp3"));
        QVERIFY(makeTone(full, 0.0, 6.0, 0.0, 44100, 2, {"-c:a", "libmp3lame"}));
        QFile in(full);
        QVERIFY(in.open(QIODevice::ReadOnly));
        const QByteArray data = in.readAll();
        const QString cut = m_dir.filePath(QStringLiteral("cortado.mp3"));
        QFile out(cut);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(data.left(data.size() / 2));
        out.close();
        const std::vector<float> pcm = decodeAll(cut, 48000);
        const double secs = double(pcm.size() / 2) / 48000.0;
        QVERIFY2(secs > 2.5 && secs < 3.6, qPrintable(QString::number(secs)));
    }

    void tags()
    {
        const QString path = m_dir.filePath(QStringLiteral("tags.mp3"));
        QVERIFY(makeTone(path, 0.0, 1.0, 0.0, 44100, 2,
                         {"-c:a", "libmp3lame", "-metadata", "title=Canção Ação", "-metadata", "artist=Banda Ç",
                          "-metadata", "album=Disco", "-metadata", "date=1999"}));
        const TrackTags t = readTags(path);
        QVERIFY(t.ok);
        QCOMPARE(t.title, QString("Canção Ação"));
        QCOMPARE(t.artist, QString("Banda Ç"));
        QCOMPARE(t.album, QString("Disco"));
        QCOMPARE(t.year, 1999);
        QVERIFY(std::abs(t.durationMs - 1000) < 60);
    }

    // Encoder MP3: codifica um tom e o FFmpeg lê de volta com o mesmo nível.
    void lameRoundTrip()
    {
        LameEncoder enc;
        QVERIFY(enc.open(48000, 2, 128));
        std::vector<float> pcm(48000 * 2 * 3);
        for (size_t i = 0; i < pcm.size() / 2; ++i)
            pcm[i * 2] = pcm[i * 2 + 1] = 0.5f * float(std::sin(2.0 * M_PI * 1000.0 * double(i) / 48000.0));
        std::vector<uint8_t> mp3;
        for (size_t off = 0; off < pcm.size() / 2; off += 1152)
            QVERIFY(enc.encode(pcm.data() + off * 2, int(std::min<size_t>(1152, pcm.size() / 2 - off)), mp3));
        enc.flush(mp3);
        // 3 s a 128 kbps ≈ 48 KB (CBR).
        QVERIFY2(std::abs(int(mp3.size()) - 48000) < 3000, qPrintable(QString::number(mp3.size())));
        const QString path = m_dir.filePath(QStringLiteral("lame.mp3"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(reinterpret_cast<const char *>(mp3.data()), qint64(mp3.size()));
        f.close();
        const std::vector<float> back = decodeAll(path, 48000);
        QVERIFY(back.size() / 2 > 48000 * 2);
        QVERIFY(std::fabs(rms(back, 48000, 48000) - 0.3536f) < 0.02f);
    }
};

QTEST_GUILESS_MAIN(TestMedia)
#include "tst_media.moc"
