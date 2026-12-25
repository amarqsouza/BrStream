// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/MainWindow.h"

#include <QAbstractSpinBox>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QInputDialog>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QFileInfo>
#include <QMessageBox>
#include <QScrollArea>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QShortcut>
#include <QStatusBar>
#include <QTextEdit>
#include <QTimer>
#include <QToolBar>
#include <QResizeEvent>
#include <QShowEvent>
#include <QUrl>
#include <QVBoxLayout>

#include "app/Logger.h"
#include "app/Station.h"
#include "ui/DspPanel.h"
#include "ui/HeaderBar.h"
#include "ui/HistoryPanel.h"
#include "ui/LibraryPanel.h"
#include "ui/LogPanel.h"
#include "ui/MixerPanel.h"
#include "ui/OutputSelector.h"
#include "ui/PanelScroll.h"
#include "ui/PlayerPanel.h"
#include "ui/PlaylistsPanel.h"
#include "ui/QueueModel.h"
#include "ui/SettingsDialog.h"
#include "ui/SfxPanel.h"
#include "ui/AgendaPanel.h"
#include "ui/ClockwheelPanel.h"
#include "ui/ScriptsPanel.h"
#include "ui/EncodersPanel.h"
#include "ui/TrackEditor.h"
#include "ui/StandardButtons.h"
#include "ui/VoiceFxPanel.h"

namespace brs {

MainWindow::MainWindow(Station &station, Logger *logger, QWidget *parent)
    : QMainWindow(parent), m_station(station), m_logger(logger)
{
    StandardButtons::install();
    setObjectName(QStringLiteral("BrStreamMain"));
    setDockNestingEnabled(true);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);

    // Barra de menus de verdade: o estilo Breeze e o menu global do KDE chamam
    // QMainWindow::menuBar(), que trocaria um contêiner próprio por uma barra
    // vazia (e apagaria menus e cabeçalho junto).
    setMenuBar(new QMenuBar(this));
    // Cabeçalho fixo logo abaixo dos menus, numa faixa que não se move nem se fecha.
    m_headerStrip = new QToolBar(this);
    m_headerStrip->setObjectName(QStringLiteral("header"));
    m_headerStrip->setMovable(false);
    m_headerStrip->setFloatable(false);
    m_headerStrip->setAllowedAreas(Qt::TopToolBarArea);
    m_headerStrip->setContextMenuPolicy(Qt::PreventContextMenu);
    m_headerStrip->toggleViewAction()->setVisible(false);
    m_headerStrip->layout()->setContentsMargins(0, 0, 0, 0);
    m_header = new HeaderBar(station, m_headerStrip);
    m_header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_headerStrip->addWidget(m_header);
    addToolBar(Qt::TopToolBarArea, m_headerStrip);

    m_players[0] = new PlayerPanel(station, 0, this);
    m_players[1] = new PlayerPanel(station, 1, this);
    m_mixer = new MixerPanel(station, this);
    m_voice = new VoiceFxPanel(station, this);
    m_sfx = new SfxPanel(station, this);
    m_library = new LibraryPanel(station, this);
    m_playlists = new PlaylistsPanel(station, this);
    m_history = new HistoryPanel(station, this);
    m_log = new LogPanel(this);
    m_dsp = new DspPanel(station, this);
    m_encoders = new EncodersPanel(station, this);
    m_agenda = new AgendaPanel(station, this);
    m_clockwheels = new ClockwheelPanel(station, this);
    m_scripts = new ScriptsPanel(station, this);
    setCentralWidget(nullptr);

