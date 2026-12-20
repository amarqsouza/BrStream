// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — painel Voice FX (seções 5.6, 5.6.1 e 9.2): botão do mic (liga/desliga
// ou enquanto pressionado; Espaço com o foco no painel), ganho de entrada, fader,
// entrada (o microfone), saída, VU de entrada, ducking liga/desliga, profundidade
// por fonte e gate.
#pragma once

#include <QWidget>

#include <array>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;

namespace brs {

class Station;
class InputSelector;
class OutputSelector;
class VuMeter;

class VoiceFxPanel : public QWidget {
    Q_OBJECT
public:
    explicit VoiceFxPanel(Station &station, QWidget *parent = nullptr);
    QPushButton *micButton() const { return m_mic; }
    QSlider *gainSlider() const { return m_gain; }
    QSlider *fader() const { return m_fader; }
    QComboBox *inputSelector() const;

protected:
    void changeEvent(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;

private:
    void retranslateUi();
    void updateFromSnapshot();
    void sync();

    Station &m_station;
    QPushButton *m_mic;
    QCheckBox *m_holdMode;
    QLabel *m_gainLabel;
    QSlider *m_gain;
    QLabel *m_gainValue;
    QLabel *m_faderLabel;
    QSlider *m_fader;
    QLabel *m_faderValue;
    InputSelector *m_input;
    QLabel *m_inputLabel;
    OutputSelector *m_output;
    QLabel *m_outputLabel;
    VuMeter *m_vu;
    QCheckBox *m_duck;
    QCheckBox *m_gate;
    QLabel *m_depthTitle;
    std::array<QLabel *, 3> m_depthLabels{};
    std::array<QComboBox *, 3> m_depths{}; // Player 1, Player 2, SFX
};

} // namespace brs
