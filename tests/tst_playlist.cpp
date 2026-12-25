// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "library/Playlist.h"

using namespace brs;

namespace {
void touch(const QString &path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("x");
}
void writeText(const QString &path, const QByteArray &text)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}
} // namespace

class TestPlaylist : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void scanFolderNaturalOrder()
    {
        QTemporaryDir tmp;
        const QString d = tmp.path();
        touch(d + "/faixa 10.mp3");
        touch(d + "/faixa 2.mp3");
        touch(d + "/Faixa 1.flac");
        touch(d + "/capa.jpg");
        touch(d + "/lista.m3u8"); // playlists dentro da pasta não entram (seção 8)
        touch(d + "/b/x.ogg");
        touch(d + "/a/z.opus");
        const QStringList files = playlist::scanFolder(d);
        QStringList rel;
        for (const auto &f : files)
            rel << QDir(d).relativeFilePath(f);
        QCOMPARE(rel, (QStringList{"Faixa 1.flac", "faixa 2.mp3", "faixa 10.mp3", "a/z.opus", "b/x.ogg"}));
    }

    void m3uRelativeAndAbsolute()
    {
        QTemporaryDir tmp;
        const QString d = tmp.path();
        touch(d + "/musicas/um.mp3");
        touch(d + "/dois.mp3");
        writeText(d + "/lista.m3u8", "#EXTM3U\n"
                                     "#EXTINF:215,Artista Um - Título Um\n"
                                     "musicas/um.mp3\n"
                                     "#EXTINF:-1,Sem artista\n" +
                                         QFile::encodeName(d + "/dois.mp3") + "\n"
                                                                              "sumiu.mp3\n");
        std::vector<PlaylistItem> items;
        QVERIFY(playlist::load(d + "/lista.m3u8", items));
        QCOMPARE(int(items.size()), 3);
        QCOMPARE(items[0].path, d + "/musicas/um.mp3");
        QCOMPARE(items[0].artist, QString("Artista Um"));
        QCOMPARE(items[0].title, QString("Título Um"));
        QCOMPARE(items[0].durationMs, int64_t(215000));
        QVERIFY(items[0].exists);
        QCOMPARE(items[1].title, QString("Sem artista"));
        QCOMPARE(items[1].durationMs, int64_t(-1));
        QVERIFY(!items[2].exists);
    }

    void pls()
    {
        QTemporaryDir tmp;
        const QString d = tmp.path();
        touch(d + "/a.mp3");
        writeText(d + "/l.pls", "[playlist]\nFile1=a.mp3\nTitle1=Banda - Canção\nLength1=180\nNumberOfEntries=1\n");
        std::vector<PlaylistItem> items;
        QVERIFY(playlist::load(d + "/l.pls", items));
        QCOMPARE(int(items.size()), 1);
        QCOMPARE(items[0].artist, QString("Banda"));
        QCOMPARE(items[0].durationMs, int64_t(180000));
    }

    // Um .pls editado ou acrescentado no painel era gravado como texto de .m3u, e a lista se
    // perdia ao abrir de novo.
    void plsRoundTrip()
    {
        QTemporaryDir tmp;
        const QString d = tmp.path();
        touch(d + "/a.mp3");
        std::vector<PlaylistItem> items(2);
        items[0].path = d + "/a.mp3";
        items[0].artist = "Banda";
        items[0].title = "Canção";
        items[0].durationMs = 180000;
        items[1].path = "/fora/b.mp3";
        items[1].title = "Sem artista";
        QVERIFY(playlist::save(d + "/L.PLS", items));
        std::vector<PlaylistItem> back;
        QVERIFY(playlist::load(d + "/L.PLS", back));
        QCOMPARE(int(back.size()), 2);
        QCOMPARE(back[0].path, d + "/a.mp3");
        QCOMPARE(back[0].artist, QString("Banda"));
        QCOMPARE(back[0].title, QString("Canção"));
        QCOMPARE(back[0].durationMs, int64_t(180000));
        QCOMPARE(back[1].path, QString("/fora/b.mp3"));
        QCOMPARE(back[1].title, QString("Sem artista"));
        QCOMPARE(back[1].durationMs, int64_t(-1));
    }

    void namesWithSlash()
    {
        QCOMPARE(playlist::fileNameFor(" Rock/Pop: anos 80? "), QString("Rock_Pop: anos 80?")); // só a barra atrapalha no Linux
        QCOMPARE(playlist::fileNameFor("../x"), QString(".._x"));
        QCOMPARE(playlist::fileNameFor(".."), QString("_"));
        QCOMPARE(playlist::fileNameFor("  "), QString("_"));
    }

    // Seção 7.5: relativos quando dentro da pasta da lista; mover tudo junto funciona.
    void saveM3u8RoundTripAndMove()
    {
        QTemporaryDir tmp;
        const QString d = tmp.path() + "/prog";
        touch(d + "/m/um.mp3");
        touch(tmp.path() + "/fora.mp3");
        std::vector<PlaylistItem> items(2);
        items[0].path = d + "/m/um.mp3";
        items[0].artist = "A";
        items[0].title = "Um";
        items[0].durationMs = 61400;
        items[1].path = tmp.path() + "/fora.mp3";
        QVERIFY(playlist::saveM3u8(d + "/prog.m3u8", items));
        QFile f(d + "/prog.m3u8");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(f.readAll());
        QVERIFY(text.contains("#EXTINF:61,A - Um\nm/um.mp3\n"));
        QVERIFY(text.contains(tmp.path() + "/fora.mp3"));
        f.close();
        // Move a pasta inteira (lista + músicas) e reabre.
        QVERIFY(QDir().rename(d, tmp.path() + "/movida"));
        std::vector<PlaylistItem> back;
        QVERIFY(playlist::load(tmp.path() + "/movida/prog.m3u8", back));
        QCOMPARE(back[0].path, tmp.path() + "/movida/m/um.mp3");
        QVERIFY(back[0].exists);
    }
};

QTEST_GUILESS_MAIN(TestPlaylist)
#include "tst_playlist.moc"