    addPanel(m_players[0], QStringLiteral("player1"), Qt::LeftDockWidgetArea);
    addPanel(m_players[1], QStringLiteral("player2"), Qt::RightDockWidgetArea);
    addPanel(m_mixer, QStringLiteral("mixer"), Qt::BottomDockWidgetArea);
    addPanel(m_voice, QStringLiteral("voicefx"), Qt::BottomDockWidgetArea);
    addPanel(m_sfx, QStringLiteral("sfx"), Qt::BottomDockWidgetArea);
    addPanel(m_library, QStringLiteral("library"), Qt::BottomDockWidgetArea);
    addPanel(m_playlists, QStringLiteral("playlists"), Qt::BottomDockWidgetArea);
    addPanel(m_history, QStringLiteral("history"), Qt::BottomDockWidgetArea);
    addPanel(m_log, QStringLiteral("log"), Qt::BottomDockWidgetArea);
    addPanel(m_dsp, QStringLiteral("dsp"), Qt::RightDockWidgetArea);
    addPanel(m_encoders, QStringLiteral("encoders"), Qt::BottomDockWidgetArea);
    addPanel(m_agenda, QStringLiteral("agenda"), Qt::BottomDockWidgetArea);
    addPanel(m_clockwheels, QStringLiteral("clockwheels"), Qt::BottomDockWidgetArea);
    addPanel(m_scripts, QStringLiteral("scripts"), Qt::BottomDockWidgetArea);

    m_statusAuto = new QLabel(this);
    m_statusStream = new QLabel(this);
    m_statusEngine = new QLabel(this);
    statusBar()->addWidget(m_statusAuto);
    statusBar()->addWidget(m_statusStream, 1);
    statusBar()->addPermanentWidget(m_statusEngine);

    createMenus();
    createShortcuts();
    m_encoderCache = station.encoders();
    connect(&station, &Station::encodersChanged, this, [this] {
        m_encoderCache = m_station.encoders();
        retranslateUi();
    });
    connect(&station, &Station::listenersChanged, this, &MainWindow::updateStatusBar);

    for (int p = 0; p < 2; ++p) {
        connect(m_players[p], &PlayerPanel::editTrackRequested, this, &MainWindow::editTrack);
        m_players[p]->queueModel()->askImportMode = [this](DropImportMode &mode) {
            QMessageBox box(QMessageBox::Question, tr("Files from outside the library"),
                            tr("Import them into the library (\"Avulsas\") or just play them?"), QMessageBox::NoButton, this);
            QPushButton *imp = box.addButton(tr("Import"), QMessageBox::AcceptRole);
            box.addButton(tr("Just play"), QMessageBox::ActionRole);
            box.addButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() == box.button(QMessageBox::Cancel))
                return false;
            mode = box.clickedButton() == imp ? DropImportMode::Import : DropImportMode::Transient;
            return true;
        };
    }
    connect(m_library, &LibraryPanel::editTrackRequested, this, &MainWindow::editTrack);
    connect(m_header, &HeaderBar::statusClicked, this, &MainWindow::configureStream);
    connect(&station, &Station::message, this, [this](const QString &level, const QString &text) {
        m_log->append(level, text);
        if (m_logger)
            m_logger->log(level, text);
        statusBar()->showMessage(text, level == QLatin1String("info") ? 4000 : 10000);
    });
    connect(&station, &Station::recoveryAvailable, this, &MainWindow::onRecoveryAvailable);
    connect(&station, &Station::autoDjOutputWarning, this, &MainWindow::onAutoDjOutputWarning);
    connect(&station, &Station::autoDjChanged, this, [this](bool on) {
        const QSignalBlocker b(m_actAutoDj);
        m_actAutoDj->setChecked(on);
        updateStatusBar();
    });
    connect(&station, &Station::snapshotUpdated, this, &MainWindow::updateStatusBar);
    connect(&station.languages(), &LanguageManager::languageChanged, this, [this](const QString &code) {
        m_station.settings().setValue(QStringLiteral("general/language"), code);
    });

    retranslateUi();
    const QByteArray saved = m_station.settings().value(QStringLiteral("layouts/last")).toByteArray();
    applyLayout(QStringLiteral("automation"));
    // Estados de versões antigas do layout são ignorados (voltam ao padrão).
    if (!saved.isEmpty() && restoreState(saved, kLayoutVersion))
        m_balance = false; // os tamanhos que o usuário deixou
    resize(1400, 900);
}

void MainWindow::showInitial()
{
    // Primeira vez: ocupa a tela. Depois: o tamanho e o estado que o usuário deixou.
    const QByteArray geo = m_station.settings().value(QStringLiteral("layouts/geometry")).toByteArray();
    if (geo.isEmpty() || !restoreGeometry(geo))
        showMaximized();
    else
        show();
    m_station.announceMissingDevices();
}

