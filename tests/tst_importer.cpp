// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Importação em segundo plano e expansão de pastas/playlists (seções 6.2 e 8).
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "TestUtil.h"
#include "app/MediaProvider.h"
#include "decode/WavDecoder.h"
#include "library/Database.h"
#include "library/Importer.h"
#include "library/Library.h"

using namespace brs;
using namespace brs::test;

class TestImporter : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;

    void writeText(const QString &path, const QByteArray &text)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
    }

private Q_SLOTS:
    void wavDecoderResamples()
    {
        const QString p = m_dir.filePath(QStringLiteral("r.wav"));
        QVERIFY(writeToneWav(p, 440, 2000, 0.5f, 0, 0, 44100));
        WavDecoder d(p);
        QVERIFY(d.open(48000));
        QCOMPARE(d.durationMs(), int64_t(2000));
        std::vector<float> buf(48000 * 3 * 2);
        int total = 0, n;
        while ((n = d.decode(buf.data() + size_t(total) * 2, 4096)) > 0)
            total += n;
        QVERIFY(std::abs(total - 96000) <= 2);
        float pk = 0;
        for (int i = 0; i < total; ++i)
            pk = std::max(pk, std::fabs(buf[size_t(i) * 2]));
        QVERIFY(std::fabs(pk - 0.5f) < 0.01f);
        QVERIFY(d.seekMs(1000));
        QVERIFY(d.decode(buf.data(), 4096) == 4096);
    }

    void importAnalyzesInBackground()
    {
        const QString music = m_dir.filePath(QStringLiteral("musica"));
        QDir().mkpath(music + QStringLiteral("/sub"));
        QVERIFY(writeToneWav(music + QStringLiteral("/01 a.wav"), 440, 4000, 0.5f, 700, 1200));
        QVERIFY(writeToneWav(music + QStringLiteral("/02 b.wav"), 550, 3000, 0.25f, 0, 0));
        QVERIFY(writeToneWav(music + QStringLiteral("/sub/03 c.wav"), 660, 2000));
        writeText(music + QStringLiteral("/lista.m3u8"), "01 a.wav\n"); // dentro da pasta: não expande
        writeText(music + QStringLiteral("/quebrado.wav"), "nao sou um wav");

        Database db;
        QVERIFY(db.openSqlite(m_dir.filePath(QStringLiteral("lib.db"))));
        Library lib(db);
        BasicMediaProvider media;
        Importer imp(lib, media);
        int done = 0;
        imp.onDone = [&](const QString &, int64_t, const TrackInfo &) { ++done; };
        CategoryRecord cat;
        cat.name = QStringLiteral("Música");
        lib.addCategory(cat);

        QStringList warnings;
        const QStringList files = Importer::expand({music}, 3, &warnings);
        QCOMPARE(files.size(), 4); // 3 bons + o quebrado (a lista não entra)
        QCOMPARE(QFileInfo(files[0]).fileName(), QString("01 a.wav"));
        QCOMPARE(QFileInfo(files[3]).fileName(), QString("03 c.wav"));

        QElapsedTimer t;
        t.start();
        imp.importFiles(files, cat.id);
        QVERIFY(t.elapsed() < 50); // não bloqueia
        QVERIFY(imp.waitForIdle(20000));
        QCOMPARE(done, 4);
        QCOMPARE(lib.trackCount(), 4);
        auto a = lib.trackByPath(music + QStringLiteral("/01 a.wav"));
        QVERIFY(a && a->analyzed);
        QVERIFY2(std::abs(a->cueInMs - 700) <= 20, qPrintable(QString::number(a->cueInMs)));
        QVERIFY2(std::abs(a->cueOutMs - 2800) <= 20, qPrintable(QString::number(a->cueOutMs)));
        QVERIFY(a->loudnessLufs < -5.0 && a->loudnessLufs > -8.0);
        QCOMPARE(int(lib.tracksInCategory(cat.id).size()), 3);
        auto broken = lib.trackByPath(music + QStringLiteral("/quebrado.wav"));
        QVERIFY(broken && !broken->analyzed && broken->missing);
    }

    // Playlist dentro de playlist até 3 níveis; referência circular ignorada.
    void nestedPlaylists()
    {
        const QString d = m_dir.filePath(QStringLiteral("listas"));
        QDir().mkpath(d);
        for (const char *n : {"x.wav", "y.wav", "z.wav"})
            QVERIFY(writeToneWav(d + QLatin1Char('/') + QLatin1String(n), 440, 500));
        writeText(d + QStringLiteral("/n3.m3u"), "z.wav\n");
        writeText(d + QStringLiteral("/n2.m3u"), "y.wav\nn3.m3u\n");
        writeText(d + QStringLiteral("/n1.m3u8"), "x.wav\nn2.m3u\nn1.m3u8\n"); // circular
        QStringList warnings;
        const QStringList files = Importer::expand({d + QStringLiteral("/n1.m3u8")}, 3, &warnings);
        QStringList names;
        for (const auto &f : files)
            names << QFileInfo(f).fileName();
        QCOMPARE(names, (QStringList{"x.wav", "y.wav", "z.wav"}));
        QCOMPARE(warnings.size(), 1);
        QVERIFY(warnings[0].contains(QStringLiteral("Circular")));
        // Só 2 níveis permitidos: z.wav (3º nível) fica de fora.
        warnings.clear();
        QCOMPARE(Importer::expand({d + QStringLiteral("/n1.m3u8")}, 2, &warnings).size(), 2);
    }
};

QTEST_GUILESS_MAIN(TestImporter)
#include "tst_importer.moc"
