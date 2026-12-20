// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — forma de onda com a posição atual e os marcadores cue_in, intro,
// fade_out e cue_out (arrastáveis no editor de faixa, seção 13.3).
#pragma once

#include <QByteArray>
#include <QWidget>

#include <array>
#include <cstdint>

namespace brs {

class WaveformView : public QWidget {
    Q_OBJECT
public:
    enum Marker { CueIn = 0, Intro = 1, FadeOut = 2, CueOut = 3, MarkerCount = 4 };

    explicit WaveformView(QWidget *parent = nullptr);
    void setPeaks(const QByteArray &peaks, int perSecond = 100);
    void setDurationMs(int64_t ms);
    void setPositionMs(int64_t ms);
    void setMarker(Marker m, int64_t ms); // < 0 = sem marcador
    int64_t marker(Marker m) const { return m_markers[size_t(m)]; }
    void setEditable(bool on) { m_editable = on; }
    // Como num player comum: clicar pula para o ponto, arrastar move a agulha até soltar.
    void setSeekable(bool on);
    bool scrubbing() const { return m_scrubbing; }
    QSize sizeHint() const override { return {400, 60}; }
    QSize minimumSizeHint() const override { return {80, 24}; }

    int64_t msAt(int x) const;
    int xAt(int64_t ms) const;

Q_SIGNALS:
    void markerMoved(int marker, int64_t ms);
    void clicked(int64_t ms);
    void seekRequested(int64_t ms);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;

private:
    QByteArray m_peaks;
    int m_perSecond = 100;
    int64_t m_duration = 0;
    int64_t m_position = -1;
    std::array<int64_t, MarkerCount> m_markers{-1, -1, -1, -1};
    bool m_editable = false;
    int m_dragging = -1;
    bool m_seekable = false;
    bool m_scrubbing = false;
    int64_t m_scrubMs = -1;
    int64_t m_holdMs = -1;      // depois de soltar: segura a agulha no ponto pedido…
    qint64 m_holdUntil = 0;     // …até o motor chegar lá (ou 1 s)
};

} // namespace brs