void MainWindow::showEvent(QShowEvent *e)
{
    QMainWindow::showEvent(e);
    // No Wayland a janela pode aparecer num tamanho e maximizar logo depois:
    // os redimensionamentos do primeiro instante reajustam os painéis.
    if (m_balance && m_balanceUntil.isForever())
        m_balanceUntil.setRemainingTime(1500);
}

void MainWindow::resizeEvent(QResizeEvent *e)
{
    QMainWindow::resizeEvent(e);
    if (m_balance && !m_balanceUntil.hasExpired())
        QTimer::singleShot(0, this, &MainWindow::balanceDocks);
}

void MainWindow::balanceDocks()
{
    if (!m_balance || !isVisible())
        return;
    auto dock = [this](const char *n) { return findChild<QDockWidget *>(QString::fromLatin1(n)); };
    QDockWidget *p1 = dock("player1"), *p2 = dock("player2");
    if (!p1 || !p2)
        return;
    // Larguras iguais lado a lado: os dois players e os painéis de baixo.
    const int w = width();
    resizeDocks({p1, p2}, {w / 2, w / 2}, Qt::Horizontal);
    if (m_layoutName == QLatin1String("automation"))
        resizeDocks({dock("library"), dock("mixer")}, {w / 2, w / 2}, Qt::Horizontal);
    else if (m_layoutName == QLatin1String("live"))
        resizeDocks({dock("voicefx"), dock("sfx"), dock("mixer")}, {w * 28 / 100, w * 36 / 100, w * 36 / 100}, Qt::Horizontal);
    // As alturas dependem das larguras novas (quebras de linha): no próximo ciclo.
    QTimer::singleShot(0, this, &MainWindow::balanceHeights);
}

void MainWindow::balanceHeights()
{
    QDockWidget *p1 = findChild<QDockWidget *>(QStringLiteral("player1"));
    QDockWidget *p2 = findChild<QDockWidget *>(QStringLiteral("player2"));
    if (!p1 || !p2)
        return;
    // Altura: os painéis de baixo (mixer…) ficam com o mínimo que precisam
    // para não rolar; os players (com as filas) com o resto, e nunca com
    // menos que umas quatro linhas de fila, se a tela permitir.
    auto need = [](QDockWidget *d) {
        auto *ps = qobject_cast<PanelScroll *>(d->widget());
        if (!ps || !d->isVisible())
            return 0;
        return ps->minimumHeightFor(ps->viewport()->width()) + (d->height() - ps->height());
    };
    QDockWidget *bottom = nullptr;
    int bottomNeed = 0;
    bool tabbed = false;
    for (QDockWidget *d : std::as_const(m_docks)) {
        if (d == p1 || d == p2 || dockWidgetArea(d) != Qt::BottomDockWidgetArea || d->isFloating())
            continue;
        if (!tabifiedDockWidgets(d).isEmpty())
            tabbed = true;
        if (!d->isVisible())
            continue;
        if (!bottom)
            bottom = d;
        bottomNeed = std::max(bottomNeed, need(d));
    }
    if (!bottom)
        return;
    if (tabbed)
        bottomNeed += fontMetrics().height() + 14; // barra de abas dos painéis agrupados
    const int h = centralHeight();
    const int rowH = fontMetrics().height() + 8;
    const int playersNeed = std::max(need(p1), need(p2)) + 4 * rowH;
    const int maxTop = std::max(h / 2, std::min(h - 200, int(h * 0.72)));
    const int top = std::clamp(std::max(h - bottomNeed, playersNeed), std::min(h / 2, 360), maxTop);
    resizeDocks({p1, bottom}, {top, h - top}, Qt::Vertical);
}

int MainWindow::centralHeight() const
{
    int h = height() - statusBar()->height() - m_headerStrip->height();
    if (menuBar()->isVisible())
        h -= menuBar()->height();
    return std::max(h, 200);
}

MainWindow::~MainWindow() = default;

QDockWidget *MainWindow::addPanel(QWidget *w, const QString &objectName, Qt::DockWidgetArea area)
{
    auto *dock = new QDockWidget(this);
    dock->setObjectName(objectName);
    // Numa área de rolagem: sem espaço (idiomas de texto longo, tela pequena),
    // aparece a barra de rolagem em vez de o texto ser cortado (seção 13.5).
    auto *scroll = new PanelScroll(dock);
    scroll->setPanel(w);
    dock->setWidget(scroll);
    dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
    addDockWidget(area, dock);
    m_docks << dock;
    return dock;
}

