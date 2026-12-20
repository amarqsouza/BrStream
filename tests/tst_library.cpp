// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Banco e biblioteca (seção 6): migrações, faixas, categorias, análise vs.
// pontos editados, histórico/CSV, fila salva (recuperação), estado e vinhetas.
#include <QtTest>

#include <QFile>
#include <QSqlQuery>
#include <QTemporaryDir>

#include "app/MediaProvider.h"
#include "library/Database.h"
#include "library/Library.h"

using namespace brs;

class TestLibrary : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;

    TrackRecord makeTrack(const QString &name, const QString &artist)
    {
        TrackRecord t;
        t.path = m_dir.filePath(name + QStringLiteral(".wav"));
        QFile f(t.path);
        f.open(QIODevice::WriteOnly);
        f.write("x");
        t.title = name;
        t.artist = artist;
        t.durationMs = 180000;
        return t;
    }

private Q_SLOTS:
    void migrationsAreIdempotent()
    {
        const QString path = m_dir.filePath(QStringLiteral("a.db"));
        {
            Database db;
            QString err;
            QVERIFY2(db.openSqlite(path, &err), qPrintable(err));
            QCOMPARE(db.schemaVersion(), Database::latestVersion());
            Library lib(db);
            QVERIFY(lib.categoryByName(QStringLiteral("Avulsas")).has_value());
        }
        Database db;
        QVERIFY(db.openSqlite(path));
        QCOMPARE(db.schemaVersion(), Database::latestVersion());
        Library lib(db);
        int avulsas = 0;
        for (const auto &c : lib.categories())
            avulsas += c.name == QLatin1String("Avulsas");
        QCOMPARE(avulsas, 1); // a migração não rodou de novo
    }

    void tracksAndCategories()
    {
        Database db;
        QVERIFY(db.openSqlite(m_dir.filePath(QStringLiteral("b.db"))));
        Library lib(db);
        TrackRecord a = makeTrack(QStringLiteral("Asa Branca"), QStringLiteral("Luiz Gonzaga"));
        TrackRecord b = makeTrack(QStringLiteral("Garota de Ipanema"), QStringLiteral("Tom Jobim"));
        QVERIFY(lib.addOrUpdateTrack(a) > 0);
        QVERIFY(lib.addOrUpdateTrack(b) > 0);
        // Mesmo caminho = mesma faixa.
        TrackRecord again = a;
        again.title = QStringLiteral("Asa Branca (ao vivo)");
        QCOMPARE(lib.addOrUpdateTrack(again), a.id);
        QCOMPARE(lib.trackCount(), 2);
        QCOMPARE(lib.trackById(a.id)->title, QString("Asa Branca (ao vivo)"));

        QCOMPARE(int(lib.search(QStringLiteral("jobim")).size()), 1);
        QCOMPARE(int(lib.search(QStringLiteral("ipanema tom")).size()), 1);
        QCOMPARE(int(lib.search(QString()).size()), 2);

        CategoryRecord vinhetas;
        vinhetas.name = QStringLiteral("Vinhetas");
        vinhetas.kind = QStringLiteral("jingle");
        vinhetas.noFade = true;
        QVERIFY(lib.addCategory(vinhetas) > 0);
        CategoryRecord mpb;
        mpb.name = QStringLiteral("MPB");
        lib.addCategory(mpb);
        lib.addToCategory(a.id, mpb.id);
        lib.addToCategory(b.id, mpb.id);
        lib.addToCategory(b.id, vinhetas.id);
        lib.addToCategory(b.id, vinhetas.id); // repetido: ignorado
        QCOMPARE(int(lib.tracksInCategory(mpb.id).size()), 2);
        QCOMPARE(int(lib.search(QString(), vinhetas.id).size()), 1);
        QVERIFY(lib.isNoFade(b.id));
        QVERIFY(!lib.isNoFade(a.id));
        QCOMPARE(lib.kindOf(a.id), QString("music"));
        // Faixa sumida não entra na rotação.
        lib.setMissing(a.id, true);
        QCOMPARE(int(lib.tracksInCategory(mpb.id).size()), 1);
        QCOMPARE(int(lib.tracksInCategory(mpb.id, true).size()), 2);
    }

    // A análise preenche os pontos, mas não passa por cima dos editados à mão.
    void analysisRespectsUserCues()
    {
        Database db;
        QVERIFY(db.openSqlite(m_dir.filePath(QStringLiteral("c.db"))));
        Library lib(db);
        TrackRecord t = makeTrack(QStringLiteral("x"), QString());
        lib.addOrUpdateTrack(t);
        TrackInfo info;
        info.ok = true;
        info.durationMs = 200000;
        info.cueInMs = 800;
        info.cueOutMs = 197000;
        info.loudnessLufs = -12.0f;
        info.peakDb = -0.5f;
        QVERIFY(lib.applyAnalysis(t.id, info));
        auto r = lib.trackById(t.id);
        QCOMPARE(r->cueInMs, int64_t(800));
        QCOMPARE(r->cueOutMs, int64_t(197000));
        QVERIFY(r->analyzed);
        // Normalização: -18 LUFS pedidos (-6 dB), mas o pico limita a -1 dBFS.
        const QueueEntry e = entryFromTrack(*r, false);
        QVERIFY(std::fabs(20.0f * std::log10(e.gain) + 6.0f) < 0.01f);

        QVERIFY(lib.setCuePoints(t.id, 1500, 12000, 190000, 196000));
        info.cueInMs = 10;
        lib.applyAnalysis(t.id, info);
        r = lib.trackById(t.id);
        QCOMPARE(r->cueInMs, int64_t(1500));
        QCOMPARE(r->introMs, int64_t(12000));
        QCOMPARE(r->fadeOutMs, int64_t(190000));
        QVERIFY(r->userCues);
    }

    void historyAndCsv()
    {
        Database db;
        QVERIFY(db.openSqlite(m_dir.filePath(QStringLiteral("d.db"))));
        Library lib(db);
        for (int i = 0; i < 3; ++i) {
            HistoryRecord h;
            h.path = QStringLiteral("/m/%1.mp3").arg(i);
            h.title = QStringLiteral("Faixa, \"%1\"").arg(i);
            h.artist = QStringLiteral("Artista");
            h.startedAt = 1000000 + i * 1000;
            h.source = QStringLiteral("auto");
            h.player = 1;
            QVERIFY(lib.addHistory(h) > 0);
            lib.endHistory(h.id, h.startedAt + 900);
            lib.setHistoryListeners(h.id, 10 + i);
        }
        QCOMPARE(int(lib.history(0, 2000000).size()), 3);
        QCOMPARE(int(lib.recentHistory(1001500).size()), 1);
        const QString csv = m_dir.filePath(QStringLiteral("h.csv"));
        QVERIFY(lib.exportHistoryCsv(csv, 0, 2000000));
        QFile f(csv);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(f.readAll());
        QCOMPARE(text.count(QLatin1Char('\n')), 4);
        QVERIFY(text.contains(QStringLiteral("\"Faixa, \"\"0\"\"\"")));
        QVERIFY(text.contains(QStringLiteral(",12\n")));
    }

    // Recuperação após queda: a fila e o estado dos players voltam iguais.
    void queueAndStatePersistence()
    {
        const QString path = m_dir.filePath(QStringLiteral("e.db"));
        {
            Database db;
            QVERIFY(db.openSqlite(path));
            Library lib(db);
            std::vector<QueueEntry> q;
            QueueEntry sep;
            sep.kind = QueueEntry::Kind::Separator;
            sep.title = QStringLiteral("12:00 — Hora certa");
            sep.scheduled = QTime(12, 0);
            q.push_back(sep);
            QueueEntry a;
            a.path = makeTrack(QStringLiteral("q1"), QString()).path;
            a.title = QStringLiteral("Primeira");
            a.cueInMs = 1200;
            a.fadeOutMs = 170000;
            a.locked = true;
            a.trackId = 42;
            q.push_back(a);
            QueueEntry loopCopy = a;
            loopCopy.addedBy = QStringLiteral("loop");
            q.push_back(loopCopy);
            QVERIFY(lib.saveQueue(1, q));
            PlayerStateRecord st;
            st.player = 1;
            st.output = QStringLiteral("monitor:usb-1");
            st.loopMode = 2;
            st.onQueueEnd = 1;
            st.stopOtherOnStart = true;
            st.duckDb = -6.0;
            st.fader = 0.7;
            st.currentPosMs = 61000;
            QVERIFY(lib.savePlayerState(st));
            lib.setSetting(QStringLiteral("crossfade_ms"), 4000);
        }
        Database db;
        QVERIFY(db.openSqlite(path));
        Library lib(db);
        const auto q = lib.loadQueue(1);
        QCOMPARE(int(q.size()), 2); // a cópia de loop não é salva
        QVERIFY(q[0].isSeparator());
        QCOMPARE(q[0].scheduled, QTime(12, 0));
        QCOMPARE(q[1].title, QString("Primeira"));
        QCOMPARE(q[1].cueInMs, int64_t(1200));
        QCOMPARE(q[1].fadeOutMs, int64_t(170000));
        QCOMPARE(q[1].trackId, int64_t(42));
        QVERIFY(q[1].locked);
        QVERIFY(!q[1].missing);
        QVERIFY(lib.loadQueue(0).empty());
        const auto st = lib.playerState(1);
        QVERIFY(st.has_value());
        QCOMPARE(st->output, QString("monitor:usb-1"));
        QCOMPARE(st->loopMode, 2);
        QVERIFY(st->stopOtherOnStart);
        QCOMPARE(*st->duckDb, -6.0);
        QCOMPARE(st->currentPosMs, int64_t(61000));
        QCOMPARE(lib.setting(QStringLiteral("crossfade_ms")).toInt(), 4000);
        QCOMPARE(lib.setting(QStringLiteral("nao_existe"), 7).toInt(), 7);
    }

    void sfxBoard()
    {
        Database db;
        QVERIFY(db.openSqlite(m_dir.filePath(QStringLiteral("f.db"))));
        Library lib(db);
        std::vector<SfxPageRecord> pages(2);
        pages[0].id = -1;
        pages[0].name = QStringLiteral("Vinhetas");
        pages[1].id = -2;
        pages[1].position = 1;
        pages[1].name = QStringLiteral("Efeitos");
        pages[1].rows = 2;
        pages[1].cols = 2;
        std::vector<SfxButtonRecord> buttons(2);
        buttons[0].page = -1;
        buttons[0].slot = 0;
        buttons[0].label = QStringLiteral("Abertura");
        buttons[0].icon = QStringLiteral("microphone");
        buttons[0].path = QStringLiteral("/sfx/abertura.wav");
        buttons[0].duckMusic = true;
        buttons[1].page = -2;
        buttons[1].slot = 3;
        buttons[1].label = QStringLiteral("Aplausos");
        buttons[1].loop = true;
        QVERIFY(lib.saveSfxBoard(pages, buttons));
        const auto p = lib.sfxPages();
        const auto b = lib.sfxButtons();
        QCOMPARE(int(p.size()), 2);
        QCOMPARE(int(b.size()), 2);
        QCOMPARE(b[0].page, p[0].id);
        QCOMPARE(b[1].page, p[1].id);
        QVERIFY(b[0].duckMusic);
        QVERIFY(b[1].loop);
        QCOMPARE(p[1].rows, 2);
        // Salvar de novo substitui tudo.
        auto p2 = p;
        auto b2 = std::vector<SfxButtonRecord>{b[0]};
        QVERIFY(lib.saveSfxBoard(p2, b2));
        QCOMPARE(int(lib.sfxButtons().size()), 1);
    }
};

QTEST_GUILESS_MAIN(TestLibrary)
#include "tst_library.moc"
