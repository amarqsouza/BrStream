// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Playlists como itens de fila (seção 7.5): aceite das playlists da Fase 1.
#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "automation/PlaylistIO.h"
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

bool sameEntry(const QueueEntry &a, const QueueEntry &b)
{
    return a.kind == b.kind && a.path == b.path && a.title == b.title && a.artist == b.artist
           && a.cueInMs == b.cueInMs && a.introMs == b.introMs && a.fadeOutMs == b.fadeOutMs && a.cueOutMs == b.cueOutMs
           && a.durationMs == b.durationMs && a.noFade == b.noFade && a.scheduled == b.scheduled;
}
} // namespace

class TestPlaylistIO : public QObject {
    Q_OBJECT
private Q_SLOTS:
    // Aceite: fila de 30 faixas com separadores → .brpl e .m3u8 → reabrir; .brpl idêntico;
    // mover a pasta inteira e reabrir funciona.
    void brplRoundTripAndMove()
    {
        QTemporaryDir tmp;
        const QString prog = tmp.filePath(QStringLiteral("programa"));
        std::vector<QueueEntry> q;
        for (int i = 0; i < 30; ++i) {
            if (i % 10 == 0) {
                QueueEntry s;
                s.kind = QueueEntry::Kind::Separator;
                s.title = QStringLiteral("Bloco %1").arg(i / 10 + 1);
                s.scheduled = QTime(12 + i / 10, 0);
                q.push_back(s);
            }
            QueueEntry e;
            e.path = prog + QStringLiteral("/musicas/%1.mp3").arg(i, 2, 10, QLatin1Char('0'));
            touch(e.path);
            e.title = QStringLiteral("Faixa %1").arg(i);
            e.artist = QStringLiteral("Artista");
            e.durationMs = 200000 + i;
            e.cueInMs = 300 + i;
            e.introMs = 9000 + i;
            e.fadeOutMs = 190000 + i;
            e.cueOutMs = 198000 + i;
            e.noFade = i == 5;
            q.push_back(e);
        }
        PlayerSettings st;
        st.loop = LoopMode::Queue;
        st.endAction = QueueEndAction::LoadPlaylist;
        st.endPlaylist = QStringLiteral("outra.brpl");
        st.output = QStringLiteral("stream");
        QVERIFY(savePlaylistEntries(prog + QStringLiteral("/show.brpl"), q, st));
        QVERIFY(savePlaylistEntries(prog + QStringLiteral("/show.m3u8"), q));

        // Caminhos relativos no arquivo.
        QFile raw(prog + QStringLiteral("/show.brpl"));
        QVERIFY(raw.open(QIODevice::ReadOnly));
        QVERIFY(raw.readAll().contains("\"musicas/00.mp3\""));

        // Move tudo e reabre.
        const QString moved = tmp.filePath(QStringLiteral("movido"));
        QVERIFY(QDir().rename(prog, moved));
        PlaylistLoad back;
        QVERIFY(loadPlaylistEntries(moved + QStringLiteral("/show.brpl"), back));
        QCOMPARE(back.entries.size(), q.size());
        for (size_t i = 0; i < q.size(); ++i) {
            QueueEntry expected = q[i];
            if (!expected.isSeparator())
                expected.path.replace(prog, moved);
            QVERIFY2(sameEntry(back.entries[i], expected), qPrintable(QString::number(i)));
        }
        QVERIFY(back.missing.isEmpty());
        QVERIFY(back.settings.has_value());
        QCOMPARE(back.settings->loop, LoopMode::Queue);
        QCOMPARE(back.settings->endAction, QueueEndAction::LoadPlaylist);
        QCOMPARE(back.settings->output, QString("stream"));

        PlaylistLoad m3u;
        QVERIFY(loadPlaylistEntries(moved + QStringLiteral("/show.m3u8"), m3u));
        QCOMPARE(int(m3u.entries.size()), 30); // separadores não cabem no .m3u8
        QCOMPARE(m3u.entries[7].title, QString("Faixa 7"));
        QCOMPARE(m3u.entries[7].artist, QString("Artista"));
        QVERIFY(m3u.missing.isEmpty());
        QVERIFY(!m3u.settings.has_value());
    }

    // O caminho que o painel de playlists usa ao editar ou acrescentar.
    void appendToPls()
    {
        QTemporaryDir tmp;
        const QString d = tmp.path(), list = d + QStringLiteral("/radio.pls");
        std::vector<QueueEntry> q(1);
        touch(d + QStringLiteral("/a.mp3"));
        touch(d + QStringLiteral("/b.mp3"));
        q[0].path = d + QStringLiteral("/a.mp3");
        QVERIFY(savePlaylistEntries(list, q));
        PlaylistLoad pl;
        QVERIFY(loadPlaylistEntries(list, pl, {}, 1));
        QCOMPARE(int(pl.entries.size()), 1);
        QueueEntry b;
        b.path = d + QStringLiteral("/b.mp3");
        pl.entries.push_back(b);
        QVERIFY(savePlaylistEntries(list, pl.entries, pl.settings));
        PlaylistLoad again;
        QVERIFY(loadPlaylistEntries(list, again, {}, 1));
        QCOMPARE(int(again.entries.size()), 2);
        QCOMPARE(again.entries[1].path, b.path);
    }