void MainWindow::applyLayout(const QString &name)
{
    auto dock = [this](const char *n) { return findChild<QDockWidget *>(QString::fromLatin1(n)); };
    for (QDockWidget *d : std::as_const(m_docks)) {
        removeDockWidget(d);
        d->setFloating(false);
    }
    QDockWidget *p1 = dock("player1"), *p2 = dock("player2"), *mixer = dock("mixer"), *voice = dock("voicefx"),
                *sfx = dock("sfx"), *lib = dock("library"), *pls = dock("playlists"), *hist = dock("history"),
                *log = dock("log"), *dsp = dock("dsp"), *enc = dock("encoders"),
                *agenda = dock("agenda"), *clocks = dock("clockwheels"), *scripts = dock("scripts");
    // Os dois players lado a lado, as filas embaixo de cada um.
    addDockWidget(Qt::TopDockWidgetArea, p1);
    splitDockWidget(p1, p2, Qt::Horizontal);
    if (name == QLatin1String("compact")) {
        addDockWidget(Qt::BottomDockWidgetArea, mixer);
        tabifyDockWidget(mixer, sfx);
        tabifyDockWidget(sfx, voice);
        for (QDockWidget *d : {lib, pls, hist, log, dsp, enc, agenda, clocks, scripts})
            addDockWidget(Qt::BottomDockWidgetArea, d), d->hide();
        for (QDockWidget *d : {p1, p2, mixer, sfx, voice})
            d->show();
        mixer->raise();
    } else if (name == QLatin1String("live")) {
        // Locutor ao vivo: mic, vinhetas e mixer à mão embaixo dos players;
        // biblioteca, playlists e log em abas junto do mixer.
        addDockWidget(Qt::BottomDockWidgetArea, voice);
        splitDockWidget(voice, sfx, Qt::Horizontal);
        splitDockWidget(sfx, mixer, Qt::Horizontal);
        tabifyDockWidget(mixer, lib);
        tabifyDockWidget(lib, pls);
        tabifyDockWidget(pls, log);
        for (QDockWidget *d : {hist, dsp, enc, agenda, clocks, scripts})
            addDockWidget(Qt::BottomDockWidgetArea, d), d->hide();
        for (QDockWidget *d : {p1, p2, voice, sfx, mixer, lib, pls, log})
            d->show();
        mixer->raise();
    } else {
        // Automação: biblioteca e playlists grandes, mixer e vinhetas ao lado.
        addDockWidget(Qt::BottomDockWidgetArea, lib);
        splitDockWidget(lib, mixer, Qt::Horizontal);
        tabifyDockWidget(lib, pls);
        tabifyDockWidget(pls, hist);
        tabifyDockWidget(hist, log);
        tabifyDockWidget(log, enc);
        tabifyDockWidget(enc, agenda);
        tabifyDockWidget(agenda, clocks);
        tabifyDockWidget(clocks, scripts);
        tabifyDockWidget(mixer, sfx);
        tabifyDockWidget(sfx, voice);
        tabifyDockWidget(voice, dsp);
        for (QDockWidget *d : std::as_const(m_docks))
            d->show();
        lib->raise();
        mixer->raise();
    }
    m_layoutName = name;
    m_balance = true;
    if (isVisible()) {
        m_balanceUntil.setRemainingTime(1500);
        QTimer::singleShot(0, this, &MainWindow::balanceDocks);
    }
}

