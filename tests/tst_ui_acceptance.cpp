// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Aceite da Fase 1 com a interface (seção 16): arrastar e soltar, playlists,
// reordenação, quadro de vinhetas, idiomas, saídas, BG, crossfader, mic,
// cabeçalho e recuperação após queda. Roda sem tela (QT_QPA_PLATFORM=offscreen).
#include <QtTest>

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QGroupBox>
#include <QInputDialog>
#include <QFile>
#include <QJsonDocument>
#include <QHeaderView>
#include <QLabel>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QStyleOptionComboBox>
#include <QThread>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QSlider>
#include <QTableWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QScreen>
#include <QTimer>
#include <QUrl>

#include "UiRig.h"
#include "automation/PlaylistIO.h"
#include "decode/TrackStream.h"
#include "ui/DspPanel.h"
#include "ui/AgendaPanel.h"
#include "ui/ClockwheelPanel.h"
#include "ui/CodeEditor.h"
#include "ui/ScriptsPanel.h"
#include "app/ScriptHost.h"
#include "app/Languages.h"
#include "ui/EncodersPanel.h"
#include "ui/StreamDialog.h"
#include "ui/HeaderBar.h"
#include "app/SfxBoard.h"
#include "ui/IconGallery.h"
#include "ui/MixerPanel.h"
#include "ui/PlayerPanel.h"
#include "ui/QueueModel.h"
#include "ui/QueueView.h"
#include "ui/SfxButtonEditor.h"
#include "ui/SfxPanel.h"
#include "ui/VoiceFxPanel.h"
#include "ui/WaveformView.h"
#include "ui/LibraryPanel.h"
#include "ui/SettingsDialog.h"

using namespace brs;
using namespace brs::test;

namespace {

// Solta `md` na fila do player, antes da linha `row` (como o Dolphin faria).
void dropOnQueue(QueueView *view, QMimeData *md, int row, Qt::KeyboardModifiers mods = Qt::NoModifier)
{
    QAbstractItemModel *m = view->model();
    QPoint pos;
    if (row < m->rowCount()) {
        const QRect r = view->visualRect(m->index(row, 0));
        view->scrollTo(m->index(row, 0));
        const QRect r2 = view->visualRect(m->index(row, 0));
        pos = QPoint(r2.center().x(), r2.top() + 2);
        (void)r;
    } else {
        pos = QPoint(10, view->viewport()->height() - 3);
    }
    QDragEnterEvent enter(pos, Qt::CopyAction | Qt::MoveAction, md, Qt::LeftButton, mods);
    QApplication::sendEvent(view->viewport(), &enter);
    QDragMoveEvent move(pos, Qt::CopyAction | Qt::MoveAction, md, Qt::LeftButton, mods);
    QApplication::sendEvent(view->viewport(), &move);
    QDropEvent drop(pos, Qt::CopyAction | Qt::MoveAction, md, Qt::LeftButton, mods);
    QApplication::sendEvent(view->viewport(), &drop);
}

QStringList queueNames(Station &s, int p)
{
    QStringList out;
    for (const auto &e : s.player(p).entries())
        out << (e.isSeparator() ? QStringLiteral("|") + e.title : QFileInfo(e.path).fileName());
    return out;
}

// Mede o maior intervalo entre "ticks" de 10 ms: a interface está respondendo?
struct Responsiveness {
    QTimer timer;
    QElapsedTimer clock;
    qint64 last = 0, maxGap = 0;
    Responsiveness()
    {
        timer.setInterval(10);
        QObject::connect(&timer, &QTimer::timeout, [this] {
            const qint64 now = clock.elapsed();
            maxGap = std::max(maxGap, now - last);
            last = now;
        });
        clock.start();
        timer.start();
    }
};

} // namespace

