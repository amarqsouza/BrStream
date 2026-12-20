// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — painel DSP (seção 13.2): cada bloco com bypass, parâmetros e
// medidores de redução de ganho; presets incluídos e do usuário.
#pragma once

#include <QWidget>

#include <array>

#include "dsp/DspChain.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTimer;

namespace brs {

class Station;

class DspPanel : public QWidget {
    Q_OBJECT
public:
    explicit DspPanel(Station &station, QWidget *parent = nullptr);
    QComboBox *presetCombo() const { return m_preset; }
    QGroupBox *limiterBox() const { return m_limBox; }
    DspParams paramsFromUi() const;
    void loadFromStation();

protected:
    void changeEvent(QEvent *e) override;

private:
    void retranslateUi();
    void apply();
    void updateMeters();
    void rebuildPresets();

    Station &m_station;
    bool m_loading = false;
    QTimer *m_debounce;
    QComboBox *m_preset;
    QPushButton *m_save;
    QPushButton *m_delete;
    QGroupBox *m_eqBox;
    std::array<QCheckBox *, DspParams::kEqBands> m_eqOn{};
    std::array<QComboBox *, DspParams::kEqBands> m_eqType{};
    std::array<QDoubleSpinBox *, DspParams::kEqBands> m_eqFreq{};
    std::array<QDoubleSpinBox *, DspParams::kEqBands> m_eqGain{};
    std::array<QDoubleSpinBox *, DspParams::kEqBands> m_eqQ{};
    QGroupBox *m_agcBox;
    QDoubleSpinBox *m_agcTarget;
    QDoubleSpinBox *m_agcMax;
    QDoubleSpinBox *m_agcRelease;
    QLabel *m_agcGain;
    QGroupBox *m_compBox;
    QSpinBox *m_bands;
    std::array<QDoubleSpinBox *, DspParams::kMaxBands - 1> m_xo{};
    std::array<QDoubleSpinBox *, DspParams::kMaxBands> m_thr{}, m_ratio{}, m_att{}, m_rel{}, m_makeup{};
    std::array<QProgressBar *, DspParams::kMaxBands> m_bandGr{};
    QGroupBox *m_limBox;
    QDoubleSpinBox *m_ceiling;
    QDoubleSpinBox *m_limRelease;
    QProgressBar *m_limGr;
    std::array<QLabel *, 16> m_labels{};
};

} // namespace brs
