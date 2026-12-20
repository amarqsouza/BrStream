// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — mixer (seção 13.2): crossfader entre os players com trava no
// centro, faders independentes de Player 1, Player 2, SFX, Mic e Line (com a
// saída e a redução do ducking de cada um), Master separado e os VUs.
#pragma once

#include <QSlider>
#include <QWidget>

#include <array>

class QCheckBox;
class QComboBox;
class QLabel;

namespace brs {

class Station;
class InputSelector;
class VuMeter;

// Crossfader: trava magnética no centro (±3%) e duplo clique centraliza.
class CrossfaderSlider : public QSlider {
    Q_OBJECT
public:
    explicit CrossfaderSlider(QWidget *parent = nullptr);
    // Posição em -1..+1.
    float position() const { return float(value()) / 1000.0f; }

protected:
    void mouseDoubleClickEvent(QMouseEvent *e) override;
};

class MixerPanel : public QWidget {
    Q_OBJECT
public:
    explicit MixerPanel(Station &station, QWidget *parent = nullptr);
    CrossfaderSlider *crossfader() const { return m_xf; }
    QSlider *fader(int source) const { return m_strips[size_t(source)].fader; }
    QSlider *master() const { return m_master; }
    QComboBox *lineInputSelector() const;

protected:
    void changeEvent(QEvent *e) override;

private:
    struct Strip {
        QLabel *name = nullptr;
        QSlider *fader = nullptr;
        QLabel *gain = nullptr;
        QLabel *output = nullptr;
        QLabel *duck = nullptr;
        VuMeter *vu = nullptr;
    };
    void retranslateUi();
    void updateFromSnapshot();
    void syncFromStation();

    Station &m_station;
    CrossfaderSlider *m_xf;
    QLabel *m_xfLeft;
    QLabel *m_xfRight;
    QLabel *m_xfValue;
    QComboBox *m_xfCurve;
    QCheckBox *m_xfMonitors;
    std::array<Strip, 5> m_strips; // Player 1, Player 2, SFX, Mic, Line
    QSlider *m_master;
    QLabel *m_masterLabel;
    QLabel *m_masterGain;
    VuMeter *m_vuStream;
    VuMeter *m_vuMain;
    QLabel *m_vuStreamLabel;
    QLabel *m_vuMainLabel;
    QLabel *m_lineInputLabel;
    InputSelector *m_lineInput; // entrada física do canal Linha (seção 5.3)
};

} // namespace brs