    void missingAndRelocated()
    {
        QTemporaryDir tmp;
        const QString d = tmp.path();
        touch(d + QStringLiteral("/a.mp3"));
        touch(d + QStringLiteral("/novo/b.mp3"));
        QFile f(d + QStringLiteral("/l.m3u8"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#EXTM3U\na.mp3\n#EXTINF:100,X - B\nb.mp3\nc.mp3\n");
        f.close();
        PlaylistLoad out;
        const Relocator reloc = [&](const QueueEntry &e) -> std::optional<QString> {
            if (QFileInfo(e.path).fileName() == QLatin1String("b.mp3"))
                return d + QStringLiteral("/novo/b.mp3");
            return std::nullopt;
        };
        QVERIFY(loadPlaylistEntries(d + QStringLiteral("/l.m3u8"), out, reloc));
        QCOMPARE(int(out.entries.size()), 3);
        QVERIFY(!out.entries[1].missing);
        QCOMPARE(out.entries[1].path, d + QStringLiteral("/novo/b.mp3"));
        QVERIFY(out.entries[2].missing);
        QCOMPARE(out.missing, QStringList{d + QStringLiteral("/c.mp3")});
        QCOMPARE(out.relocated.size(), 1);
    }

    // Playlist dentro de playlist (incluindo .brpl dentro de .m3u8), circular ignorada.
    void nestedBrpl()
    {
        QTemporaryDir tmp;
        const QString d = tmp.path();
        touch(d + QStringLiteral("/1.mp3"));
        touch(d + QStringLiteral("/2.mp3"));
        std::vector<QueueEntry> inner(1);
        inner[0].path = d + QStringLiteral("/2.mp3");
        inner[0].cueInMs = 777;
        PlayerSettings s;
        s.output = QStringLiteral("main");
        QVERIFY(savePlaylistEntries(d + QStringLiteral("/dentro.brpl"), inner, s));
        QFile f(d + QStringLiteral("/fora.m3u8"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("1.mp3\ndentro.brpl\nfora.m3u8\n");
        f.close();
        PlaylistLoad out;
        QVERIFY(loadPlaylistEntries(d + QStringLiteral("/fora.m3u8"), out));
        QCOMPARE(int(out.entries.size()), 2);
        QCOMPARE(out.entries[1].cueInMs, int64_t(777));
        QVERIFY(!out.settings.has_value()); // as configurações do .brpl interno não valem
        QCOMPARE(out.warnings.size(), 1);
    }

    // Seção 8: vários arquivos, pastas e playlists juntos, na ordem recebida.
    void dropExpansion()
    {
        QTemporaryDir tmp;
        const QString d = tmp.path();
        touch(d + QStringLiteral("/solto.mp3"));
        touch(d + QStringLiteral("/pasta/b 10.ogg"));
        touch(d + QStringLiteral("/pasta/b 2.flac"));
        touch(d + QStringLiteral("/pasta/lista.m3u")); // dentro da pasta: não expande
        touch(d + QStringLiteral("/doc.pdf"));
        QFile f(d + QStringLiteral("/l.m3u"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("solto.mp3\nsumiu.mp3\n");
        f.close();
        const DropExpansion x = expandDrop({d + QStringLiteral("/l.m3u"), d + QStringLiteral("/pasta"),
                                            d + QStringLiteral("/doc.pdf"), d + QStringLiteral("/solto.mp3")});
        QStringList names;
        for (const auto &e : x.entries)
            names << QFileInfo(e.path).fileName();
        QCOMPARE(names, (QStringList{"solto.mp3", "sumiu.mp3", "b 2.flac", "b 10.ogg", "solto.mp3"}));
        QCOMPARE(x.missing, 1);
        QVERIFY(x.entries[1].missing);
        QCOMPARE(x.rejected, QStringList{d + QStringLiteral("/doc.pdf")});
        for (const auto &e : x.entries)
            QCOMPARE(e.addedBy, QString("drop"));
    }

    void invalidBrpl()
    {
        QTemporaryDir tmp;
        QFile f(tmp.filePath(QStringLiteral("x.brpl")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ isto não é json");
        f.close();
        PlaylistLoad out;
        QVERIFY(!loadPlaylistEntries(f.fileName(), out));
        QCOMPARE(out.warnings.size(), 1);
    }
};

QTEST_GUILESS_MAIN(TestPlaylistIO)
#include "tst_playlistio.moc"
