// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/VuMeter.h"

#include <QDateTime>
#include <QPainter>

#include <cmath>

namespace brs {

namespace {
constexpr float kMinDb = -60.0f;
float frac(float gain)
{
    if (gain <= 1e-6f)
        return 0.0f;
    const float db = 20.0f * std::log10(gain);
    return std::clamp((db - kMinDb) / -kMinDb, 0.0f, 1.0f);
}
} // namespace

VuMeter::VuMeter(Qt::Orientation o, QWidget *parent) : QWidget(parent), m_orient(o)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
}

QSize VuMeter::sizeHint() const { return m_orient == Qt::Vertical ? QSize(22, 160) : QSize(200, 14); }

void VuMeter::setLevels(float peakL, float peakR, float rmsL, float rmsR)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const float pk[2] = {peakL, peakR};
    for (int c = 0; c < 2; ++c) {
        m_peak[c] = pk[c];
        m_rms[c] = c == 0 ? rmsL : rmsR;
        if (pk[c] >= m_hold[c] || now - m_holdAt[c] > 1500) {
            m_hold[c] = pk[c];
            m_holdAt[c] = now;
        }
    }
    update();
}

void VuMeter::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(20, 20, 20));
    const bool vert = m_orient == Qt::Vertical;
    const int len = vert ? height() : width();
    const int thick = (vert ? width() : height()) / 2;
    for (int c = 0; c < 2; ++c) {
        auto bar = [&](float f) -> QRect {
            const int l = int(f * len);
            return vert ? QRect(c * thick + 1, height() - l, thick - 2, l) : QRect(0, c * thick + 1, l, thick - 2);
        };
        // Gradiente verde → amarelo (-12 dB) → vermelho (-3 dB).
        QLinearGradient g = vert ? QLinearGradient(0, height(), 0, 0) : QLinearGradient(0, 0, width(), 0);
        g.setColorAt(0.0, QColor(30, 170, 60));
        g.setColorAt(0.78, QColor(30, 170, 60));
        g.setColorAt(0.80, QColor(220, 200, 40));
        g.setColorAt(0.94, QColor(220, 200, 40));
        g.setColorAt(0.95, QColor(230, 50, 40));
        p.fillRect(bar(frac(m_peak[c])), QColor(60, 60, 60));
        p.fillRect(bar(frac(m_rms[c])), g);
        const float h = frac(m_hold[c]);
        const int pos = int(h * len);
        p.setPen(h > 0.95f ? QColor(255, 60, 50) : QColor(230, 230, 230));
        if (vert)
            p.drawLine(c * thick + 1, height() - pos, c * thick + thick - 2, height() - pos);
        else
            p.drawLine(pos, c * thick + 1, pos, c * thick + thick - 2);
    }
}

} // namespace brs
