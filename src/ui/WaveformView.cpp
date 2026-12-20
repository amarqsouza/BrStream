// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/WaveformView.h"

#include <QDateTime>

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace brs {

namespace {
const QColor kMarkerColors[] = {QColor(76, 175, 80), QColor(255, 193, 7), QColor(255, 112, 67), QColor(229, 57, 53)};
const char *kMarkerNames[] = {"IN", "INTRO", "FADE", "OUT"};
} // namespace

WaveformView::WaveformView(QWidget *parent) : QWidget(parent) { setMouseTracking(true); }

void WaveformView::setPeaks(const QByteArray &peaks, int perSecond)
{
    m_peaks = peaks;
    m_perSecond = std::max(1, perSecond);
    if (m_duration <= 0 && !peaks.isEmpty())
        m_duration = int64_t(peaks.size()) * 1000 / m_perSecond;
    update();
}

void WaveformView::setDurationMs(int64_t ms)
{
    m_duration = std::max<int64_t>(0, ms);
    update();
}

void WaveformView::setSeekable(bool on)
{
    m_seekable = on;
    setCursor(on ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setMouseTracking(on || m_editable);
}

void WaveformView::setPositionMs(int64_t ms)
{
    if (m_holdMs >= 0) {
        if (QDateTime::currentMSecsSinceEpoch() < m_holdUntil && ms >= 0 && std::llabs(ms - m_holdMs) > 1000)
            return; // ainda a posição de antes da busca
        m_holdMs = -1;
    }
    if (ms == m_position)
        return;
    m_position = ms;
    update();
}

void WaveformView::setMarker(Marker m, int64_t ms)
{
    m_markers[size_t(m)] = ms;
    update();
}

int64_t WaveformView::msAt(int x) const
{
    if (width() <= 0 || m_duration <= 0)
        return 0;
    return std::clamp<int64_t>(int64_t(x) * m_duration / width(), 0, m_duration);
}

int WaveformView::xAt(int64_t ms) const
{
    if (m_duration <= 0)
        return 0;
    return int(ms * width() / m_duration);
}

void WaveformView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(24, 26, 30));
    const int h = height(), mid = h / 2;
    if (!m_peaks.isEmpty() && m_duration > 0) {
        p.setPen(QColor(90, 160, 230));
        const int n = int(m_peaks.size());
        for (int x = 0; x < width(); ++x) {
            const int a = int(int64_t(x) * n / std::max(1, width()));
            const int b = std::max(a + 1, int(int64_t(x + 1) * n / std::max(1, width())));
            int pk = 0;
            for (int i = a; i < std::min(b, n); ++i)
                pk = std::max(pk, int(uint8_t(m_peaks[i])));
            const int y = pk * (mid - 1) / 255;
            p.drawLine(x, mid - y, x, mid + y);
        }
    } else {
        p.setPen(QColor(70, 70, 70));
        p.drawLine(0, mid, width(), mid);
    }
    // Áreas fora do cue_in/cue_out escurecidas.
    if (m_markers[CueIn] > 0)
        p.fillRect(QRect(0, 0, xAt(m_markers[CueIn]), h), QColor(0, 0, 0, 120));
    if (m_markers[CueOut] >= 0)
        p.fillRect(QRect(xAt(m_markers[CueOut]), 0, width(), h), QColor(0, 0, 0, 120));
    QFont f = font();
    f.setPointSizeF(std::max(6.0, f.pointSizeF() * 0.75));
    p.setFont(f);
    for (int m = 0; m < MarkerCount; ++m) {
        if (m_markers[size_t(m)] < 0)
            continue;
        const int x = xAt(m_markers[size_t(m)]);
        p.setPen(QPen(kMarkerColors[m], 2));
        p.drawLine(x, 0, x, h);
        p.drawText(QPoint(x + 3, 10 + (m % 2) * 11), QString::fromLatin1(kMarkerNames[m]));
    }
    if (m_position >= 0 && !m_scrubbing) {
        p.setPen(QPen(Qt::white, 2));
        const int x = xAt(m_position);
        p.drawLine(x, 0, x, h);
    }
    if (m_scrubbing && m_scrubMs >= 0) {
        // Arrastando: a agulha segue o mouse e mostra o tempo do ponto.
        const int x = xAt(m_scrubMs);
        p.setPen(QPen(QColor(0xff, 0xd5, 0x4f), 2));
        p.drawLine(x, 0, x, h);
        const QString t = QStringLiteral("%1:%2").arg(m_scrubMs / 60000).arg((m_scrubMs / 1000) % 60, 2, 10, QLatin1Char('0'));
        QFont f = font();
        f.setBold(true);
        p.setFont(f);
        const QRect box = p.fontMetrics().boundingRect(t).adjusted(-4, -2, 4, 2);
        QRect r = box.translated(x + 6 - box.left(), 2 - box.top());
        if (r.right() > width())
            r.moveRight(x - 6);
        p.fillRect(r, QColor(0, 0, 0, 190));
        p.drawText(r, Qt::AlignCenter, t);
    }
}

void WaveformView::mousePressEvent(QMouseEvent *e)
{
    const int x = int(e->position().x());
    if (m_seekable && !m_editable && e->button() == Qt::LeftButton && m_duration > 0) {
        m_scrubbing = true;
        m_scrubMs = std::clamp<int64_t>(msAt(x), 0, m_duration);
        setCursor(Qt::ClosedHandCursor);
        update();
        return;
    }
    if (m_editable) {
        int best = -1, dist = 8;
        for (int m = 0; m < MarkerCount; ++m)
            if (m_markers[size_t(m)] >= 0 && std::abs(xAt(m_markers[size_t(m)]) - x) < dist) {
                best = m;
                dist = std::abs(xAt(m_markers[size_t(m)]) - x);
            }
        m_dragging = best;
        if (best >= 0)
            return;
    }
    Q_EMIT clicked(msAt(x));
}

void WaveformView::mouseMoveEvent(QMouseEvent *e)
{
    if (m_scrubbing) {
        m_scrubMs = std::clamp<int64_t>(msAt(int(e->position().x())), 0, m_duration);
        update();
        return;
    }
    if (m_dragging < 0) {
        if (m_editable) {
            bool near = false;
            for (int m = 0; m < MarkerCount; ++m)
                near |= m_markers[size_t(m)] >= 0 && std::abs(xAt(m_markers[size_t(m)]) - int(e->position().x())) < 8;
            setCursor(near ? Qt::SizeHorCursor : Qt::ArrowCursor);
        }
        return;
    }
    m_markers[size_t(m_dragging)] = msAt(int(e->position().x()));
    update();
}

void WaveformView::mouseReleaseEvent(QMouseEvent *)
{
    if (m_scrubbing) {
        m_scrubbing = false;
        setCursor(Qt::PointingHandCursor);
        Q_EMIT seekRequested(m_scrubMs);
        // A agulha fica no ponto pedido até a posição do motor chegar lá.
        m_position = m_scrubMs;
        m_holdMs = m_scrubMs;
        m_holdUntil = QDateTime::currentMSecsSinceEpoch() + 1000;
        update();
        return;
    }
    if (m_dragging >= 0)
        Q_EMIT markerMoved(m_dragging, m_markers[size_t(m_dragging)]);
    m_dragging = -1;
}

} // namespace brs