void MainWindow::createMenus()
{
    // Barra de menus de verdade (setMenuBar no construtor): o estilo Breeze chama
    // menuBar() e trocaria qualquer outro widget de menu por uma barra vazia.
    QMenuBar *bar = menuBar();
    m_fileMenu = bar->addMenu(QString());
    for (int p = 0; p < 2; ++p) {
        m_actAddFiles[p] = m_fileMenu->addAction(QString(), m_players[p], &PlayerPanel::addFiles);
        m_actOpenPlaylist[p] = m_fileMenu->addAction(QString(), m_players[p], &PlayerPanel::openPlaylist);
    }
    m_fileMenu->addSeparator();
    m_langMenu = m_fileMenu->addMenu(QStringLiteral("Languages"));
    connect(m_langMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildLanguagesMenu);
    m_actBackup = m_fileMenu->addAction(QString(), this, &MainWindow::exportBackup);
    m_fileMenu->addSeparator();
    m_actQuit = m_fileMenu->addAction(QString(), this, &QWidget::close);
    m_actQuit->setShortcut(QKeySequence::Quit);

    m_libMenu = bar->addMenu(QString());
    m_actImportFolder = m_libMenu->addAction(QString(), m_library, &LibraryPanel::importFolder);
    m_actImportFiles = m_libMenu->addAction(QString(), m_library, &LibraryPanel::importFiles);
    m_actVerify = m_libMenu->addAction(QString(), m_library, &LibraryPanel::verifyLibrary);

    m_autoMenu = bar->addMenu(QString());
    m_actAutoDj = m_autoMenu->addAction(QString());
    m_actAutoDj->setCheckable(true);
    m_actAutoDj->setShortcut(Qt::Key_F8);
    m_actAutoDj->setShortcutContext(Qt::ApplicationShortcut);
    connect(m_actAutoDj, &QAction::toggled, this, [this](bool on) { m_station.setAutoDjEnabled(on); });

    m_streamMenu = bar->addMenu(QString());
    m_actServer = m_streamMenu->addAction(QString(), this, &MainWindow::configureStream);
    m_actConnect = m_streamMenu->addAction(QString(), this, &MainWindow::toggleStream);
    m_actRecord = m_streamMenu->addAction(QString(), this, &MainWindow::toggleRecording);
    m_actRecord->setCheckable(true);

    m_toolsMenu = bar->addMenu(QString());
    m_actSettings = m_toolsMenu->addAction(QString(), this, [this] {
        SettingsDialog dlg(m_station, this);
        dlg.exec();
    });

    m_windowsMenu = bar->addMenu(QString());
    connect(m_windowsMenu, &QMenu::aboutToShow, this, [this] {
        m_windowsMenu->clear();
        for (QDockWidget *d : std::as_const(m_docks))
            m_windowsMenu->addAction(d->toggleViewAction());
        m_windowsMenu->addSeparator();
        m_windowsMenu->addMenu(m_layoutsMenu);
    });
    m_layoutsMenu = new QMenu(this);
    connect(m_layoutsMenu, &QMenu::aboutToShow, this, [this] {
        m_layoutsMenu->clear();
        m_layoutsMenu->addAction(tr("Automation"), this, [this] { applyLayout(QStringLiteral("automation")); });
        m_layoutsMenu->addAction(tr("Live presenter"), this, [this] { applyLayout(QStringLiteral("live")); });
        m_layoutsMenu->addAction(tr("Compact"), this, [this] { applyLayout(QStringLiteral("compact")); });
        // Perfis salvos pelo usuário.
        QSettings &s = m_station.settings();
        s.beginGroup(QStringLiteral("layout_profiles"));
        const QStringList profiles = s.childKeys();
        s.endGroup();
        if (!profiles.isEmpty())
            m_layoutsMenu->addSeparator();
        for (const QString &p : profiles)
            m_layoutsMenu->addAction(p, this, [this, p] {
                restoreState(m_station.settings().value(QStringLiteral("layout_profiles/") + p).toByteArray(), kLayoutVersion);
            });
        m_layoutsMenu->addSeparator();
        m_layoutsMenu->addAction(m_actSaveLayout);
    });
    m_actSaveLayout = new QAction(this);
    connect(m_actSaveLayout, &QAction::triggered, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Save layout"), tr("Profile name:"), QLineEdit::Normal, QString(), &ok);
        if (ok && !name.isEmpty())
            m_station.settings().setValue(QStringLiteral("layout_profiles/") + name, saveState(kLayoutVersion));
    });

    m_helpMenu = bar->addMenu(QString());
    // Manual instalado (share/brstream/manual); rodando do build, o da pasta docs/.
    auto openDoc = [this](const QString &file) {
        QString path = StationPaths::sharedDir() + QStringLiteral("/manual/") + file;
#ifdef BRSTREAM_SOURCE_LOCALES
        if (!QFileInfo::exists(path))
            path = QStringLiteral(BRSTREAM_SOURCE_LOCALES "/../docs/") + file;
#endif
        if (!QFileInfo::exists(path) || !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            QMessageBox::information(this, tr("User manual"), tr("The manual was not found at %1").arg(path));
    };
    m_actManual = m_helpMenu->addAction(QString(), this, [openDoc] { openDoc(QStringLiteral("manual.md")); });
    m_actPalGuide = m_helpMenu->addAction(QString(), this, [openDoc] { openDoc(QStringLiteral("pal.md")); });
    m_helpMenu->addSeparator();
    m_actAbout = m_helpMenu->addAction(QString(), this, [this] {
        QMessageBox::about(this, tr("About BrStream"),
                           tr("<b>BrStream %1</b><br>Radio automation for Linux.<br>License: GPL-3.0-or-later.")
                                   .arg(QStringLiteral(BRSTREAM_VERSION))
                               + QStringLiteral("<br>Copyright © 2026 Anderson Marques"));
    });
}

