// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — painel de um player (seção 13.2): faixa de saída com o dropdown,
// faixa atual, forma de onda, tempos, próxima, fader, VU, transporte, loop,
// "Ouvir" e, logo abaixo, a fila do próprio player.
#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QToolButton;

namespace brs {

class Station;
class OutputSelector;
class QueueModel;
class QueueView;
class VuMeter;
class WaveformView;
class ElidedLabel;

// Fader: 0..1000 → -∞..+6 dB (dB lineares nos 1000 passos).
float faderToGain(int v);
int gainToFader(double g);
QString gainLabel(double g);

class PlayerPanel : public QWidget {
    Q_OBJECT
public:
    PlayerPanel(Station &station, int player, QWidget *parent = nullptr);

    int player() const { return m_player; }
    QueueView *queueView() const { return m_queueView; }
    QueueModel *queueModel() const { return m_model; }
    OutputSelector *outputSelector() const { return m_output; }
    // Botões do deck (ícones duotone; o texto vai na dica e no nome acessível).
    QToolButton *playButton() const { return m_play; }
    QToolButton *pauseButton() const { return m_pause; }
    QToolButton *stopButton() const { return m_stop; }
    QToolButton *nextButton() const { return m_nextBtn; }
    QToolButton *loopButton() const { return m_loop; }
    QToolButton *listenButton() const { return m_listen; }
    WaveformView *waveform() const { return m_wave; }
    QSlider *fader() const { return m_fader; }

    void addFiles();
    void addFolder();
    void openPlaylist();
    void savePlaylist();

Q_SIGNALS:
    void editTrackRequested(int64_t trackId, const QString &path);

protected:
    void changeEvent(QEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    void retranslateUi();
    void fitEndCombo();
    void updateFromSnapshot();
    void syncControls();

    Station &m_station;
    int m_player;
    OutputSelector *m_output;
    ElidedLabel *m_title;
    ElidedLabel *m_artist;
    WaveformView *m_wave;
    QLabel *m_elapsed;
    QLabel *m_remaining;
    QLabel *m_intro;
    ElidedLabel *m_next;
    QLabel *m_xfLabel;
    QLabel *m_duckLabel;
    VuMeter *m_vu;
    QSlider *m_fader;
    QLabel *m_faderLabel;
    QToolButton *m_play;
    QToolButton *m_pause;
    QToolButton *m_stop;
    QToolButton *m_nextBtn;
    QToolButton *m_loop;
    QToolButton *m_listen;
    QToolButton *m_openPl;
    QToolButton *m_savePl;
    QueueView *m_queueView;
    QueueModel *m_model;
    QComboBox *m_endAction;
    QCheckBox *m_stopOther;
    QSpinBox *m_stopOtherFade;
    QLabel *m_endLabel;
    QLabel *m_footer;
    QString m_waveFor;
};

} // namespace brs