class TestUiAcceptance : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { TrackStream::setPollIntervalMicros(2000); }

    // Seção 8: 50 arquivos e 2 pastas do Dolphin no meio da fila, tocando.
    void dropFilesAndFolders()
    {
        UiRig rig;
        Station &s = *rig.station;
        for (int i = 0; i < 8; ++i)
            s.dropOnQueue(0, {rig.wav(QStringLiteral("base/%1.wav").arg(i), 300 + i * 20, 3000)}, -1);
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying(); }));
        QList<QUrl> urls;
        QStringList expected;
        for (int i = 0; i < 50; ++i) {
            const QString f = rig.wav(QStringLiteral("solto/f%1.wav").arg(i, 2, 10, QLatin1Char('0')), 500, 500);
            urls << QUrl::fromLocalFile(f);
            expected << QFileInfo(f).fileName();
        }
        for (const char *folder : {"pastaA", "pastaB"}) {
            for (int i : {10, 2, 1})
                rig.wav(QStringLiteral("%1/faixa %2.wav").arg(QLatin1String(folder)).arg(i), 600, 500);
            urls << QUrl::fromLocalFile(rig.dir.filePath(QLatin1String(folder)));
            expected << QStringLiteral("faixa 1.wav") << QStringLiteral("faixa 2.wav") << QStringLiteral("faixa 10.wav");
        }
        PlayerPanel *panel = rig.window->playerPanel(0);
        const QStringList before = queueNames(s, 0);
        const uint64_t underruns = s.snapshot().underruns;
        Responsiveness resp;
        auto *md = new QMimeData;
        md->setUrls(urls);
        // Linha 4 do modelo = posição 3 da fila (a linha 0 é a faixa no ar).
        dropOnQueue(panel->queueView(), md, 4);
        delete md;
        QVERIFY2(panel->queueModel()->lastDropMs() < 100, qPrintable(QString::number(panel->queueModel()->lastDropMs())));
        const QStringList after = queueNames(s, 0);
        QCOMPARE(after.size(), before.size() + 56);
        QCOMPARE(after.mid(3, 56), expected);         // na ordem recebida, no ponto do drop
        QCOMPARE(after.mid(0, 3), before.mid(0, 3));   // o que vinha antes ficou
        // A análise segue em segundo plano sem travar a interface nem o ar.
        rig.wait(1500);
        QVERIFY2(resp.maxGap < 100, qPrintable(QString::number(resp.maxGap)));
        QCOMPARE(s.snapshot().underruns, underruns);
        QVERIFY(s.player(0).isPlaying());
        QVERIFY(rig.waitFor([&] { return s.importer().pending() == 0; }, 30000));
        QVERIFY(s.library().trackByPath(rig.dir.filePath(QStringLiteral("solto/f00.wav"))).has_value());
    }

    // Aceite das playlists no drop: um .m3u8 de 500 faixas e um .brpl no meio da fila.
    void dropBigPlaylists()
    {
        UiRig rig;
        Station &s = *rig.station;
        for (int i = 0; i < 4; ++i)
            s.dropOnQueue(0, {rig.wav(QStringLiteral("base/%1.wav").arg(i), 300, 4000)}, -1);
        s.setPlayerOutput(0, QStringLiteral("stream"), true);
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying(); }));
        const QString one = rig.wav(QStringLiteral("big/x.wav"), 500, 300);
        QString m3u = QStringLiteral("#EXTM3U\n");
        for (int i = 0; i < 500; ++i) {
            const QString f = rig.dir.filePath(QStringLiteral("big/t%1.wav").arg(i, 3, 10, QLatin1Char('0')));
            QFile::copy(one, f);
            m3u += QStringLiteral("#EXTINF:1,Artista - Faixa %1\nt%2.wav\n").arg(i).arg(i, 3, 10, QLatin1Char('0'));
        }
        QFile f(rig.dir.filePath(QStringLiteral("big/grande.m3u8")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(m3u.toUtf8());
        f.close();
        std::vector<QueueEntry> prog;
        QueueEntry sep;
        sep.kind = QueueEntry::Kind::Separator;
        sep.title = QStringLiteral("12:00 — Hora certa");
        sep.scheduled = QTime(12, 0);
        prog.push_back(sep);
        QueueEntry e;
        e.path = rig.dir.filePath(QStringLiteral("big/t001.wav"));
        e.title = QStringLiteral("Com cue");
        e.cueInMs = 77;
        e.fadeOutMs = 250;
        prog.push_back(e);
        PlayerSettings st;
        st.output = QStringLiteral("main");
        QVERIFY(savePlaylistEntries(rig.dir.filePath(QStringLiteral("big/show.brpl")), prog, st));

        QElapsedTimer t;
        t.start();
        auto *md = new QMimeData;
        md->setUrls({QUrl::fromLocalFile(f.fileName()), QUrl::fromLocalFile(rig.dir.filePath(QStringLiteral("big/show.brpl")))});
        dropOnQueue(rig.window->playerPanel(0)->queueView(), md, 2);
        delete md;
        QVERIFY2(t.elapsed() < 1000, qPrintable(QString::number(t.elapsed())));
        const auto &q = s.player(0).entries();
        QCOMPARE(int(q.size()), 3 + 500 + 2);
        QCOMPARE(q[1].title, QString("Faixa 0"));
        QCOMPARE(q[500].title, QString("Faixa 499"));
        QVERIFY(q[501].isSeparator());
        QCOMPARE(q[502].cueInMs, int64_t(77));
        QCOMPARE(q[502].fadeOutMs, int64_t(250));
        // A saída do player não mudou (as configurações do .brpl não valem num drop).
        QCOMPARE(s.playerConfig(0).output, QString("stream"));
        QVERIFY(s.player(0).isPlaying());
        s.importer().cancelAll();
    }

    // Aceite da reordenação pela interface (fila de 200, posição 3 → 150, 5 juntas, Ctrl+Z).
    void reorderWithDragAndKeys()
    {
        UiRig rig;
        Station &s = *rig.station;
        std::vector<QueueEntry> items;
        for (int i = 0; i < 201; ++i) {
            QueueEntry e;
            e.title = QStringLiteral("F%1").arg(i);
            e.durationMs = 180000;
            e.decoder = constTrack(0.1f, 180000);
            items.push_back(e);
        }
        s.player(0).insertMany(0, items);
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying(); }));
        PlayerPanel *panel = rig.window->playerPanel(0);
        QueueView *view = panel->queueView();
        QueueModel *model = panel->queueModel();
        QCOMPARE(model->rowCount(), 201); // linha 0 = no ar + 200 na fila
        const QStringList before = [&] {
            QStringList l;
            for (const auto &e : s.player(0).entries())
                l << e.title;
            return l;
        }();
        // A faixa no ar não pode ser arrastada.
        QVERIFY(!(model->flags(model->index(0, 0)) & Qt::ItemIsDragEnabled));
        // Arrasta a da posição 3 (linha 4) para a 150 (soltura antes da linha 152).
        view->selectIds({s.player(0).entries()[3].id});
        auto *md = model->mimeData(view->selectionModel()->selectedIndexes());
        dropOnQueue(view, md, 152);
        delete md;
        QCOMPARE(s.player(0).entries()[150].title, before[3]);
        // Cinco selecionadas juntas (Ctrl+clique) para o fim, pelo teclado.
        std::vector<uint64_t> five;
        for (int i : {10, 11, 40, 41, 90})
            five.push_back(s.player(0).entries()[size_t(i)].id);
        view->selectIds(five);
        QTest::keyClick(view, Qt::Key_End, Qt::AltModifier);
        const auto &q = s.player(0).entries();
        for (int k = 0; k < 5; ++k)
            QCOMPARE(q[q.size() - 5 + size_t(k)].id, five[size_t(k)]);
        QTest::keyClick(view, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(q[q.size() - 6].id, five[0]);
        // Desfaz tudo com Ctrl+Z.
        QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
        QStringList now;
        for (const auto &e : s.player(0).entries())
            now << e.title;
        QCOMPARE(now, before);
        // A prévia da hora durante o arrasto não muda a fila.
        model->setDragPreview({s.player(0).entries()[0].id}, 100);
        QVERIFY(model->data(model->index(100, QueueModel::ColStart), Qt::DisplayRole).toString() != QString());
        model->clearDragPreview();
        QCOMPARE(now.size(), 200);
        QVERIFY(s.player(0).isPlaying());
    }

    // Entre filas: arrastar move, Ctrl+arrastar copia.
    void betweenQueues()
    {
        UiRig rig;
        Station &s = *rig.station;
        for (int i = 0; i < 3; ++i)
            s.dropOnQueue(0, {rig.wav(QStringLiteral("q/%1.wav").arg(i))}, -1);
        QueueView *v0 = rig.window->playerPanel(0)->queueView();
        QueueView *v1 = rig.window->playerPanel(1)->queueView();
        v0->selectIds({s.player(0).entries()[1].id});
        auto *md = rig.window->playerPanel(0)->queueModel()->mimeData(v0->selectionModel()->selectedIndexes());
        dropOnQueue(v1, md, 0);
        QCOMPARE(s.player(0).entries().size(), size_t(2));
        QCOMPARE(s.player(1).entries().size(), size_t(1));
        v0->selectIds({s.player(0).entries()[0].id});
        auto *md2 = rig.window->playerPanel(0)->queueModel()->mimeData(v0->selectionModel()->selectedIndexes());
        dropOnQueue(v1, md2, 0, Qt::ControlModifier);
        QCOMPARE(s.player(0).entries().size(), size_t(2)); // copiou
        QCOMPARE(s.player(1).entries().size(), size_t(2));
        delete md;
        delete md2;
    }

    // Aceite do quadro de vinhetas: 12 botões pelo modo de edição, salvar, tocar
    // 3 seguidas e 2 juntas com a música intacta; Cancelar volta como estava.
    void sfxBoardEditAndPlay()
    {
        UiRig rig;
        Station &s = *rig.station;
        s.dropOnQueue(0, {rig.wav(QStringLiteral("musica.wav"), 300, 20000)}, -1);
        s.dropOnQueue(0, {rig.wav(QStringLiteral("musica2.wav"), 300, 20000)}, -1);
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying(); }));
        SfxPanel *board = rig.window->sfx();
        QTest::mouseClick(board->gearButton(), Qt::LeftButton);
        QVERIFY(board->editing());
        SfxButtonEditor *ed = board->editor();
        for (int i = 0; i < 12; ++i) {
            board->activate(i); // no modo de edição, clicar abre o editor
            ed->gallery()->setCurrentRow(i % ed->gallery()->count());
            Q_EMIT ed->gallery()->itemClicked(ed->gallery()->currentItem());
            ed->setFile(rig.wav(QStringLiteral("sfx/v%1.wav").arg(i), 800 + i * 40, 700, 0.2f));
            QTest::keyClicks(ed->labelEdit(), QStringLiteral("x"));
        }
        QCOMPARE(board->buttonAt(11).label, QString("v11x"));
        QVERIFY(icons::isGalleryName(board->buttonAt(3).icon));
        board->saveEdit();
        QVERIFY(!board->editing());
        QVERIFY(s.sfx().waitPreloaded(5000));
        QCOMPARE(int(s.library().sfxButtons().size()), 12);

        const size_t queueBefore = s.player(0).entries().size();
        const uint64_t underruns = s.snapshot().underruns;
        // Três seguidas pelas teclas 1, 2, 3 e duas juntas.
        rig.window->activateWindow();
        for (int k : {Qt::Key_1, Qt::Key_2, Qt::Key_3}) {
            QTest::keyClick(rig.window.get(), Qt::Key(k));
            rig.wait(60);
        }
        rig.wait(900);
        board->activate(4);
        board->activate(5);
        QVERIFY(rig.waitFor([&] { return s.sfx().isPlaying(0, 4) && s.sfx().isPlaying(0, 5); }, 2000));
        rig.wait(1000);
        QCOMPARE(s.player(0).entries().size(), queueBefore); // a fila não mudou
        QVERIFY(s.player(0).isPlaying());                     // a música não parou
        QCOMPARE(s.snapshot().underruns, underruns);

        // Cancelar descarta tudo desde a engrenagem.
        const SfxButton keep = board->buttonAt(0);
        board->beginEdit();
        board->swapButtons(0, 1);
        board->setGrid(2, 2);
        board->cancelEdit();
        QCOMPARE(board->buttonAt(0).label, keep.label);
        QCOMPARE(s.sfx().pages()[0].rows, 3);
        // Fora do modo de edição, soltar arquivo num botão é recusado.
        QVERIFY(!board->editing());
    }

    // Aceite dos idiomas: um .ts novo na pasta do usuário com o programa aberto.
    void languagesHotSwap()
    {
        UiRig rig;
        const QString userDir = rig.station->languages().userDir();
        QDir().mkpath(userDir);
        QFile ts(userDir + QStringLiteral("/brstream_pt_BR.ts"));
        QVERIFY(ts.open(QIODevice::WriteOnly));
        ts.write(R"(<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE TS><TS version="2.1" language="pt_BR">
<context><name>brs::HeaderBar</name>
<message><source>OFF</source><translation>DESLIGADO</translation></message>
<message><source>ON AIR</source><translation>NO AR</translation></message></context>
<context><name>brs::PlayerPanel</name>
<message><source>Play</source><translation>Tocar</translation></message></context>
<context><name>brs::MainWindow</name>
<message><source>Languages</source><translation>Idiomas</translation></message></context>
</TS>
)");
        ts.close();
        QFile broken(userDir + QStringLiteral("/brstream_xx.ts"));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("<TS><context><message>");
        broken.close();

        rig.window->rebuildLanguagesMenu();
        QAction *pt = nullptr, *bad = nullptr;
        for (QAction *a : rig.window->languagesMenu()->actions()) {
            if (a->data().toString() == QLatin1String("pt_BR"))
                pt = a;
            if (a->data().toString() == QLatin1String("xx"))
                bad = a;
        }
        QVERIFY(pt);
        QVERIFY(pt->text().startsWith(QStringLiteral("Português (Brasil) (")));
        QVERIFY(pt->text().contains(QLatin1Char('%')));
        QVERIFY(bad && !bad->isEnabled() && !bad->toolTip().isEmpty());
        const uint64_t cycles = rig.station->engine().cycles();
        pt->trigger();
        rig.wait(100);
        QCOMPARE(rig.window->header()->statusLabel()->text(), QString("DESLIGADO"));
        QCOMPARE(rig.window->languagesMenu()->title(), QString("Languages / Idiomas"));
        QVERIFY(rig.station->engine().cycles() > cycles); // o áudio não parou
        QCOMPARE(rig.station->settings().value(QStringLiteral("general/language")).toString(), QString("pt_BR"));
        rig.station->languages().apply(QStringLiteral("en"));
    }

    // O pt-BR que vem com o programa: completo e aplicado na hora em toda a interface.
    void shippedPortuguese()
    {
        UiRig rig;
        rig.station->languages().apply(QStringLiteral("en"));
        LanguageManager mgr({qEnvironmentVariable("BRS_SOURCE_DIR") + QStringLiteral("/locales")}, rig.dir.filePath(QStringLiteral("u")));
        LanguageInfo pt;
        for (const auto &l : mgr.scan())
            if (l.code == QLatin1String("pt_BR"))
                pt = l;
        QCOMPARE(pt.percent, 100);
        QString err;
        QVERIFY2(mgr.apply(QStringLiteral("pt_BR"), &err), qPrintable(err));
        rig.wait(100);
        PlayerPanel *p1 = rig.window->playerPanel(0);
        QCOMPARE(p1->playButton()->toolTip(), QString("Tocar"));
        QCOMPARE(p1->playButton()->accessibleName(), QString("Tocar"));
        QCOMPARE(p1->queueModel()->headerData(QueueModel::ColTitle, Qt::Horizontal, Qt::DisplayRole).toString(),
                 QString("Título"));
        QCOMPARE(p1->outputSelector()->band()->text(), QString("NO AR"));
        QCOMPARE(rig.window->languagesMenu()->title(), QString("Languages / Idiomas"));
        QCOMPARE(QCoreApplication::translate("brs::QueueView", "%n item(s)", nullptr, 3), QString("3 itens"));
        mgr.apply(QStringLiteral("en"));
        rig.wait(50);
        QCOMPARE(p1->playButton()->toolTip(), QString("Play"));
    }

    // O watchdog reinicia um motor parado, mas não quando foi o programa inteiro que parou
    // (janela sendo montada, volta da suspensão).
    void watchdogNeedsARealStall()
    {
        UiRig rig;
        Station &s = *rig.station;
        auto *backend = static_cast<NullBackend *>(s.backend());
        rig.wait(300);
        backend->setStalled(true);
        rig.wait(100); // o vigia vê o último ciclo: daqui em diante, nada mudou no motor
        QThread::msleep(2400);
        rig.wait(300);
        backend->setStalled(false);
        rig.wait(300);
        QCOMPARE(s.watchdogRestarts(), 0);
        backend->setStalled(true);
        QVERIFY(rig.waitFor([&] { return s.watchdogRestarts() > 0; }, 4000));
        backend->setStalled(false);
    }

    // Abrir as Configurações e clicar em OK com a placa desligada trocava a placa escolhida.
    void settingsKeepTheUnpluggedCard()
    {
        UiRig rig;
        Station &s = *rig.station;
        auto *backend = static_cast<NullBackend *>(s.backend());
        const AudioDevice onboard{QStringLiteral("onboard"), QStringLiteral("Placa onboard"), {}};
        backend->setFakeDevices({onboard, AudioDevice{QStringLiteral("usb"), QStringLiteral("Mesa USB"), {}}});
        rig.wait(50);
        s.setMainDevice(QStringLiteral("usb"));
        s.setMonitorDevice(QStringLiteral("usb"));
        backend->setFakeDevices({onboard});
        rig.wait(50);
        SettingsDialog dlg(s);
        auto *buttons = dlg.findChild<QDialogButtonBox *>();
        QVERIFY(buttons);
        buttons->button(QDialogButtonBox::Ok)->click(); // é o clique que grava, não o accept()
        QCOMPARE(s.mainDevice(), QStringLiteral("usb"));
        QCOMPARE(s.monitorDevice(), QStringLiteral("usb"));
    }

    // Placa principal desligada: muda, com aviso, sem passar para outra; volta sozinha.
    void mainCardUnpluggedAndBack()
    {
        UiRig rig;
        Station &s = *rig.station;
        auto *backend = static_cast<NullBackend *>(s.backend());
        QStringList messages;
        connect(&s, &Station::message, this, [&](const QString &level, const QString &text) { messages << level + QLatin1Char(':') + text; });
        const AudioDevice onboard{QStringLiteral("onboard"), QStringLiteral("Placa onboard"), {}};
        const AudioDevice usb{QStringLiteral("usb"), QStringLiteral("Mesa USB"), {}};
        backend->setFakeDevices({onboard, usb});
        rig.wait(50);
        s.setMainDevice(QStringLiteral("usb"));
        QCOMPARE(backend->mainDevice(), QStringLiteral("usb"));
        backend->setFakeDevices({onboard});
        rig.wait(50);
        QCOMPARE(backend->mainDevice(), QString());
        QVERIFY(s.mainDeviceMissing());
        QCOMPARE(messages.filter(QStringLiteral("warning:")).filter(QStringLiteral("Main card \"usb\"")).size(), 1);
        backend->setFakeDevices({onboard}); // outra mudança qualquer não repete o aviso
        rig.wait(50);
        QCOMPARE(messages.filter(QStringLiteral("Main card")).size(), 1);
        s.announceMissingDevices(); // o que a janela pede ao abrir
        QCOMPARE(messages.filter(QStringLiteral("Main card")).size(), 2);
        backend->setFakeDevices({onboard, usb});
        rig.wait(50);
        QCOMPARE(backend->mainDevice(), QStringLiteral("usb"));
        QVERIFY(!s.mainDeviceMissing());
        QCOMPARE(messages.filter(QStringLiteral("info:")).filter(QStringLiteral("Main card \"usb\"")).size(), 1);
        // "Primeira disponível" nunca está ausente.
        s.setMainDevice(QString());
        QCOMPARE(backend->mainDevice(), QStringLiteral("onboard"));
        QVERIFY(!s.mainDeviceMissing());
    }

    // Sim, Não e Cancelar no idioma do BrStream, e não no do Qt ou do sistema.
    void standardButtonsFollowTheLanguage()
    {
        UiRig rig;
        LanguageManager mgr({qEnvironmentVariable("BRS_SOURCE_DIR") + QStringLiteral("/locales")}, rig.dir.filePath(QStringLiteral("u")));
        QSet<QString> yes;
        for (const LanguageInfo &l : mgr.scan()) {
            QVERIFY(mgr.apply(l.code));
            QMessageBox box(QMessageBox::Question, QString(), QStringLiteral("?"),
                            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel | QMessageBox::Save | QMessageBox::Ok, rig.window.get());
            box.show();
            const auto text = [&](QMessageBox::StandardButton b) { return box.button(b)->text(); };
            const auto want = [](const char *src) { return QCoreApplication::translate("brs::StandardButtons", src); };
            QTRY_COMPARE(text(QMessageBox::Yes), want("&Yes")); // a troca de idioma chega pela fila de eventos
            QCOMPARE(text(QMessageBox::No), want("&No"));
            QCOMPARE(text(QMessageBox::Cancel), want("Cancel"));
            QCOMPARE(text(QMessageBox::Save), want("Save"));
            QVERIFY2(l.code == QLatin1String("en") || text(QMessageBox::Yes) != QLatin1String("&Yes"), qPrintable(l.code));
            for (const auto b : {QMessageBox::Yes, QMessageBox::Cancel, QMessageBox::Save})
                QVERIFY2(box.button(b)->width() >= box.button(b)->fontMetrics().horizontalAdvance(text(b).remove(QLatin1Char('&'))),
                         qPrintable(l.code + QLatin1Char(' ') + text(b)));
            yes.insert(text(QMessageBox::Yes));
        }
        QVERIFY(yes.size() >= 9); // idiomas diferentes, textos diferentes
        // Com a janela aberta, a troca também vale.
        QVERIFY(mgr.apply(QStringLiteral("pt_BR")));
        QDialogButtonBox open(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        open.show();
        QCOMPARE(open.button(QDialogButtonBox::Cancel)->text(), QStringLiteral("Cancelar"));
        QVERIFY(mgr.apply(QStringLiteral("de")));
        QTRY_COMPARE(open.button(QDialogButtonBox::Cancel)->text(), QStringLiteral("Abbrechen"));
        mgr.apply(QStringLiteral("en"));
    }

    // Uma "/" no nome do preset de DSP não pode virar pasta.
    void dspPresetNameWithSlash()
    {
        UiRig rig(false);
        Station &s = *rig.station;
        DspParams p = s.dspParams();
        p.eqOn = !p.eqOn;
        s.setDspParams(p);
        QString err;
        QVERIFY2(s.saveDspPreset(QStringLiteral("Rock/Pop"), &err), qPrintable(err));
        QVERIFY(s.dspPresetNames().contains(QStringLiteral("Rock_Pop")));
        p.eqOn = !p.eqOn;
        s.setDspParams(p);
        QVERIFY(s.loadDspPreset(QStringLiteral("Rock_Pop")));
        QCOMPARE(s.dspParams().eqOn, !p.eqOn);
        QVERIFY(s.deleteDspPreset(QStringLiteral("Rock_Pop")));
    }

    // O nome comprido de uma placa não pode tomar o lugar da faixa "NO AR".
    void longCardNameKeepsTheBand()
    {
        UiRig rig;
        rig.window->resize(1366, 768);
        rig.wait(50);
        OutputSelector *o = rig.window->playerPanel(0)->outputSelector();
        const int before = o->band()->width();
        static_cast<NullBackend *>(rig.station->backend())
            ->setFakeDevices({AudioDevice{QStringLiteral("onboard"), QStringLiteral("onboard"), {}},
                              AudioDevice{QStringLiteral("GA106 High Definition Audio Controller Estéreo digital (HDMI)"),
                                          QStringLiteral("GA106 High Definition Audio Controller Estéreo digital (HDMI)"), {}}});
        rig.wait(100);
        QVERIFY(o->combo()->count() >= 4);
        QVERIFY2(o->band()->width() >= before - 2,
                 qPrintable(QStringLiteral("faixa: %1 px antes, %2 px depois").arg(before).arg(o->band()->width())));
    }

    // Com o Shift, o sistema propõe mover. Aceitar "mover" deixa o gerenciador de arquivos
    // livre para apagar o original: a resposta é sempre copiar.
    void shiftDropIsStillACopy()
    {
        UiRig rig;
        QMimeData md;
        md.setUrls({QUrl::fromLocalFile(rig.wav(QStringLiteral("shift.wav")))});
        for (QWidget *w : {static_cast<QWidget *>(rig.window->playerPanel(0)), static_cast<QWidget *>(rig.window->library())}) {
            QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction | Qt::MoveAction, &md, Qt::LeftButton, Qt::ShiftModifier);
            QApplication::sendEvent(w, &enter);
            QVERIFY(enter.isAccepted());
            QDropEvent drop(QPointF(5, 5), Qt::CopyAction | Qt::MoveAction, &md, Qt::LeftButton, Qt::ShiftModifier);
            QCOMPARE(drop.proposedAction(), Qt::MoveAction);
            QApplication::sendEvent(w, &drop);
            QVERIFY(drop.isAccepted());
            QCOMPARE(drop.dropAction(), Qt::CopyAction);
        }
    }

    // Importar muitas músicas não pode segurar a interface.
    void bigImportKeepsTheUiAlive()
    {
        UiRig rig;
        QStringList files;
        for (int i = 0; i < 400; ++i)
            files << rig.wav(QStringLiteral("imp/%1.wav").arg(i, 3, 10, QLatin1Char('0')), 300 + i, 300);
        rig.wait(100);
        Responsiveness ui;
        rig.station->importer().importFiles(files, -1);
        QVERIFY(rig.waitFor([&] { return rig.station->importer().pending() == 0; }, 60000));
        qInfo("importação de 400 faixas: maior pausa da interface %lld ms", (long long)ui.maxGap);
        QVERIFY2(ui.maxGap < 200, qPrintable(QString::number(ui.maxGap)));
    }

    // Aceite das saídas: Player 2 no ar, Player 1 no monitor; placa removida → mudo.
    void outputsAndRemovedCard()
    {
        UiRig rig;
        Station &s = *rig.station;
        auto *backend = static_cast<NullBackend *>(s.backend());
        backend->setFakeDevices({AudioDevice{QStringLiteral("onboard"), QStringLiteral("Placa onboard"), {}},
                                 AudioDevice{QStringLiteral("usb"), QStringLiteral("Fone USB"), {}}});
        s.setMainDevice(QStringLiteral("onboard"));
        rig.wait(50);
        s.dropOnQueue(0, {rig.wav(QStringLiteral("teste.wav"), 440, 30000, 0.5f)}, -1);
        s.dropOnQueue(1, {rig.wav(QStringLiteral("ar.wav"), 660, 30000, 0.1f)}, -1);
        QCOMPARE(s.setPlayerOutput(0, QStringLiteral("monitor:usb")), Station::OutputResult::Applied);
        s.player(0).play();
        s.player(1).play();
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying() && s.player(1).isPlaying(); }));
        rig.wait(400);
        const EngineSnapshot &snap = s.snapshot();
        // No ar só o Player 2 (0,1); o Player 1 (0,5) só no monitor.
        QVERIFY2(snap.buses[kBusStream].peak[0] < 0.15f, qPrintable(QString::number(snap.buses[kBusStream].peak[0])));
        QVERIFY(snap.buses[kBusMain].peak[0] < 0.15f);
        QVERIFY(snap.buses[kBusMonitor0].peak[0] > 0.4f);
        QCOMPARE(rig.window->playerPanel(0)->outputSelector()->band()->text(), QString("MONITOR — usb"));
        // A placa extra some: o Player 1 fica mudo e nunca cai para o ar.
        backend->setFakeDevices({AudioDevice{QStringLiteral("onboard"), QStringLiteral("Placa onboard"), {}}});
        // O VU cai ~20 dB/s: espera a queda antes de medir.
        float leak = 0.0f;
        for (int i = 0; i < 30; ++i) {
            rig.wait(50);
            leak = std::max({leak, s.snapshot().buses[kBusStream].peak[0], s.snapshot().buses[kBusMain].peak[0]});
        }
        QVERIFY2(leak < 0.15f, qPrintable(QString::number(leak))); // nunca vazou para o ar
        QVERIFY(s.snapshot().buses[kBusMonitor0].peak[0] < 0.05f);
        QVERIFY(rig.window->playerPanel(0)->outputSelector()->band()->text().contains(QStringLiteral("disconnected")));
        // Volta a placa: a saída volta.
        backend->setFakeDevices({AudioDevice{QStringLiteral("onboard"), QStringLiteral("Placa onboard"), {}},
                                 AudioDevice{QStringLiteral("usb"), QStringLiteral("Fone USB"), {}}});
        rig.wait(400);
        QVERIFY(s.snapshot().buses[kBusMonitor0].peak[0] > 0.4f);
        // Ir ao ar com o player tocando pede confirmação.
        OutputSelector::confirmHook = [](QWidget *, const QString &, bool *) { return false; };
        QCOMPARE(s.setPlayerOutput(0, QStringLiteral("main_stream")), Station::OutputResult::NeedsConfirmation);
        QCOMPARE(s.playerConfig(0).output, QString("monitor:usb"));
    }

    // Aceite do uso com BG: BG em loop no ar; sequência ouvida no monitor; ao pôr o
    // Player 1 no ar e dar play, o BG sai com fade e nada do monitor vazou.
    void backgroundHandover()
    {
        UiRig rig;
        Station &s = *rig.station;
        auto *backend = static_cast<NullBackend *>(s.backend());
        backend->setFakeDevices({AudioDevice{QStringLiteral("onboard"), QStringLiteral("Placa"), {}},
                                 AudioDevice{QStringLiteral("usb"), QStringLiteral("Fone"), {}}});
        s.setMainDevice(QStringLiteral("onboard"));
        s.dropOnQueue(1, {rig.wav(QStringLiteral("bg.wav"), 220, 2000, 0.1f)}, -1);
        s.setLoopMode(1, LoopMode::Track);
        s.player(1).play();
        s.dropOnQueue(0, {rig.wav(QStringLiteral("seq.wav"), 880, 20000, 0.5f)}, -1);
        s.setPlayerOutput(0, QStringLiteral("monitor:usb"));
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying() && s.player(1).isPlaying(); }));
        float maxStreamWhileMonitor = 0.0f;
        for (int i = 0; i < 30; ++i) {
            rig.wait(50);
            maxStreamWhileMonitor = std::max(maxStreamWhileMonitor, s.snapshot().buses[kBusStream].peak[0]);
        }
        QVERIFY2(maxStreamWhileMonitor < 0.15f, qPrintable(QString::number(maxStreamWhileMonitor)));
        QVERIFY(s.player(1).isPlaying()); // o BG continua em loop
        // Prepara a passagem: ao iniciar o Player 1, encerrar o outro com 1 s de fade.
        s.player(0).stop();
        // Espera o fade de parada terminar: enquanto soa, pôr no ar pede confirmação (correto).
        QVERIFY(rig.waitFor([&] {
            const EngineSnapshot &snap = s.snapshot();
            const DeckState st = snap.decks[0][snap.currentDeck[0]].state;
            return !s.player(0).isPlaying() && st != DeckState::Playing && st != DeckState::Fading;
        }));
        s.setStopOtherOnStart(0, true, 1000);
        QCOMPARE(s.setPlayerOutput(0, QStringLiteral("main_stream")), Station::OutputResult::Applied);
        s.dropOnQueue(0, {rig.wav(QStringLiteral("seq2.wav"), 880, 20000, 0.5f)}, 0);
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return !s.player(1).isPlaying(); }, 4000));
        QVERIFY(s.player(0).isPlaying());
        rig.wait(200);
        QVERIFY(s.snapshot().buses[kBusStream].peak[0] > 0.4f);
    }

    // Crossfader na interface: trava no centro, duplo clique centraliza, faders não se movem.
    void crossfaderUi()
    {
        UiRig rig;
        MixerPanel *mixer = rig.window->mixer();
        QSlider *f1 = rig.window->playerPanel(0)->fader();
        QSlider *f2 = rig.window->playerPanel(1)->fader();
        const int v1 = f1->value(), v2 = f2->value();
        mixer->crossfader()->setValue(20); // dentro dos ±3%: gruda no centro
        QCOMPARE(mixer->crossfader()->value(), 0);
        mixer->crossfader()->setValue(-500);
        QCOMPARE(rig.station->crossfader(), -0.5f);
        rig.wait(200);
        QVERIFY(std::abs(rig.station->snapshot().crossfaderGain[1] - 0.5f) < 0.01f);
        QCOMPARE(f1->value(), v1);
        QCOMPARE(f2->value(), v2);
        QTest::mouseDClick(mixer->crossfader(), Qt::LeftButton);
        QCOMPARE(mixer->crossfader()->value(), 0);
        // Atalhos Ctrl+← / Ctrl+→ / Ctrl+↓.
        rig.window->nudgeCrossfader(-0.1f);
        QVERIFY(std::abs(rig.station->crossfader() + 0.1f) < 1e-4f);
        QCOMPARE(f1->value(), v1);
    }

    // Microfone na interface: abrir/fechar e mexer no ganho não move os faders dos players.
    void micUi()
    {
        UiRig rig;
        VoiceFxPanel *vfx = rig.window->voiceFx();
        QSlider *f1 = rig.window->playerPanel(0)->fader();
        const int v1 = f1->value();
        vfx->micButton()->click();
        QVERIFY(rig.station->micOpen());
        vfx->gainSlider()->setValue(120);
        vfx->fader()->setValue(300);
        rig.wait(400);
        QVERIFY(rig.station->snapshot().duckActive);
        QCOMPARE(f1->value(), v1);
        vfx->micButton()->click();
        QVERIFY(!rig.station->micOpen());
        QCOMPARE(f1->value(), v1);
    }

    // Entrada do microfone: o dropdown lista as entradas (não as placas de saída),
    // liga a escolhida, guarda a escolha, fica mudo se ela sumir e volta sozinho.
    void micInputSelector()
    {
        UiRig rig;
        Station &s = *rig.station;
        auto *backend = static_cast<NullBackend *>(s.backend());
        QStringList messages;
        connect(&s, &Station::message, this, [&](const QString &level, const QString &text) { messages << level + QLatin1Char(':') + text; });
        backend->setFakeDevices({AudioDevice{QStringLiteral("onboard"), QStringLiteral("Placa onboard"), {}},
                                 AudioDevice{QStringLiteral("hdmi"), QStringLiteral("Saída HDMI"), {}}});
        backend->setFakeCaptureDevices({AudioDevice{QStringLiteral("usbmic"), QStringLiteral("Microfone USB"), {}},
                                        AudioDevice{QStringLiteral("linein"), QStringLiteral("Entrada onboard"), {}}});
        rig.wait(50);
        QComboBox *in = rig.window->voiceFx()->inputSelector();
        QStringList items;
        for (int i = 0; i < in->count(); ++i)
            items << in->itemText(i);
        QVERIFY2(items.contains(QStringLiteral("Microfone USB")) && items.contains(QStringLiteral("Entrada onboard")),
                 qPrintable(items.join(QLatin1String(" | "))));
        QVERIFY2(!items.contains(QStringLiteral("Placa onboard")) && !items.contains(QStringLiteral("Saída HDMI")),
                 qPrintable(items.join(QLatin1String(" | "))));
        // Sem escolha guardada: a primeira entrada já fica ligada.
        QCOMPARE(in->currentText(), QString("Microfone USB"));
        QCOMPARE(backend->inputDevice(AudioInput::Mic), QString("usbmic"));
        // Escolher outra entrada liga e guarda.
        const int line = in->findData(QStringLiteral("linein"));
        QVERIFY(line >= 0);
        in->setCurrentIndex(line);
        Q_EMIT in->activated(line);
        QCOMPARE(backend->inputDevice(AudioInput::Mic), QString("linein"));
        QCOMPARE(s.settings().value(QStringLiteral("voicefx/input")).toString(), QString("linein"));
        // A entrada some: o mic fica mudo (não troca para outra) e avisa.
        backend->setFakeCaptureDevices({AudioDevice{QStringLiteral("usbmic"), QStringLiteral("Microfone USB"), {}}});
        rig.wait(50);
        QCOMPARE(backend->inputDevice(AudioInput::Mic), QString());
        QVERIFY(s.inputMissing(AudioInput::Mic));
        QVERIFY2(in->currentText().contains(QStringLiteral("linein")) && in->currentText().contains(QStringLiteral("unplugged")),
                 qPrintable(in->currentText()));
        QVERIFY2(messages.filter(QStringLiteral("warning:")).filter(QStringLiteral("linein")).size() == 1, qPrintable(messages.join('\n')));
        // Volta: liga de novo sozinho.
        backend->setFakeCaptureDevices({AudioDevice{QStringLiteral("usbmic"), QStringLiteral("Microfone USB"), {}},
                                        AudioDevice{QStringLiteral("linein"), QStringLiteral("Entrada onboard"), {}}});
        rig.wait(50);
        QCOMPARE(backend->inputDevice(AudioInput::Mic), QString("linein"));
        QVERIFY(!s.inputMissing(AudioInput::Mic));
        QCOMPARE(in->currentText(), QString("Entrada onboard"));
        QVERIFY2(messages.filter(QStringLiteral("info:")).filter(QStringLiteral("linein")).size() == 1, qPrintable(messages.join('\n')));
        // Ligar à mão: o programa solta a entrada.
        const int manual = in->findData(QString::fromLatin1(Station::kInputManual));
        QVERIFY(manual >= 0);
        in->setCurrentIndex(manual);
        Q_EMIT in->activated(manual);
        QCOMPARE(backend->inputDevice(AudioInput::Mic), QString());
        QCOMPARE(s.settings().value(QStringLiteral("voicefx/input")).toString(), QString("manual"));
        // O seletor de saída do mic continua lá, separado.
        QVERIFY(rig.window->voiceFx()->findChild<OutputSelector *>());

        // Canal Linha (mixer): começa sem ligar nada (à mão no qpwgraph) e, ao
        // escolher, liga a entrada sem mexer no mic.
        QComboBox *lineSel = rig.window->mixer()->lineInputSelector();
        QCOMPARE(lineSel->currentData().toString(), QString::fromLatin1(Station::kInputManual));
        QCOMPARE(backend->inputDevice(AudioInput::Line), QString());
        s.setInputChoice(AudioInput::Mic, QStringLiteral("usbmic"));
        const int li = lineSel->findData(QStringLiteral("linein"));
        QVERIFY(li >= 0);
        lineSel->setCurrentIndex(li);
        Q_EMIT lineSel->activated(li);
        QCOMPARE(backend->inputDevice(AudioInput::Line), QString("linein"));
        QCOMPARE(backend->inputDevice(AudioInput::Mic), QString("usbmic"));
        QCOMPARE(s.settings().value(QStringLiteral("mixer/line_input")).toString(), QString("linein"));
        backend->setFakeCaptureDevices({AudioDevice{QStringLiteral("usbmic"), QStringLiteral("Microfone USB"), {}}});
        rig.wait(50);
        QVERIFY(s.inputMissing(AudioInput::Line));
        QVERIFY(!s.inputMissing(AudioInput::Mic));
        QCOMPARE(backend->inputDevice(AudioInput::Mic), QString("usbmic"));
        QVERIFY2(messages.filter(QStringLiteral("Line")).filter(QStringLiteral("linein")).size() == 1, qPrintable(messages.join('\n')));
        backend->setFakeCaptureDevices({AudioDevice{QStringLiteral("usbmic"), QStringLiteral("Microfone USB"), {}},
                                        AudioDevice{QStringLiteral("linein"), QStringLiteral("Entrada onboard"), {}}});
        rig.wait(50);
        QCOMPARE(backend->inputDevice(AudioInput::Line), QString("linein"));
    }

    // Aceite das playlists: um evento agendado carrega a playlist no Player 2 e toca no horário (±1 s).
    void scheduledPlaylist()
    {
        UiRig rig;
        Station &s = *rig.station;
        std::vector<QueueEntry> pl(2);
        pl[0].path = rig.wav(QStringLiteral("ag/a.wav"), 440, 3000);
        pl[1].path = rig.wav(QStringLiteral("ag/b.wav"), 550, 3000);
        const QString file = rig.dir.filePath(QStringLiteral("ag/bloco.m3u8"));
        QVERIFY(savePlaylistEntries(file, pl));
        const QDateTime at = QDateTime::currentDateTime().addSecs(2);
        ScheduledEvent e;
        e.name = QStringLiteral("Bloco");
        e.repeat = ScheduledEvent::Repeat::Once;
        e.date = at.date();
        e.time = QTime(at.time().hour(), at.time().minute(), at.time().second());
        e.player = 1;
        e.path = file;
        e.replace = true;
        e.playNow = true;
        QVERIFY(s.scheduler().save(e) > 0);
        const QDateTime target(e.date, e.time);
        QDateTime started;
        connect(&s, &Station::trackStarted, this, [&](int p, const QueueEntry &) {
            if (p == 1 && !started.isValid())
                started = QDateTime::currentDateTime();
        });
        QVERIFY(rig.waitFor([&] { return started.isValid(); }, 8000));
        const qint64 err = std::llabs(target.msecsTo(started));
        QVERIFY2(err <= 1000, qPrintable(QString::number(err)));
        QVERIFY(s.player(1).isPlaying());
    }

    // Clockwheels (seção 7.4): slots, arrastar para reordenar, simular hora,
    // grade semanal e "usar agora".
    void clockwheelPanel()
    {
        UiRig rig;
        Station &s = *rig.station;
        Library &lib = s.library();
        auto category = [&](const QString &name, bool noFade) {
            CategoryRecord c;
            c.name = name;
            c.noFade = noFade;
            return lib.addCategory(c);
        };
        const int64_t music = category(QStringLiteral("Músicas"), false);
        const int64_t jingles = category(QStringLiteral("Vinhetas"), true);
        for (int i = 0; i < 30; ++i) {
            TrackRecord t;
            t.path = rig.dir.filePath(QStringLiteral("cw/m%1.wav").arg(i));
            t.title = QStringLiteral("Música %1").arg(i);
            t.artist = QStringLiteral("Artista %1").arg(i);
            t.durationMs = t.cueOutMs = 180000;
            lib.addOrUpdateTrack(t);
            lib.addToCategory(t.id, music);
        }
        for (int i = 0; i < 4; ++i) {
            TrackRecord t;
            t.path = rig.dir.filePath(QStringLiteral("cw/v%1.wav").arg(i));
            t.title = QStringLiteral("Vinheta %1").arg(i);
            t.durationMs = t.cueOutMs = 10000;
            lib.addOrUpdateTrack(t);
            lib.addToCategory(t.id, jingles);
        }
        Clockwheel cw;
        cw.name = QStringLiteral("Manhã");
        s.clockwheels().save(cw);
        Clockwheel other;
        other.name = QStringLiteral("Noite");
        s.clockwheels().save(other);
        ClockwheelPanel *panel = rig.window->clockwheelPanel();
        panel->refresh();
        QCOMPARE(panel->clockList()->count(), 2);
        panel->selectClock(cw.id);
        ClockSlot sm;
        sm.categoryId = music;
        ClockSlot sj;
        sj.categoryId = jingles;
        sj.method = SelectionMethod::Random;
        panel->addSlot(sm);
        panel->addSlot(sm);
        panel->addSlot(sj);
        QCOMPARE(s.clockwheels().byId(cw.id)->slots.size(), size_t(3));
        // Arrastar a vinheta para o topo (mesmo caminho do arrasto: rowsMoved).
        QVERIFY(panel->slotList()->model()->moveRow(QModelIndex(), 2, QModelIndex(), 0));
        QCOMPARE(s.clockwheels().byId(cw.id)->slots.front().categoryId, jingles);
        QVERIFY(panel->slotList()->item(0)->text().startsWith(QStringLiteral("Vinhetas")));
        // Simular hora: vinheta, música, música… sem tocar nada.
        panel->simulateHour(QDateTime(QDate::currentDate(), QTime(10, 0)));
        QTableWidget *sim = panel->simulation();
        QVERIFY(sim->rowCount() >= 20);
        QCOMPARE(sim->item(0, 3)->text(), QString("Vinhetas"));
        QCOMPARE(sim->item(1, 3)->text(), QString("Músicas"));
        QCOMPARE(sim->item(0, 0)->text(), QString("10:00:00"));
        QCOMPARE(sim->item(1, 0)->text(), QString("10:00:10")); // vinheta sem crossfade
        QVERIFY(!s.player(0).isPlaying() && s.player(0).entries().empty());
        // Grade: segunda 10 h e 11 h com a "Noite".
        QTableWidget *grid = panel->grid();
        grid->clearSelection();
        grid->item(10, 0)->setSelected(true);
        grid->item(11, 0)->setSelected(true);
        panel->applyToGridSelection(other.id);
        QCOMPARE(s.clockwheels().scheduled(1, 10).value_or(-1), other.id);
        QCOMPARE(s.clockwheels().scheduled(1, 11).value_or(-1), other.id);
        QCOMPARE(grid->item(10, 0)->text(), QString("Noite"));
        QVERIFY(!s.clockwheels().scheduled(1, 12).has_value());
        grid->clearSelection();
        grid->item(11, 0)->setSelected(true);
        panel->applyToGridSelection(-1);
        QVERIFY(!s.clockwheels().scheduled(1, 11).has_value());
        // Usar agora (forçado) e voltar para a grade.
        s.setClockOverride(other.id, 30);
        QCOMPARE(s.activeClockwheel()->name, QString("Noite"));
        s.setClockOverride(-1, 0);
        QVERIFY(!s.autoDj().overrideClock().has_value());
    }

    // Agenda (seção 10): o editor oferece todas as ações e cada uma faz o que diz.
    void agendaActions()
    {
        UiRig rig;
        Station &s = *rig.station;
        // Editor: trocar o clockwheel lista os clockwheels e devolve o escolhido.
        Clockwheel cw;
        cw.name = QStringLiteral("Especial");
        s.clockwheels().save(cw);
        {
            ScheduledEvent e;
            EventDialog dlg(s, e, rig.window.get());
            QCOMPARE(dlg.actionCombo()->count(), int(ScheduledEvent::allActions().size()));
            dlg.actionCombo()->setCurrentIndex(dlg.actionCombo()->findData(int(ScheduledEvent::Action::SetClockwheel)));
            const ScheduledEvent got = dlg.event();
            QCOMPARE(int(got.action), int(ScheduledEvent::Action::SetClockwheel));
            QCOMPARE(got.refId, cw.id);
        }
        auto fire = [&](ScheduledEvent e) {
            e.name = QStringLiteral("t");
            s.scheduler().onFire(e);
        };
        ScheduledEvent e;
        // Trocar o clockwheel por 15 min.
        e.action = ScheduledEvent::Action::SetClockwheel;
        e.refId = cw.id;
        e.minutes = 15;
        fire(e);
        QCOMPARE(s.activeClockwheel()->name, QString("Especial"));
        QVERIFY(s.autoDj().overrideUntil() > QDateTime::currentMSecsSinceEpoch() + 14 * 60000);
        // Encoders e gravação.
        EncoderConfig enc;
        enc.name = QStringLiteral("E");
        enc.target.host = QStringLiteral("127.0.0.1");
        s.saveEncoder(enc);
        e = {};
        e.action = ScheduledEvent::Action::StartEncoder;
        fire(e); // -1 = todos
        QVERIFY(s.encoderRunning(enc.id));
        e.action = ScheduledEvent::Action::StopEncoder;
        e.refId = enc.id;
        fire(e);
        QVERIFY(!s.encoderRunning(enc.id));
        e = {};
        e.action = ScheduledEvent::Action::StartRecording;
        e.path = rig.dir.filePath(QStringLiteral("gravacoes"));
        fire(e);
        QVERIFY(s.recording());
        e.action = ScheduledEvent::Action::StopRecording;
        fire(e);
        QVERIFY(!s.recording());
        // Inserir uma faixa da categoria no topo da fila.
        CategoryRecord c;
        c.name = QStringLiteral("Promos");
        const int64_t promos = s.library().addCategory(c);
        TrackRecord t;
        t.path = rig.wav(QStringLiteral("promo.wav"), 660, 2000);
        t.title = QStringLiteral("Promo");
        t.durationMs = t.cueOutMs = 2000;
        s.library().addOrUpdateTrack(t);
        s.library().addToCategory(t.id, promos);
        s.dropOnQueue(1, {rig.wav(QStringLiteral("q1.wav"), 440, 3000)}, -1);
        e = {};
        e.action = ScheduledEvent::Action::InsertCategory;
        e.player = 1;
        e.refId = promos;
        fire(e);
        QCOMPARE(s.player(1).entries().front().title, QString("Promo"));
        // Script PAL: roda o arquivo; um arquivo que não existe vira erro no log.
        QString warned;
        connect(&s, &Station::message, this, [&](const QString &lvl, const QString &m) {
            if (lvl == QLatin1String("error"))
                warned = m;
        });
        e = {};
        e.action = ScheduledEvent::Action::RunScript;
        e.path = QStringLiteral("/x/hora-certa.pal");
        fire(e);
        QVERIFY(warned.contains(QStringLiteral("hora-certa.pal")));

        // Tocar já: com corte (um deck soando logo depois) e com crossfade (dois).
        auto soundingDecks = [&] {
            const EngineSnapshot &snap = s.snapshot();
            int n = 0;
            for (int d = 0; d < kDecksPerPlayer; ++d)
                n += snap.decks[0][d].state == DeckState::Playing || snap.decks[0][d].state == DeckState::Fading;
            return n;
        };
        for (bool cut : {true, false}) {
            s.player(0).clear();
            s.dropOnQueue(0, {rig.wav(QStringLiteral("longa%1.wav").arg(cut), 440, 30000, 0.4f)}, -1);
            s.player(0).play();
            QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying(); }));
            rig.wait(800);
            QString startedTitle;
            auto conn = connect(&s, &Station::trackStarted, this, [&](int p, const QueueEntry &q) {
                if (p == 0)
                    startedTitle = QFileInfo(q.path).completeBaseName();
            });
            e = {};
            e.action = ScheduledEvent::Action::PlayNow;
            e.player = 0;
            e.interrupt = cut;
            e.path = rig.wav(QStringLiteral("agora%1.wav").arg(cut), 880, 10000, 0.4f);
            fire(e);
            QVERIFY(rig.waitFor([&] { return startedTitle == QStringLiteral("agora%1").arg(cut); }, 5000));
            disconnect(conn);
            rig.wait(600);
            QCOMPARE(soundingDecks(), cut ? 1 : 2);
            s.player(0).stop();
            QVERIFY(rig.waitFor([&] { return soundingDecks() == 0; }, 6000));
        }

        // A lista da Agenda: próximos primeiro, o liga/desliga na caixinha.
        AgendaPanel *panel = rig.window->agendaPanel();
        ScheduledEvent a;
        a.name = QStringLiteral("Hora certa");
        a.repeat = ScheduledEvent::Repeat::EveryMinutes;
        a.everyMinutes = 60;
        a.action = ScheduledEvent::Action::Custom;
        s.scheduler().save(a);
        ScheduledEvent b;
        b.name = QStringLiteral("Já passou");
        b.repeat = ScheduledEvent::Repeat::Once;
        b.date = QDate::currentDate().addDays(-1);
        b.time = QTime(10, 0);
        b.action = ScheduledEvent::Action::StartAutoDj;
        s.scheduler().save(b);
        QVERIFY(rig.waitFor([&] { return panel->table()->rowCount() == 2; }, 1000));
        QCOMPARE(panel->table()->item(0, 0)->text(), QString("Hora certa"));
        QCOMPARE(panel->table()->item(1, 1)->text(), QString("—"));
        panel->table()->item(0, 0)->setCheckState(Qt::Unchecked);
        bool disabled = false;
        for (const auto &ev : s.scheduler().events())
            if (ev.id == a.id)
                disabled = !ev.enabled;
        QVERIFY(disabled);
    }

    // Painel de scripts (seção 11.1): criar, editar, conferir a sintaxe (o erro
    // marca a linha), rodar, ver o log, parar e iniciar com o programa.
    void scriptsPanel()
    {
        UiRig rig;
        Station &s = *rig.station;
        ScriptsPanel *panel = rig.window->scriptsPanel();
        const int64_t id = panel->createScript(QStringLiteral("Hora certa"), QStringLiteral("var i : Integer;\ni := ;\n"));
        QVERIFY(id > 0);
        panel->select(id);
        QVERIFY(panel->editor()->toPlainText().startsWith(QStringLiteral("var i")));
        QVERIFY(!panel->checkSyntax());
        QCOMPARE(panel->editor()->textCursor().blockNumber(), 1); // linha 2
        panel->editor()->setPlainText(QStringLiteral(
            "var i : Integer;\nfor i := 1 to 3 do WriteLn('volta ', i);\nwhile True do Sleep(50);\n"));
        QVERIFY(panel->checkSyntax());
        QVERIFY(panel->saveCurrent());
        panel->startCurrent();
        QVERIFY(rig.waitFor([&] { return panel->log()->toPlainText().contains(QStringLiteral("[Hora certa] volta 3")); }, 3000));
        QVERIFY(s.scripts().running(id));
        QVERIFY(panel->list()->currentItem()->text().contains(QStringLiteral("waiting")) ||
                rig.waitFor([&] { return panel->list()->currentItem()->text().contains(QStringLiteral("waiting")); }, 2000));
        panel->stopCurrent();
        QVERIFY(rig.waitFor([&] { return !s.scripts().running(id); }, 2000));
        // Erro em tempo de execução: o log mostra e o editor marca a linha.
        panel->editor()->setPlainText(QStringLiteral("WriteLn('a');\nWriteLn(Cat['nada'].Count);\n"));
        panel->startCurrent();
        QVERIFY(rig.waitFor([&] { return panel->log()->toPlainText().contains(QStringLiteral("category not found")); }, 3000));
        QVERIFY(rig.waitFor([&] { return panel->editor()->textCursor().blockNumber() == 1; }, 2000));
        // "Iniciar com o programa" fica salvo.
        panel->findChildren<QCheckBox *>().first()->setChecked(true);
        QVERIFY(s.scripts().scripts().front().autostart);
    }

    // Aceite da Fase 3: scripts em laço infinito não afetam o áudio nem a interface.
    void infiniteLoopScriptsDoNotHurt()
    {
        UiRig rig;
        Station &s = *rig.station;
        s.dropOnQueue(0, {rig.wav(QStringLiteral("musica.wav"), 440, 20000, 0.4f)}, -1);
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying(); }));
        rig.wait(300);
        const uint64_t underrunsBefore = s.snapshot().underruns;
        ScriptHost &h = s.scripts();
        const int cpu = h.runSource(QStringLiteral("cpu"), QStringLiteral("var i : Integer; while True do i := i + 1;"));
        const int busy = h.runSource(QStringLiteral("busy"), QStringLiteral(
            "var v : Integer; while True do begin v := Player1.Volume; Mixer.Crossfader := 0; end;"));
        const int flood = h.runSource(QStringLiteral("flood"), QStringLiteral("while True do WriteLn('x');"));
        QVERIFY(cpu && busy && flood);
        // 5 s com a interface medida por um timer de 20 ms e um clique de verdade.
        QElapsedTimer t;
        t.start();
        qint64 last = 0, worst = 0;
        QTimer timer;
        connect(&timer, &QTimer::timeout, this, [&] {
            worst = std::max(worst, t.elapsed() - last - 20);
            last = t.elapsed();
        });
        timer.start(20);
        int64_t maxSilent = 0;
        while (t.elapsed() < 5000) {
            rig.wait(100);
            maxSilent = std::max<int64_t>(maxSilent, s.snapshot().streamSilentFrames);
        }
        timer.stop();
        QToolButton *pause = rig.window->playerPanel(1)->pauseButton();
        QElapsedTimer click;
        click.start();
        QTest::mouseClick(pause, Qt::LeftButton);
        const qint64 clickMs = click.elapsed();
        const uint64_t steps = h.runtime().totalSteps(cpu);
        qInfo("5 s com 3 scripts em laço: pior atraso da interface %lld ms, clique %lld ms, underruns %llu, "
              "maior silêncio %lld quadros, laço de CPU %llu instruções",
              worst, clickMs, (unsigned long long)(s.snapshot().underruns - underrunsBefore), (long long)maxSilent,
              (unsigned long long)steps);
        QVERIFY2(worst < 100, qPrintable(QString::number(worst)));
        QVERIFY(clickMs < 200);
        QCOMPARE(s.snapshot().underruns, underrunsBefore);
        QCOMPARE(maxSilent, int64_t(0));
        QVERIFY(s.player(0).isPlaying());
        QVERIFY(steps > 100000);
        QVERIFY(h.runtime().totalSteps(busy) > 100);
        // Parar: todos saem na hora.
        QElapsedTimer st;
        st.start();
        h.stopAll();
        QVERIFY(rig.waitFor([&] {
            return h.runtime().state(cpu) == pal::PalRuntime::State::Stopped && h.runtime().state(busy) == pal::PalRuntime::State::Stopped
                   && h.runtime().state(flood) == pal::PalRuntime::State::Stopped;
        }, 1000));
        qInfo("todos parados em %lld ms", st.elapsed());
    }

    // Fase 4 (seção 13.5): os 13 idiomas que vêm com o programa — completos, com
    // a marca de revisão (exceto en e pt-BR), aplicados na janela de verdade e
    // sem texto cortado (alemão e russo são os mais longos).
    void allShippedLanguages()
    {
        UiRig rig;
        rig.window->resize(1400, 900);
        rig.wait(50);
        LanguageManager mgr({qEnvironmentVariable("BRS_SOURCE_DIR") + QStringLiteral("/locales")},
                            rig.dir.filePath(QStringLiteral("u")));
        const QStringList expected = {"en", "zh_CN", "hi", "es", "fr", "bn", "pt_BR", "ru", "id", "de", "ja", "mr"};
        QStringList found;
        for (const LanguageInfo &l : mgr.scan()) {
            found << l.code;
            QVERIFY2(l.valid, qPrintable(l.code + QLatin1Char(' ') + l.error));
            QCOMPARE(l.percent, 100);
            if (l.code != QLatin1String("en") && l.code != QLatin1String("pt_BR")) {
                QFile f(l.file);
                QVERIFY(f.open(QIODevice::ReadOnly));
                QVERIFY2(f.read(600).contains("precisa de revis"), qPrintable(l.code));
            }
        }
        for (const QString &c : expected)
            QVERIFY2(found.contains(c), qPrintable(c));
        // Todos os textos de status do cabeçalho, para medir o maior em cada idioma.
        const char *statuses[] = {"ERROR", "SILENCE ON AIR", "CONNECTING", "ON AIR", "STANDBY", "STUDIO ONLY", "OFF"};
        HeaderBar *header = rig.window->findChild<HeaderBar *>();
        QVERIFY(header);
        QLabel *status = nullptr;
        for (QLabel *l : header->findChildren<QLabel *>())
            if (l->cursor().shape() == Qt::PointingHandCursor)
                status = l;
        QVERIFY(status);
        QStringList cut;
        for (const QString &code : expected) {
            QVERIFY(mgr.apply(code));
            rig.wait(400); // a retradução reorganiza os layouts em várias rodadas de eventos
            // O menu de idiomas continua achável em qualquer idioma.
            QVERIFY(rig.window->languagesMenu()->title().startsWith(QStringLiteral("Languages")));
            if (code != QLatin1String("en"))
                QVERIFY2(QCoreApplication::translate("brs::MainWindow", "&File") != QStringLiteral("&File") ||
                             code == QLatin1String("en"), qPrintable(code));
            // Botões, caixas e rótulos visíveis da janela: nada menor que o texto pede.
            // Caixas de seleção: qualquer uma das opções tem de caber. As de placas ficam de
            // fora, porque encurtam o nome de propósito.
            for (QComboBox *c : rig.window->findChildren<QComboBox *>()) {
                if (!c->isVisible() || c->isEditable() || c->sizeAdjustPolicy() == QComboBox::AdjustToMinimumContentsLengthWithIcon
                    || c->maximumWidth() < QWIDGETSIZE_MAX)
                    continue;
                QStyleOptionComboBox opt;
                opt.initFrom(c);
                opt.editable = false;
                const int room = c->style()->subControlRect(QStyle::CC_ComboBox, &opt, QStyle::SC_ComboBoxEditField, c).width();
                for (int i = 0; i < c->count(); ++i)
                    if (const int need = c->fontMetrics().horizontalAdvance(c->itemText(i)); need > room + 1)
                        cut << QStringLiteral("%1: opção \"%2\" %3 < %4").arg(code, c->itemText(i)).arg(room).arg(need);
            }
            for (QWidget *w : rig.window->findChildren<QWidget *>()) {
                if (!w->isVisible() || w->width() <= 0)
                    continue;
                auto *b = qobject_cast<QAbstractButton *>(w);
                auto *lab = qobject_cast<QLabel *>(w);
                if (!(b && !b->text().isEmpty()) && !(lab && !lab->text().isEmpty() && !lab->wordWrap() && lab->pixmap().isNull()))
                    continue;
                const QString text = b ? b->text() : lab->text();
                if (text.startsWith(QLatin1Char('<')))
                    continue; // rich text se ajusta sozinho
                const int need = w->minimumSizeHint().width();
                if (w->width() + 1 < need) {
                    QString panel;
                    for (QWidget *p = w->parentWidget(); p && panel.isEmpty(); p = p->parentWidget())
                        if (QByteArray(p->metaObject()->className()).startsWith("brs::"))
                            panel = QString::fromLatin1(p->metaObject()->className());
                    cut << QStringLiteral("%1: \"%2\" %3 < %4 (%5 em %6)")
                               .arg(code, text)
                               .arg(w->width())
                               .arg(need)
                               .arg(QString::fromLatin1(w->metaObject()->className()), panel);
                }
            }
            // O status grande do cabeçalho: o texto mais longo do idioma cabe.
            int longest = 0;
            for (const char *st : statuses)
                longest = std::max(longest, QFontMetrics(status->font()).horizontalAdvance(
                                                QCoreApplication::translate("brs::HeaderBar", st)));
            // contentsRect já desconta o padding da folha de estilo.
            if (status->contentsRect().width() < longest)
                cut << QStringLiteral("%1: status do cabeçalho %2 < %3").arg(code).arg(status->contentsRect().width()).arg(longest);
        }
        mgr.apply(QStringLiteral("en"));
        for (const QString &c : std::as_const(cut))
            qWarning("CORTADO %s", qPrintable(c));
        QVERIFY2(cut.isEmpty(), qPrintable(QStringLiteral("%1 textos cortados").arg(cut.size())));
    }

    // Decks como num player comum: botões de ícone (símbolos universais, texto na
    // dica) e busca clicando ou arrastando na forma de onda.
    void deckButtonsAndSeek()
    {
        UiRig rig;
        Station &s = *rig.station;
        PlayerPanel *p = rig.window->playerPanel(0);
        for (QToolButton *b : {p->playButton(), p->pauseButton(), p->stopButton(), p->nextButton(), p->loopButton(), p->listenButton()}) {
            QVERIFY(!b->icon().isNull());
            QCOMPARE(b->toolButtonStyle(), Qt::ToolButtonIconOnly);
            QVERIFY(!b->toolTip().isEmpty());
            QVERIFY(b->iconSize().width() >= 32);
        }
        QCOMPARE(p->playButton()->toolTip(), QString("Play"));
        QCOMPARE(p->loopButton()->toolTip(), QString("Loop: off"));
        QTest::mouseClick(p->loopButton(), Qt::LeftButton);
        QVERIFY(rig.waitFor([&] { return p->loopButton()->toolTip() == QStringLiteral("Loop: track"); }, 1000));
        QTest::mouseClick(p->loopButton(), Qt::LeftButton);
        QTest::mouseClick(p->loopButton(), Qt::LeftButton);
        QVERIFY(rig.waitFor([&] { return p->loopButton()->toolTip() == QStringLiteral("Loop: off"); }, 1000));

        s.dropOnQueue(0, {rig.wav(QStringLiteral("longa.wav"), 330, 20000, 0.4f)}, -1);
        QTest::mouseClick(p->playButton(), Qt::LeftButton);
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying(); }));
        rig.wait(400);
        auto posMs = [&] {
            const EngineSnapshot &snap = s.snapshot();
            return snap.decks[0][snap.currentDeck[0]].positionFrames * 1000 / std::max(1, snap.sampleRate);
        };
        WaveformView *w = p->waveform();
        QVERIFY(w->width() > 100);
        // Clique a 3/4 da forma de onda: a música pula para lá.
        const int x75 = w->width() * 3 / 4;
        const int64_t target75 = w->msAt(x75);
        QTest::mouseClick(w, Qt::LeftButton, {}, QPoint(x75, w->height() / 2));
        QVERIFY2(rig.waitFor([&] { return std::llabs(posMs() - target75) < 400; }, 2000),
                 qPrintable(QStringLiteral("%1 vs %2").arg(posMs()).arg(target75)));
        QVERIFY(s.player(0).isPlaying());
        // Arrastar de 1/4 até a metade: só pula ao soltar, para onde soltou.
        const int x25 = w->width() / 4, x50 = w->width() / 2;
        const int64_t target50 = w->msAt(x50);
        QTest::mousePress(w, Qt::LeftButton, {}, QPoint(x25, w->height() / 2));
        QVERIFY(w->scrubbing());
        QMouseEvent move(QEvent::MouseMove, QPointF(x50, w->height() / 2), w->mapToGlobal(QPointF(x50, w->height() / 2)),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(w, &move);
        rig.wait(200);
        QVERIFY2(std::llabs(posMs() - target75) < 1000, "pulou antes de soltar");
        QTest::mouseRelease(w, Qt::LeftButton, {}, QPoint(x50, w->height() / 2));
        QVERIFY2(rig.waitFor([&] { return std::llabs(posMs() - target50) < 400; }, 2000),
                 qPrintable(QStringLiteral("%1 vs %2").arg(posMs()).arg(target50)));
        // Os botões de transporte funcionam.
        QTest::mouseClick(p->pauseButton(), Qt::LeftButton);
        QVERIFY(rig.waitFor([&] {
            const EngineSnapshot &snap = s.snapshot();
            return snap.decks[0][snap.currentDeck[0]].state == DeckState::Paused;
        }, 2000));
        QTest::mouseClick(p->playButton(), Qt::LeftButton);
        QVERIFY(rig.waitFor([&] {
            const EngineSnapshot &snap = s.snapshot();
            return snap.decks[0][snap.currentDeck[0]].state == DeckState::Playing;
        }, 2000));
        QTest::mouseClick(p->stopButton(), Qt::LeftButton);
        QVERIFY(rig.waitFor([&] { return !s.player(0).isPlaying(); }, 3000));
        QCOMPARE(s.snapshot().underruns, uint64_t(0));
    }

    // Painel DSP: presets, bypass por bloco, preset do usuário e o modo transmissor FM.
    void dspPanel()
    {
        UiRig rig;
        Station &s = *rig.station;
        DspPanel *panel = rig.window->dsp();
        QComboBox *combo = panel->presetCombo();
        const int loud = combo->findData(QStringLiteral("loud"));
        QVERIFY(loud >= 0);
        combo->setCurrentIndex(loud);
        Q_EMIT combo->activated(loud);
        QVERIFY(s.dspParams().compOn);
        QCOMPARE(s.dspParams().bands, 5);
        panel->limiterBox()->setChecked(false); // bypass do limitador
        QVERIFY(rig.waitFor([&] { return !s.dspParams().limiterOn; }, 1000));
        panel->limiterBox()->setChecked(true);
        QVERIFY(rig.waitFor([&] { return s.dspParams().limiterOn; }, 1000));
        QVERIFY(s.saveDspPreset(QStringLiteral("Minha rádio")));
        QVERIFY(s.dspPresetNames().contains(QStringLiteral("Minha rádio")));
        QVERIFY(QFileInfo::exists(s.dspPresetsDir() + QStringLiteral("/Minha rádio.json")));
        // A configuração fica salva entre execuções.
        QCOMPARE(DspParams::fromJson(QJsonDocument::fromJson(s.settings().value(QStringLiteral("dsp/params")).toByteArray()).object()).bands, 5);
        // Transmissor FM: a placa principal também passa pelo DSP (com a mesma latência).
        s.dropOnQueue(0, {rig.wav(QStringLiteral("fm.wav"), 440, 5000, 0.95f)}, -1);
        s.settings().setValue(QStringLiteral("audio/main_card_use"), QStringLiteral("transmitter"));
        s.setDspParams(DspParams::preset(QStringLiteral("neutral")));
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying(); }));
        rig.wait(600);
        QVERIFY(s.snapshot().buses[kBusMain].peak[0] <= 0.892f); // -1 dB: limitada
        s.settings().setValue(QStringLiteral("audio/main_card_use"), QStringLiteral("studio"));
        s.setDspParams(s.dspParams());
        rig.wait(600);
        QVERIFY(s.snapshot().buses[kBusMain].peak[0] > 0.93f); // estúdio: sem processamento
    }

    // Painel Encoders: cadastro (formatos sem o fdkaac aparecem desabilitados),
    // ligar/desligar, status por encoder e ouvintes na barra de status e no histórico.
    void encodersPanel()
    {
        // Servidor de estatísticas falso (o status-json do Icecast).
        QTcpServer stats;
        QVERIFY(stats.listen(QHostAddress::LocalHost));
        int polls = 0;
        connect(&stats, &QTcpServer::newConnection, &stats, [&] {
            QTcpSocket *c = stats.nextPendingConnection();
            connect(c, &QTcpSocket::readyRead, c, [&, c] {
                if (!c->readAll().contains("GET /status-json.xsl"))
                    return;
                ++polls;
                const QByteArray body = R"({"icestats":{"source":[{"listenurl":"http://127.0.0.1/live","listeners":17,"listener_peak":23}]}})";
                c->write("HTTP/1.0 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size())
                         + "\r\n\r\n" + body);
                c->disconnectFromHost();
            });
        });
        UiRig rig;
        Station &s = *rig.station;
        // O diálogo: sem o fdkaac (provedor básico), o HE-AAC fica desabilitado e com o aviso.
        EncoderConfig e;
        e.name = QStringLiteral("Principal");
        {
            EncoderDialog dlg(e, s.encoderFormats(), rig.window.get());
            auto *format = dlg.findChildren<QComboBox *>().at(0);
            auto *model = qobject_cast<QStandardItemModel *>(format->model());
            QVERIFY(model->item(format->findData(QStringLiteral("mp3")))->isEnabled());
            QVERIFY(!model->item(format->findData(QStringLiteral("heaac")))->isEnabled());
            bool note = false;
            for (QLabel *l : dlg.findChildren<QLabel *>())
                note |= l->text().contains(QStringLiteral("fdkaac"));
            QVERIFY(note);
            e = dlg.config();
        }
        e.target.host = QStringLiteral("127.0.0.1");
        e.target.port = stats.serverPort();
        e.target.mount = QStringLiteral("/live");
        QVERIFY(s.saveEncoder(e) > 0);
        EncoderConfig e2 = e;
        e2.id = -1;
        e2.name = QStringLiteral("Reserva");
        e2.enabled = false; // não liga no "Iniciar todos"
        s.saveEncoder(e2);
        EncodersPanel *panel = rig.window->encodersPanel();
        QCOMPARE(panel->table()->rowCount(), 2);
        QPushButton *startAll = nullptr;
        for (QPushButton *b : panel->findChildren<QPushButton *>())
            if (b->text() == QStringLiteral("Start all"))
                startAll = b;
        QVERIFY(startAll);
        startAll->click();
        QVERIFY(s.encoderRunning(e.id));
        QVERIFY(!s.encoderRunning(e2.id));
        QVERIFY(rig.waitFor([&] { return panel->table()->item(0, 3)->text() == QStringLiteral("on air"); }, 3000));
        QCOMPARE(panel->table()->item(1, 3)->text(), QStringLiteral("stopped"));
        // Ouvintes lidos do servidor: barra de status e histórico da faixa.
        s.pollListeners();
        QVERIFY(rig.waitFor([&] { return s.listeners() == 17; }, 5000));
        QCOMPARE(s.listenerPeak(), 23);
        QVERIFY(rig.window->statusBar()->findChildren<QLabel *>().size() > 0);
        bool shown = false;
        for (QLabel *l : rig.window->statusBar()->findChildren<QLabel *>())
            shown |= l->text().contains(QStringLiteral("listeners: 17 (peak 23)"));
        QVERIFY(shown);
        s.dropOnQueue(0, {rig.wav(QStringLiteral("enc.wav"), 440, 3000, 0.5f)}, -1);
        s.player(0).play();
        QVERIFY(rig.waitFor([&] { return s.player(0).isPlaying(); }));
        rig.wait(200);
        const auto hist = s.library().history(0, std::numeric_limits<int64_t>::max());
        QVERIFY(!hist.empty());
        QCOMPARE(hist.back().listeners, 17);
        QVERIFY(polls >= 1);
        // Desligar tudo.
        s.stopAllEncoders();
        QVERIFY(!s.streaming());
        QVERIFY(rig.waitFor([&] { return panel->table()->item(0, 3)->text() == QStringLiteral("stopped"); }, 2000));
    }

    // Recuperação após queda: filas e faixa interrompida voltam ao reabrir.
    void recoveryAfterCrash()
    {
        auto rig = std::make_unique<UiRig>(false);
        const StationPaths paths = rig->paths();
        Station &s = *rig->station;
        s.dropOnQueue(0, {rig->wav(QStringLiteral("a.wav"), 440, 20000), rig->wav(QStringLiteral("b.wav"), 550, 5000)}, -1);
        s.dropOnQueue(1, {rig->wav(QStringLiteral("c.wav"), 660, 5000)}, -1);
        s.player(0).play();
        QVERIFY(rig->waitFor([&] { return s.player(0).isPlaying(); }));
        rig->wait(1200);
        s.saveStateNow();
        // "Queda": uma estação nova sobre os mesmos arquivos, sem fechar a antiga direito.
        BasicMediaProvider media2;
        Station again(media2, paths);
        QVERIFY(again.open());
        QCOMPARE(again.player(0).entries().size(), size_t(1));
        QCOMPARE(again.player(1).entries().size(), size_t(1));
        const auto rec = again.pendingRecovery();
        QCOMPARE(int(rec.size()), 1);
        QVERIFY(rec[0].positionMs > 500);
        QVERIFY(rec[0].entry.path.endsWith(QStringLiteral("a.wav")));
        again.resolveRecovery(true);
        QCOMPARE(again.player(0).entries().front().cueInMs, rec[0].positionMs);
        QCOMPARE(again.player(0).entries().size(), size_t(2));
    }

    // Menus e cabeçalho sobrevivem a quem pede QMainWindow::menuBar() (o estilo
    // Breeze do KDE faz isso ao polir a janela), e o layout padrão cabe nas telas
    // comuns: a fila de cada player aparece e nada pede barra de rolagem.
    void layoutFitsCommonScreens()
    {
        UiRig rig;
        QMenuBar *bar = rig.window->menuBar(); // o que o Breeze chama
        QVERIFY(bar->actions().size() >= 5);
        QVERIFY(rig.window->header()->isVisible());
        QVERIFY(rig.window->header()->height() > 20);

        LanguageManager mgr({qEnvironmentVariable("BRS_SOURCE_DIR") + QStringLiteral("/locales")}, rig.dir.filePath(QStringLiteral("u")));
        // BRS_LAYOUT_SHOTS=<pasta>: modo de captura (salva as telas e só avisa
        // dos problemas, para conferir outros estilos, como o Breeze do KDE).
        const QString shots = qEnvironmentVariable("BRS_LAYOUT_SHOTS");
#define CHECK_LAYOUT(cond, msg)                                         \
    do {                                                                \
        if (!(cond)) {                                                  \
            if (shots.isEmpty())                                        \
                QVERIFY2(false, qPrintable(msg));                       \
            qWarning("LAYOUT %s", qPrintable(msg));                     \
        }                                                               \
    } while (0)
        // Área útil da janela: tela menos barra de título e painel do sistema.
        // Em 1366×768, idiomas de texto longo (alemão) quebram as opções da
        // fila em duas linhas: a fila fica com uma linha a menos.
        struct Screen { QSize size; int minRows, minRowsLongText; bool mixerFits; };
        const Screen screens[] = {{{1366, 690}, 3, 2, false}, {{1920, 1000}, 8, 8, true}};
        for (const char *lang : {"pt_BR", "de", "en"}) {
            mgr.apply(QString::fromLatin1(lang));
            for (const Screen &s : screens) {
                rig.window->resize(s.size);
                rig.window->applyLayout(QStringLiteral("automation"));
                rig.wait(250);
                const QString where = QStringLiteral("%1 %2x%3").arg(QString::fromLatin1(lang)).arg(s.size.width()).arg(s.size.height());
                if (!shots.isEmpty())
                    rig.window->grab().save(shots + QStringLiteral("/layout-%1-%2.png").arg(QString::fromLatin1(lang)).arg(s.size.width()));
                QVERIFY2(rig.window->header()->isVisible(), qPrintable(where));
                for (int p = 0; p < 2; ++p) {
                    PlayerPanel *pp = rig.window->playerPanel(p);
                    auto *scroll = qobject_cast<QScrollArea *>(pp->parentWidget()->parentWidget());
                    QVERIFY(scroll);
                    const int rowH = pp->queueView()->fontMetrics().height() + 6; // linha típica
                    const int rows = (pp->queueView()->viewport()->height()) / std::max(1, rowH);
                    CHECK_LAYOUT(!scroll->verticalScrollBar()->isVisible(), where + QStringLiteral(": player %1 rola").arg(p + 1));
                    const int need = qstrcmp(lang, "de") == 0 ? s.minRowsLongText : s.minRows;
                    CHECK_LAYOUT(rows >= need, where + QStringLiteral(": fila do player %1 mostra só %2 linhas").arg(p + 1).arg(rows));
                }
                auto *mixScroll = qobject_cast<QScrollArea *>(rig.window->mixer()->parentWidget()->parentWidget());
                QVERIFY(mixScroll);
                if (s.mixerFits)
                    CHECK_LAYOUT(!mixScroll->verticalScrollBar()->isVisible(), where + QStringLiteral(": mixer rola"));
            }
        }
        mgr.apply(QStringLiteral("en"));
#undef CHECK_LAYOUT
    }

    // Cabeçalho: status e relógio no formato escolhido; captura para conferir o visual.
    void headerAndScreenshot()
    {
        UiRig rig;
        HeaderBar *h = rig.window->header();
        QCOMPARE(h->statusLabel()->text(), QString("OFF"));
        rig.station->dropOnQueue(0, {rig.wav(QStringLiteral("x.wav"), 440, 10000)}, -1);
        rig.station->player(0).play();
        QVERIFY(rig.waitFor([&] { return rig.station->player(0).isPlaying(); }));
        ServerConfig cfg;
        cfg.host = QStringLiteral("localhost");
        QVERIFY(rig.station->startStream(cfg));
        QVERIFY(rig.waitFor([&] {
            h->updateStatus();
            return h->statusLabel()->text() == QLatin1String("ON AIR");
        }));
        rig.station->settings().setValue(QStringLiteral("general/clock_24h"), false);
        h->updateClock();
        QVERIFY(h->clockLabel()->text().contains(QStringLiteral("M"))); // AM/PM
        rig.station->settings().setValue(QStringLiteral("general/clock_24h"), true);
        h->updateClock();
        rig.wait(300);
        const QString shot = qEnvironmentVariable("BRS_SCREENSHOT");
        if (!shot.isEmpty()) {
            rig.window->grab().save(shot);
            // Layout "Locutor ao vivo" em pt-BR, com vinhetas configuradas.
            LanguageManager mgr({qEnvironmentVariable("BRS_SOURCE_DIR") + QStringLiteral("/locales")}, rig.dir.filePath(QStringLiteral("u")));
            mgr.apply(QStringLiteral("pt_BR"));
            std::vector<SfxPage> pages = SfxBoard::defaultPages();
            const QStringList names = icons::names();
            for (int i = 0; i < 9; ++i) {
                pages[0].buttons[size_t(i)].path = rig.wav(QStringLiteral("sfx%1.wav").arg(i), 900, 2000);
                pages[0].buttons[size_t(i)].label = icons::label(names[i]).left(12);
                pages[0].buttons[size_t(i)].icon = names[i];
            }
            pages[0].buttons[2].color = QStringLiteral("#2e7d32");
            rig.station->sfx().setPages(pages);
            rig.station->sfx().waitPreloaded(3000);
            rig.window->sfx()->setCurrentPage(0);
            rig.station->sfx().toggle(0, 1);
            // Entradas com nomes como os do PipeWire, para o Voice FX.
            static_cast<NullBackend *>(rig.station->backend())
                ->setFakeCaptureDevices({AudioDevice{QStringLiteral("PCM2902 Audio Codec Monofônico analógico"),
                                                     QStringLiteral("PCM2902 Audio Codec Monofônico analógico"), {}},
                                         AudioDevice{QStringLiteral("Áudio interno Estéreo analógico"),
                                                     QStringLiteral("Áudio interno Estéreo analógico"), {}}});
            for (const QSize size : {QSize(1920, 1000), QSize(1366, 690)}) {
                rig.window->resize(size);
                rig.window->applyLayout(QStringLiteral("live"));
                rig.wait(500);
                rig.window->grab().save(QString(shot).replace(QStringLiteral(".png"), QStringLiteral("-live-%1.png").arg(size.width())));
            }
            mgr.apply(QStringLiteral("en"));
        }
        rig.station->stopStream();
    }
};

QTEST_MAIN(TestUiAcceptance)
#include "tst_ui_acceptance.moc"