bool MainWindow::typingInTextField() const
{
    QWidget *f = QApplication::focusWidget();
    if (!f)
        return false;
    if (qobject_cast<QLineEdit *>(f) || qobject_cast<QAbstractSpinBox *>(f) || qobject_cast<QTextEdit *>(f)
        || qobject_cast<QPlainTextEdit *>(f) || qobject_cast<QKeySequenceEdit *>(f))
        return true;
    if (auto *c = qobject_cast<QComboBox *>(f))
        return c->isEditable();
    return false;
}

void MainWindow::togglePlayPause(int p)
{
    QueueManager &q = m_station.player(p);
    const EngineSnapshot &s = m_station.snapshot();
    const DeckState st = s.decks[p][s.currentDeck[p]].state;
    if (st == DeckState::Playing || st == DeckState::Fading)
        q.pause();
    else
        q.play();
}

void MainWindow::nudgeCrossfader(float delta) { m_station.setCrossfader(m_station.crossfader() + delta, 100); }

void MainWindow::createShortcuts()
{
    auto sc = [this](const QKeySequence &k, auto fn) {
        auto *s = new QShortcut(k, this, nullptr, nullptr, Qt::WindowShortcut);
        connect(s, &QShortcut::activated, this, fn);
    };
    sc(Qt::Key_F1, [this] { togglePlayPause(0); });
    sc(Qt::Key_F2, [this] { togglePlayPause(1); });
    sc(Qt::Key_F3, [this] { m_players[0]->outputSelector()->popup(); });
    sc(Qt::Key_F4, [this] { m_players[1]->outputSelector()->popup(); });
    sc(Qt::Key_F5, [this] { m_station.player(0).next(); });
    sc(Qt::Key_F6, [this] { m_station.player(1).next(); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_Left), [this] { nudgeCrossfader(-0.1f); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_Right), [this] { nudgeCrossfader(+0.1f); });
    sc(QKeySequence(Qt::CTRL | Qt::Key_Down), [this] { m_station.setCrossfader(0.0f, 100); });
    // 1–9 e 0: vinhetas 1 a 10 da página ativa (não enquanto se digita).
    for (int i = 0; i < 10; ++i) {
        const int key = i < 9 ? Qt::Key_1 + i : Qt::Key_0;
        sc(QKeySequence(key), [this, i] {
            if (!typingInTextField())
                m_sfx->triggerIndex(i);
        });
    }
}

void MainWindow::rebuildLanguagesMenu()
{
    // Varre as pastas na hora: um arquivo novo aparece sem reiniciar (seção 13.5).
    m_langMenu->clear();
    LanguageManager &lm = m_station.languages();
    auto *group = new QActionGroup(m_langMenu);
    for (const LanguageInfo &l : lm.scan()) {
        QString text = l.nativeName;
        if (l.percent >= 0 && l.code != QLatin1String("en"))
            text += QStringLiteral(" (%1%)").arg(l.percent);
        QAction *a = m_langMenu->addAction(text);
        a->setData(l.code);
        a->setCheckable(true);
        a->setChecked(l.code == lm.current());
        a->setEnabled(l.valid);
        if (!l.valid)
            a->setToolTip(l.error);
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, code = l.code] {
            QString err;
            if (!m_station.languages().apply(code, &err))
                QMessageBox::warning(this, QStringLiteral("Languages"), err);
        });
    }
    m_langMenu->setToolTipsVisible(true);
    m_langMenu->addSeparator();
    m_langMenu->addAction(tr("Open translations folder"), this, [this] {
        QDir().mkpath(m_station.languages().userDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_station.languages().userDir()));
    });
}

