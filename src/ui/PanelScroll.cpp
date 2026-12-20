// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/PanelScroll.h"

#include <QEvent>
#include <QLayout>
#include <QStyle>
#include <QTimer>

#include <algorithm>

namespace brs {

PanelScroll::PanelScroll(QWidget *parent) : QScrollArea(parent)
{
    // O tamanho do painel é calculado aqui (fit), não pelo QScrollArea.
    setWidgetResizable(false);
    setFrameShape(QFrame::NoFrame);
    m_refit = new QTimer(this);
    m_refit->setSingleShot(true);
    m_refit->setInterval(0);
    connect(m_refit, &QTimer::timeout, this, &PanelScroll::fit);
}

void PanelScroll::setPanel(QWidget *panel)
{
    setWidget(panel);
    panel->installEventFilter(this);
    fit();
}

int PanelScroll::minimumHeightFor(int width) const
{
    QWidget *p = widget();
    int h = p->minimumSizeHint().height();
    if (QLayout *l = p->layout(); l && l->hasHeightForWidth())
        h = std::max(h, l->minimumHeightForWidth(width));
    return std::max(h, p->minimumHeight());
}

void PanelScroll::fit()
{
    QWidget *p = widget();
    if (!p)
        return;
    const QSize area = maximumViewportSize(); // sem barras de rolagem
    const int bar = style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, this);
    const int minW = std::max(p->minimumSizeHint().width(), p->minimumWidth());
    int w = std::max(area.width(), minW);
    int h = minimumHeightFor(w);
    int availH = area.height() - (w > area.width() ? bar : 0);
    if (h > availH) {
        // Vai aparecer a barra vertical: sobra menos largura.
        w = std::max(area.width() - bar, minW);
        h = minimumHeightFor(w);
        availH = area.height() - (w > area.width() - bar ? bar : 0);
    }
    const QSize target(w, std::max(h, availH));
    if (p->size() != target)
        p->resize(target);
}

void PanelScroll::resizeEvent(QResizeEvent *e)
{
    QScrollArea::resizeEvent(e);
    fit();
}

bool PanelScroll::eventFilter(QObject *o, QEvent *e)
{
    // O painel mudou o que precisa (texto traduzido, item mostrado/escondido).
    if (o == widget() && e->type() == QEvent::LayoutRequest)
        m_refit->start();
    return QScrollArea::eventFilter(o, e);
}

} // namespace brs
