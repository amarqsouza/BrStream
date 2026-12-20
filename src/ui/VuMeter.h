// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — VU de pico + RMS, estéreo, em dB.
#pragma once

#include <QWidget>

namespace brs {

class VuMeter : public QWidget {
    Q_OBJECT
public:
    explicit VuMeter(Qt::Orientation o = Qt::Vertical, QWidget *parent = nullptr);
    void setLevels(float peakL, float peakR, float rmsL, float rmsR);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    Qt::Orientation m_orient;
    float m_peak[2]{0, 0};
    float m_rms[2]{0, 0};
    float m_hold[2]{0, 0};
    qint64 m_holdAt[2]{0, 0};
};

} // namespace brs