void MainWindow::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QMainWindow::changeEvent(e);
}

void MainWindow::retranslateUi()
{
    setWindowTitle(tr("BrStream"));
    m_fileMenu->setTitle(tr("&File"));
    for (int p = 0; p < 2; ++p) {
        m_actAddFiles[p]->setText(tr("Add files to Player %1…").arg(p + 1));
        m_actOpenPlaylist[p]->setText(tr("Open playlist in Player %1…").arg(p + 1));
    }
    // "Languages" sempre em inglês, com o nome no idioma atual ao lado.
    const QString local = tr("Languages");
    m_langMenu->setTitle(local == QLatin1String("Languages") ? QStringLiteral("Languages")
                                                             : QStringLiteral("Languages / ") + local);
    m_actBackup->setText(tr("Export settings and database…"));
    m_actQuit->setText(tr("&Quit"));
    m_libMenu->setTitle(tr("&Library"));
    m_actImportFolder->setText(tr("Import folder…"));
    m_actImportFiles->setText(tr("Import files or playlist…"));
    m_actVerify->setText(tr("Verify library"));
    m_autoMenu->setTitle(tr("&Automation"));
    m_actAutoDj->setText(tr("Auto DJ"));
    m_streamMenu->setTitle(tr("&Broadcast"));
    m_actServer->setText(tr("Encoders…"));
    m_actConnect->setText(m_station.streaming() ? tr("Stop all encoders") : tr("Start all encoders"));
    m_actRecord->setText(tr("Record to file"));
    m_toolsMenu->setTitle(tr("&Tools"));
    m_actSettings->setText(tr("Settings…"));
    m_windowsMenu->setTitle(tr("&Windows"));
    m_layoutsMenu->setTitle(tr("Layouts"));
    m_actSaveLayout->setText(tr("Save current layout as…"));
    m_helpMenu->setTitle(tr("&Help"));
    m_actManual->setText(tr("User manual"));
    m_actPalGuide->setText(tr("PAL scripts guide"));
    m_actAbout->setText(tr("About BrStream"));
    const QString titles[] = {tr("Player 1"), tr("Player 2"), tr("Mixer"), tr("Voice FX"), tr("Jingles"),
                              tr("Library"), tr("Playlists"), tr("History"), tr("Log"), tr("Air processing (DSP)"),
                              tr("Encoders"), tr("Schedule"), tr("Clockwheels"), tr("Scripts")};
    for (int i = 0; i < m_docks.size() && i < int(std::size(titles)); ++i)
        m_docks[i]->setWindowTitle(titles[i]);
    updateStatusBar();
}

void MainWindow::updateStatusBar()
{
    m_statusAuto->setText(m_station.autoDjEnabled() ? tr("Auto DJ: on (Player %1)").arg(m_station.autoDjPlayer() + 1)
                                                    : tr("Auto DJ: off"));
    int on = 0, running = 0;
    for (const EncoderConfig &e : m_encoderCache) {
        if (!m_station.encoderRunning(e.id))
            continue;
        ++running;
        on += m_station.encoderStats(e.id).state == StreamOutput::State::Connected;
    }
    if (m_station.encoderRunning(-1)) {
        ++running;
        on += m_station.encoderStats(-1).state == StreamOutput::State::Connected;
    }
    if (running > 0)
        m_statusStream->setText(tr("Encoders: %1 of %2 on air — listeners: %3 (peak %4)")
                                    .arg(on)
                                    .arg(running)
                                    .arg(m_station.listeners())
                                    .arg(m_station.listenerPeak()));
    else
        m_statusStream->setText(tr("No encoder"));
    const EngineSnapshot &s = m_station.snapshot();
    m_statusEngine->setText(tr("%1 | engine CPU %2% | underruns %3 | xruns %4")
                                .arg(m_station.backendName())
                                .arg(int(s.cpuLoad * 100.0f))
                                .arg(s.underruns)
                                .arg(m_station.xruns()));
}

