// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — janela principal (seção 13.1): cabeçalho fixo, painéis acopláveis,
// menus, atalhos (13.4), layouts prontos e o menu Languages (13.5).
#pragma once

#include <QDeadlineTimer>
#include <QMainWindow>

#include <memory>
#include <vector>

#include "library/Library.h"

class QAction;
class QDockWidget;
class QLabel;
class QToolBar;
class QMenu;

namespace brs {

class Station;
class Logger;
class HeaderBar;
class PlayerPanel;
class MixerPanel;
class VoiceFxPanel;
class SfxPanel;
class LibraryPanel;
class PlaylistsPanel;
class HistoryPanel;
class LogPanel;
class DspPanel;
class EncodersPanel;
class AgendaPanel;
class ClockwheelPanel;
class ScriptsPanel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(Station &station, Logger *logger = nullptr, QWidget *parent = nullptr);
    ~MainWindow() override;

    PlayerPanel *playerPanel(int p) const { return m_players[p]; }
    MixerPanel *mixer() const { return m_mixer; }
    VoiceFxPanel *voiceFx() const { return m_voice; }
    SfxPanel *sfx() const { return m_sfx; }
    LibraryPanel *library() const { return m_library; }
    PlaylistsPanel *playlists() const { return m_playlists; }
    HistoryPanel *history() const { return m_history; }
    LogPanel *log() const { return m_log; }
    DspPanel *dsp() const { return m_dsp; }
    EncodersPanel *encodersPanel() const { return m_encoders; }
    AgendaPanel *agendaPanel() const { return m_agenda; }
    ClockwheelPanel *clockwheelPanel() const { return m_clockwheels; }
    ScriptsPanel *scriptsPanel() const { return m_scripts; }
    HeaderBar *header() const { return m_header; }
    QMenu *languagesMenu() const { return m_langMenu; }

    // Mostra a janela: maximizada na primeira vez, depois como o usuário deixou.
    void showInitial();

    // Layouts prontos: "automation", "live", "compact".
    void applyLayout(const QString &name);
    // Reconstrói o menu Languages a partir das pastas (ao abrir o menu).
    void rebuildLanguagesMenu();
    // Atalhos de teclado (também chamados pelos testes).
    void togglePlayPause(int p);
    void nudgeCrossfader(float delta);

    // Os testes desligam as perguntas.
    bool confirmOnClose = true;

protected:
    void changeEvent(QEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void showEvent(QShowEvent *e) override;

private:
    QDockWidget *addPanel(QWidget *w, const QString &objectName, Qt::DockWidgetArea area);
    void createMenus();
    void createShortcuts();
    void retranslateUi();
    void configureStream();
    void toggleStream();
    void toggleRecording();
    void exportBackup();
    void editTrack(int64_t trackId, const QString &path);
    void onRecoveryAvailable();
    void onAutoDjOutputWarning(int player);
    void updateStatusBar();
    bool typingInTextField() const;

    Station &m_station;
    Logger *m_logger;
    // Versão do layout salvo: estados de versões anteriores voltam ao padrão.
    static constexpr int kLayoutVersion = 2;
    void balanceDocks();
    void balanceHeights();
    int centralHeight() const;
    // Layout pronto ainda se ajustando ao tamanho da janela (até m_balanceUntil).
    bool m_balance = true;
    QDeadlineTimer m_balanceUntil{QDeadlineTimer::Forever};
    QString m_layoutName;
    QToolBar *m_headerStrip = nullptr;
    HeaderBar *m_header;
    PlayerPanel *m_players[2]{};
    MixerPanel *m_mixer;
    VoiceFxPanel *m_voice;
    SfxPanel *m_sfx;
    LibraryPanel *m_library;
    PlaylistsPanel *m_playlists;
    HistoryPanel *m_history;
    LogPanel *m_log;
    DspPanel *m_dsp;
    EncodersPanel *m_encoders;
    AgendaPanel *m_agenda;
    ClockwheelPanel *m_clockwheels;
    ScriptsPanel *m_scripts;
    std::vector<EncoderConfig> m_encoderCache;
    QList<QDockWidget *> m_docks;

    QMenu *m_fileMenu;
    QMenu *m_libMenu;
    QMenu *m_autoMenu;
    QMenu *m_streamMenu;
    QMenu *m_toolsMenu;
    QMenu *m_windowsMenu;
    QMenu *m_helpMenu;
    QMenu *m_langMenu;
    QMenu *m_layoutsMenu;
    QAction *m_actAddFiles[2]{};
    QAction *m_actOpenPlaylist[2]{};
    QAction *m_actBackup;
    QAction *m_actQuit;
    QAction *m_actImportFolder;
    QAction *m_actImportFiles;
    QAction *m_actVerify;
    QAction *m_actAutoDj;
    QAction *m_actServer;
    QAction *m_actConnect;
    QAction *m_actRecord;
    QAction *m_actSettings;
    QAction *m_actAbout;
    QAction *m_actManual;
    QAction *m_actPalGuide;
    QAction *m_actSaveLayout;
    QLabel *m_statusAuto;
    QLabel *m_statusStream;
    QLabel *m_statusEngine;
};

} // namespace brs
