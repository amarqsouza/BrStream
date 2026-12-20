// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/FlowLayout.h"

#include <QWidget>

#include <algorithm>

namespace brs {

FlowLayout::FlowLayout(QWidget *parent, int hSpacing, int vSpacing) : QLayout(parent), m_h(hSpacing), m_v(vSpacing)
{
    setContentsMargins(0, 0, 0, 0);
}

FlowLayout::~FlowLayout()
{
    while (QLayoutItem *item = takeAt(0))
        delete item;
}

void FlowLayout::addItem(QLayoutItem *item) { m_items.append(item); }
int FlowLayout::count() const { return int(m_items.size()); }
QLayoutItem *FlowLayout::itemAt(int index) const { return m_items.value(index); }

QLayoutItem *FlowLayout::takeAt(int index)
{
    if (index < 0 || index >= m_items.size())
        return nullptr;
    return m_items.takeAt(index);
}

Qt::Orientations FlowLayout::expandingDirections() const { return {}; }
bool FlowLayout::hasHeightForWidth() const { return true; }
int FlowLayout::heightForWidth(int width) const { return doLayout(QRect(0, 0, width, 0), false); }

QSize FlowLayout::minimumSize() const
{
    // A largura mínima é a do maior item: o resto quebra para baixo.
    QSize s;
    for (QLayoutItem *item : m_items)
        if (!item->isEmpty())
            s = s.expandedTo(item->minimumSize());
    const QMargins m = contentsMargins();
    return s + QSize(m.left() + m.right(), m.top() + m.bottom());
}

QSize FlowLayout::sizeHint() const
{
    // Tudo numa linha só.
    int w = 0, h = 0, n = 0;
    for (QLayoutItem *item : m_items) {
        if (item->isEmpty())
            continue;
        const QSize s = item->sizeHint();
        w += s.width() + (n++ ? m_h : 0);
        h = std::max(h, s.height());
    }
    const QMargins m = contentsMargins();
    return {w + m.left() + m.right(), h + m.top() + m.bottom()};
}

void FlowLayout::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);
    doLayout(rect, true);
}

int FlowLayout::doLayout(const QRect &rect, bool apply) const
{
    const QRect r = rect.marginsRemoved(contentsMargins());
    // Monta as linhas primeiro, para alinhar à direita os itens que pedem isso.
    struct Line { QList<QLayoutItem *> items; int width = 0; int height = 0; };
    QList<Line> lines(1);
    for (QLayoutItem *item : m_items) {
        if (item->isEmpty())
            continue;
        const QSize s = item->sizeHint().boundedTo(QSize(r.width(), QWIDGETSIZE_MAX)).expandedTo(item->minimumSize());
        Line &cur = lines.last();
        const int need = cur.items.isEmpty() ? s.width() : cur.width + m_h + s.width();
        if (!cur.items.isEmpty() && need > r.width()) {
            lines.append(Line());
            lines.last().items << item;
            lines.last().width = s.width();
            lines.last().height = s.height();
        } else {
            cur.items << item;
            cur.width = need;
            cur.height = std::max(cur.height, s.height());
        }
    }
    int y = r.y();
    for (const Line &line : std::as_const(lines)) {
        if (line.items.isEmpty())
            continue;
        int x = r.x();
        // Itens marcados com Qt::AlignRight vão para a direita da linha.
        int rightWidth = 0, nRight = 0;
        for (QLayoutItem *item : line.items)
            if (item->alignment() & Qt::AlignRight)
                rightWidth += item->sizeHint().width() + (nRight++ ? m_h : 0);
        int xr = r.right() + 1 - rightWidth;
        for (QLayoutItem *item : line.items) {
            QSize s = item->sizeHint().boundedTo(QSize(r.width(), QWIDGETSIZE_MAX)).expandedTo(item->minimumSize());
            const bool right = item->alignment() & Qt::AlignRight;
            int &px = right ? xr : x;
            if (right && px < x)
                px = x; // linha cheia: segue logo depois
            if (apply)
                item->setGeometry(QRect(QPoint(px, y + (line.height - s.height()) / 2), s));
            px += s.width() + m_h;
        }
        y += line.height + m_v;
    }
    return std::max(0, y - m_v - r.y()) + contentsMargins().top() + contentsMargins().bottom();
}

} // namespace brs
