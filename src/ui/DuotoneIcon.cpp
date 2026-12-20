// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/DuotoneIcon.h"

#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace brs {

namespace {

class DuotoneEngine final : public QIconEngine {
public:
    DuotoneEngine(Glyph g, QColor c) : m_g(g), m_c(c) {}
    QIconEngine *clone() const override { return new DuotoneEngine(m_g, m_c); }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap pm(size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(&p, QRect(QPoint(0, 0), size), mode, state);
        return pm;
    }

    void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        const qreal side = std::min(rect.width(), rect.height());
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        // Sistema de coordenadas 24×24, centrado no retângulo.
        p->translate(rect.x() + (rect.width() - side) / 2.0, rect.y() + (rect.height() - side) / 2.0);
        p->scale(side / 24.0, side / 24.0);
        QColor c = m_c;
        if (mode == QIcon::Disabled)
            c = QColor(0x9e, 0x9e, 0x9e);
        else if (mode == QIcon::Active || mode == QIcon::Selected)
            c = c.lighter(115);
        QColor soft = c;
        soft.setAlphaF(state == QIcon::On ? 0.45 : 0.20);
        const bool off = m_g == Glyph::LoopOff;

        // Camada secundária: o disco.
        p->setPen(Qt::NoPen);
        p->setBrush(soft);
        p->drawEllipse(QRectF(1, 1, 22, 22));

        // Camada primária: o símbolo.
        QColor main = c;
        if (off)
            main.setAlphaF(0.55);
        p->setBrush(main);
        QPen stroke(main, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        switch (m_g) {
        case Glyph::Play: {
            QPainterPath t;
            t.moveTo(9.2, 6.8);
            t.lineTo(17.6, 12);
            t.lineTo(9.2, 17.2);
            t.closeSubpath();
            p->setPen(QPen(main, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->drawPath(t);
            break;
        }
        case Glyph::Pause:
            p->drawRoundedRect(QRectF(7.6, 7, 3.2, 10), 1, 1);
            p->drawRoundedRect(QRectF(13.2, 7, 3.2, 10), 1, 1);
            break;
        case Glyph::Stop:
            p->drawRoundedRect(QRectF(7.5, 7.5, 9, 9), 1.5, 1.5);
            break;
        case Glyph::Next: {
            QPainterPath t;
            t.moveTo(7.2, 7);
            t.lineTo(14.4, 12);
            t.lineTo(7.2, 17);
            t.closeSubpath();
            p->setPen(QPen(main, 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->drawPath(t);
            p->drawRoundedRect(QRectF(15.2, 7, 2.6, 10), 0.8, 0.8);
            break;
        }
        case Glyph::Loop:
        case Glyph::LoopOne:
        case Glyph::LoopOff: {
            // Duas setas formando o laço (⟲⟳).
            p->setBrush(Qt::NoBrush);
            p->setPen(stroke);
            QPainterPath top;
            top.moveTo(6.5, 13);
            top.lineTo(6.5, 10.5);
            top.quadTo(6.5, 8, 9, 8);
            top.lineTo(16.5, 8);
            QPainterPath bottom;
            bottom.moveTo(17.5, 11);
            bottom.lineTo(17.5, 13.5);
            bottom.quadTo(17.5, 16, 15, 16);
            bottom.lineTo(7.5, 16);
            p->drawPath(top);
            p->drawPath(bottom);
            p->setPen(Qt::NoPen);
            p->setBrush(main);
            QPainterPath a1;
            a1.moveTo(15.2, 5.6);
            a1.lineTo(18.6, 8);
            a1.lineTo(15.2, 10.4);
            a1.closeSubpath();
            QPainterPath a2;
            a2.moveTo(8.8, 13.6);
            a2.lineTo(5.4, 16);
            a2.lineTo(8.8, 18.4);
            a2.closeSubpath();
            p->drawPath(a1);
            p->drawPath(a2);
            if (m_g == Glyph::LoopOne) {
                QFont f;
                f.setPixelSize(7);
                f.setBold(true);
                p->setFont(f);
                p->setPen(main);
                p->drawText(QRectF(8, 8.6, 8, 7), Qt::AlignCenter, QStringLiteral("1"));
            }
            if (off) { // cortado: repetição desligada
                p->setPen(QPen(main, 2.0, Qt::SolidLine, Qt::RoundCap));
                p->drawLine(QPointF(5.5, 18.5), QPointF(18.5, 5.5));
            }
            break;
        }
        case Glyph::Headphones: {
            p->setBrush(Qt::NoBrush);
            p->setPen(stroke);
            QPainterPath band;
            band.moveTo(6.2, 14.5);
            band.lineTo(6.2, 12.5);
            band.cubicTo(6.2, 5.8, 17.8, 5.8, 17.8, 12.5);
            band.lineTo(17.8, 14.5);
            p->drawPath(band);
            p->setPen(Qt::NoPen);
            p->setBrush(main);
            p->drawRoundedRect(QRectF(5, 13, 4, 5.6), 1.4, 1.4);
            p->drawRoundedRect(QRectF(15, 13, 4, 5.6), 1.4, 1.4);
            break;
        }
        case Glyph::FolderOpen: {
            p->drawRoundedRect(QRectF(5.5, 7.5, 5.5, 3), 1, 1);
            QPainterPath f;
            f.addRoundedRect(QRectF(5.5, 9, 13, 8.5), 1.4, 1.4);
            p->drawPath(f);
            break;
        }
        case Glyph::Save: {
            QPainterPath d;
            d.addRoundedRect(QRectF(6, 6, 12, 12), 1.6, 1.6);
            QPainterPath hole;
            hole.addRect(QRectF(8.5, 6, 6, 3.6));
            hole.addRoundedRect(QRectF(8.5, 12.2, 7, 4.2), 0.8, 0.8);
            p->drawPath(d.subtracted(hole));
            break;
        }
        }
        p->restore();
    }

private:
    Glyph m_g;
    QColor m_c;
};

} // namespace

QIcon duotoneIcon(Glyph g, const QColor &color) { return QIcon(new DuotoneEngine(g, color)); }

} // namespace brs