void MainWindow::configureStream()
{
    // O painel Encoders; sem nenhum encoder, já abre o cadastro do primeiro.
    if (QDockWidget *d = findChild<QDockWidget *>(QStringLiteral("encoders"))) {
        d->show();
        d->raise();
    }
    if (m_station.encoders().empty())
        m_encoders->addEncoder();
}

void MainWindow::toggleStream()
{
    if (m_station.streaming()) {
        m_station.stopAllEncoders();
    } else if (m_station.encoders().empty()) {
        configureStream();
    } else {
        QStringList errors;
        if (m_station.startAllEncoders(&errors) == 0 || !errors.isEmpty())
            QMessageBox::warning(this, tr("Broadcast"),
                                 tr("Could not start the encoder: %1").arg(errors.join(QLatin1Char('\n'))));
    }
    retranslateUi();
}

void MainWindow::toggleRecording()
{
    if (m_station.recording()) {
        m_station.stopRecording();
    } else {
        QSettings &s = m_station.settings();
        QString err;
        const QString dir = s.value(QStringLiteral("recording/dir"), QDir::homePath() + QStringLiteral("/Gravações")).toString();
        if (!m_station.startRecording(dir, s.value(QStringLiteral("recording/split_hourly"), false).toBool(), &err))
            QMessageBox::warning(this, tr("Recording"), err);
    }
    const QSignalBlocker b(m_actRecord);
    m_actRecord->setChecked(m_station.recording());
}

void MainWindow::exportBackup()
{
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export settings and database"),
        QDir::homePath() + QStringLiteral("/brstream-backup-%1.tar.gz").arg(QDate::currentDate().toString(Qt::ISODate)),
        tr("Archive (*.tar.gz)"));
    if (file.isEmpty())
        return;
    m_station.saveStateNow();
    const QFileInfo cfg(m_station.paths().settingsFile);
    const QFileInfo data(m_station.paths().dataDir);
    QProcess tar;
    tar.start(QStringLiteral("tar"), {QStringLiteral("-czf"), file, QStringLiteral("-C"), cfg.absolutePath(), cfg.fileName(),
                                      QStringLiteral("-C"), data.absolutePath(), data.fileName()});
    tar.waitForFinished(120000);
    if (tar.exitCode() != 0)
        QMessageBox::warning(this, tr("Export"), QString::fromUtf8(tar.readAllStandardError()));
    else
        statusBar()->showMessage(tr("Backup saved to %1").arg(file), 6000);
}

void MainWindow::editTrack(int64_t trackId, const QString &path)
{
    TrackEditor dlg(m_station, trackId, path, this);
    dlg.exec();
}

void MainWindow::onRecoveryAvailable()
{
    const auto rec = m_station.pendingRecovery();
    QStringList lines;
    for (const auto &r : rec)
        lines << tr("Player %1: %2 (at %3)").arg(r.player + 1).arg(r.entry.displayName(), formatDuration(r.positionMs));
    const auto answer = QMessageBox::question(
        this, tr("Recovery"), tr("These tracks were interrupted. Resume them where they stopped?\n\n%1").arg(lines.join(QLatin1Char('\n'))));
    m_station.resolveRecovery(answer == QMessageBox::Yes);
}

void MainWindow::onAutoDjOutputWarning(int player)
{
    // O Auto DJ só funciona com streaming (seção 5.3.1).
    if (QMessageBox::question(this, tr("Auto DJ"),
                              tr("Player %1 is not going to the stream. Switch it back to \"Main card + Streaming\"?").arg(player + 1))
        == QMessageBox::Yes)
        m_station.setPlayerOutput(player, QStringLiteral("main_stream"), true);
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    const bool busy = m_station.player(0).isPlaying() || m_station.player(1).isPlaying() || m_station.streaming();
    if (confirmOnClose && busy
        && QMessageBox::question(this, tr("Quit BrStream"), tr("Audio is playing or on the air. Quit anyway?"))
               != QMessageBox::Yes) {
        e->ignore();
        return;
    }
    m_station.settings().setValue(QStringLiteral("layouts/last"), saveState(kLayoutVersion));
    m_station.settings().setValue(QStringLiteral("layouts/geometry"), saveGeometry());
    m_station.saveStateNow();
    e->accept();
}

} // namespace brs
