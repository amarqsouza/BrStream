// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/IconGallery.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

#include <cmath>
#include <vector>

#include <functional>

namespace brs::icons {

namespace {

using Painter = std::function<void(QPainter &, const QColor &)>;

// Todos desenhados num quadro de 100 × 100.
struct Entry {
    const char *name;
    const char *label;
    Painter paint;
};

QPen pen(const QColor &c, double w) { return QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); }

const std::vector<Entry> &gallery()
{
    static const std::vector<Entry> g = {
        {"microphone", QT_TRANSLATE_NOOP("Icons", "microphone"),
         [](QPainter &p, const QColor &c) {
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawRoundedRect(QRectF(36, 10, 28, 50), 14, 14);
             p.setBrush(Qt::NoBrush);
             p.setPen(pen(c, 7));
             p.drawArc(QRectF(24, 30, 52, 44), 180 * 16, 180 * 16);
             p.drawLine(QPointF(50, 74), QPointF(50, 88));
             p.drawLine(QPointF(34, 90), QPointF(66, 90));
         }},
        {"note", QT_TRANSLATE_NOOP("Icons", "music note"),
         [](QPainter &p, const QColor &c) {
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawEllipse(QRectF(18, 62, 30, 22));
             p.drawEllipse(QRectF(56, 54, 30, 22));
             p.setPen(pen(c, 7));
             p.drawLine(QPointF(45, 72), QPointF(45, 20));
             p.drawLine(QPointF(83, 64), QPointF(83, 12));
             p.drawLine(QPointF(45, 20), QPointF(83, 12));
         }},
        {"bell", QT_TRANSLATE_NOOP("Icons", "bell"),
         [](QPainter &p, const QColor &c) {
             QPainterPath b;
             b.moveTo(20, 74);
             b.cubicTo(30, 66, 26, 22, 50, 20);
             b.cubicTo(74, 22, 70, 66, 80, 74);
             b.closeSubpath();
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawPath(b);
             p.drawEllipse(QRectF(42, 74, 16, 14));
             p.drawEllipse(QRectF(45, 10, 10, 10));
         }},
        {"applause", QT_TRANSLATE_NOOP("Icons", "applause"),
         [](QPainter &p, const QColor &c) {
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.save();
             p.translate(42, 58);
             p.rotate(-25);
             p.drawRoundedRect(QRectF(-14, -30, 28, 52), 12, 12);
             p.restore();
             p.save();
             p.translate(60, 60);
             p.rotate(20);
             p.drawRoundedRect(QRectF(-14, -30, 28, 52), 12, 12);
             p.restore();
             p.setPen(pen(c, 5));
             p.drawLine(QPointF(22, 18), QPointF(28, 28));
             p.drawLine(QPointF(50, 10), QPointF(50, 22));
             p.drawLine(QPointF(78, 18), QPointF(72, 28));
         }},
        {"clock", QT_TRANSLATE_NOOP("Icons", "clock"),
         [](QPainter &p, const QColor &c) {
             p.setPen(pen(c, 8));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QRectF(14, 14, 72, 72));
             p.drawLine(QPointF(50, 50), QPointF(50, 28));
             p.drawLine(QPointF(50, 50), QPointF(66, 60));
         }},
        {"horn", QT_TRANSLATE_NOOP("Icons", "air horn"),
         [](QPainter &p, const QColor &c) {
             QPainterPath h;
             h.moveTo(22, 44);
             h.lineTo(78, 18);
             h.lineTo(78, 82);
             h.lineTo(22, 56);
             h.closeSubpath();
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawPath(h);
             p.drawRoundedRect(QRectF(10, 40, 16, 20), 4, 4);
         }},
        {"star", QT_TRANSLATE_NOOP("Icons", "star"),
         [](QPainter &p, const QColor &c) {
             QPainterPath s;
             for (int i = 0; i < 10; ++i) {
                 const double r = i % 2 ? 18 : 42;
                 const double a = qDegreesToRadians(-90.0 + i * 36.0);
                 const QPointF pt(50 + r * std::cos(a), 54 + r * std::sin(a));
                 i ? s.lineTo(pt) : s.moveTo(pt);
             }
             s.closeSubpath();
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawPath(s);
         }},
        {"heart", QT_TRANSLATE_NOOP("Icons", "heart"),
         [](QPainter &p, const QColor &c) {
             QPainterPath h;
             h.moveTo(50, 86);
             h.cubicTo(8, 56, 14, 14, 50, 32);
             h.cubicTo(86, 14, 92, 56, 50, 86);
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawPath(h);
         }},
        {"lightning", QT_TRANSLATE_NOOP("Icons", "lightning"),
         [](QPainter &p, const QColor &c) {
             QPainterPath l;
             l.moveTo(58, 8);
             l.lineTo(24, 56);
             l.lineTo(48, 56);
             l.lineTo(40, 92);
             l.lineTo(76, 40);
             l.lineTo(52, 40);
             l.closeSubpath();
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawPath(l);
         }},
        {"megaphone", QT_TRANSLATE_NOOP("Icons", "megaphone"),
         [](QPainter &p, const QColor &c) {
             QPainterPath m;
             m.moveTo(16, 40);
             m.lineTo(70, 16);
             m.lineTo(70, 84);
             m.lineTo(16, 60);
             m.closeSubpath();
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawPath(m);
             p.setPen(pen(c, 6));
             p.drawLine(QPointF(30, 64), QPointF(38, 86));
             p.drawArc(QRectF(70, 30, 18, 40), -60 * 16, 120 * 16);
         }},
        {"headphones", QT_TRANSLATE_NOOP("Icons", "headphones"),
         [](QPainter &p, const QColor &c) {
             p.setPen(pen(c, 8));
             p.setBrush(Qt::NoBrush);
             p.drawArc(QRectF(16, 16, 68, 68), 0, 180 * 16);
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawRoundedRect(QRectF(12, 48, 20, 34), 6, 6);
             p.drawRoundedRect(QRectF(68, 48, 20, 34), 6, 6);
         }},
        {"radio", QT_TRANSLATE_NOOP("Icons", "radio"),
         [](QPainter &p, const QColor &c) {
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawRoundedRect(QRectF(10, 32, 80, 54), 8, 8);
             p.setPen(pen(c, 5));
             p.drawLine(QPointF(30, 32), QPointF(70, 12));
             p.setPen(Qt::NoPen);
             p.setBrush(Qt::black);
             p.drawEllipse(QRectF(54, 44, 28, 28));
             p.drawRect(QRectF(20, 46, 26, 6));
             p.drawRect(QRectF(20, 60, 26, 6));
         }},
        {"smile", QT_TRANSLATE_NOOP("Icons", "smile"),
         [](QPainter &p, const QColor &c) {
             p.setPen(pen(c, 7));
             p.setBrush(Qt::NoBrush);
             p.drawEllipse(QRectF(12, 12, 76, 76));
             p.drawArc(QRectF(30, 34, 40, 34), 200 * 16, 140 * 16);
             p.setBrush(c);
             p.drawEllipse(QRectF(34, 34, 6, 8));
             p.drawEllipse(QRectF(60, 34, 6, 8));
         }},
        {"drum", QT_TRANSLATE_NOOP("Icons", "drum"),
         [](QPainter &p, const QColor &c) {
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawRect(QRectF(18, 42, 64, 34));
             p.drawEllipse(QRectF(18, 66, 64, 20));
             p.setBrush(Qt::black);
             p.drawEllipse(QRectF(18, 32, 64, 20));
             p.setPen(pen(c, 5));
             p.drawLine(QPointF(30, 8), QPointF(46, 38));
             p.drawLine(QPointF(70, 8), QPointF(54, 38));
         }},
        {"trumpet", QT_TRANSLATE_NOOP("Icons", "fanfare"),
         [](QPainter &p, const QColor &c) {
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawRect(QRectF(10, 44, 52, 12));
             QPainterPath b;
             b.moveTo(60, 50);
             b.lineTo(90, 26);
             b.lineTo(90, 74);
             b.closeSubpath();
             p.drawPath(b);
             p.drawRect(QRectF(26, 32, 6, 14));
             p.drawRect(QRectF(38, 32, 6, 14));
         }},
        {"sun", QT_TRANSLATE_NOOP("Icons", "weather"),
         [](QPainter &p, const QColor &c) {
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawEllipse(QRectF(32, 32, 36, 36));
             p.setPen(pen(c, 6));
             for (int i = 0; i < 8; ++i) {
                 const double a = qDegreesToRadians(i * 45.0);
                 p.drawLine(QPointF(50 + 26 * std::cos(a), 50 + 26 * std::sin(a)),
                            QPointF(50 + 40 * std::cos(a), 50 + 40 * std::sin(a)));
             }
         }},
        {"news", QT_TRANSLATE_NOOP("Icons", "news"),
         [](QPainter &p, const QColor &c) {
             p.setPen(pen(c, 6));
             p.setBrush(Qt::NoBrush);
             p.drawRoundedRect(QRectF(14, 18, 72, 64), 6, 6);
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawRect(QRectF(24, 28, 24, 20));
             p.drawRect(QRectF(54, 30, 24, 5));
             p.drawRect(QRectF(54, 42, 24, 5));
             p.drawRect(QRectF(24, 56, 54, 5));
             p.drawRect(QRectF(24, 68, 54, 5));
         }},
        {"car", QT_TRANSLATE_NOOP("Icons", "traffic"),
         [](QPainter &p, const QColor &c) {
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             QPainterPath body;
             body.moveTo(10, 66);
             body.lineTo(14, 48);
             body.lineTo(30, 46);
             body.lineTo(40, 30);
             body.lineTo(66, 30);
             body.lineTo(78, 46);
             body.lineTo(90, 50);
             body.lineTo(90, 66);
             body.closeSubpath();
             p.drawPath(body);
             p.setBrush(Qt::black);
             p.drawEllipse(QRectF(20, 58, 18, 18));
             p.drawEllipse(QRectF(64, 58, 18, 18));
         }},
        {"phone", QT_TRANSLATE_NOOP("Icons", "phone"),
         [](QPainter &p, const QColor &c) {
             p.setPen(pen(c, 14));
             p.setBrush(Qt::NoBrush);
             p.drawArc(QRectF(20, 20, 60, 60), 200 * 16, 140 * 16);
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawRoundedRect(QRectF(12, 44, 22, 28), 6, 6);
             p.drawRoundedRect(QRectF(66, 44, 22, 28), 6, 6);
         }},
        {"play", QT_TRANSLATE_NOOP("Icons", "play"),
         [](QPainter &p, const QColor &c) {
             QPainterPath t;
             t.moveTo(30, 18);
             t.lineTo(82, 50);
             t.lineTo(30, 82);
             t.closeSubpath();
             p.setBrush(c);
             p.setPen(Qt::NoPen);
             p.drawPath(t);
         }},
        {"siren", QT_TRANSLATE_NOOP("Icons", "siren"),
         [](QPainter &p, const QColor &c) {
             p.setPen(Qt::NoPen);
             p.setBrush(c);
             p.drawChord(QRectF(26, 26, 48, 60), 0, 180 * 16);
             p.drawRect(QRectF(20, 70, 60, 12));
             p.setPen(pen(c, 5));
             p.drawLine(QPointF(12, 30), QPointF(22, 36));
             p.drawLine(QPointF(88, 30), QPointF(78, 36));
             p.drawLine(QPointF(50, 8), QPointF(50, 18));
         }},
    };
    return g;
}

} // namespace

QStringList names()
{
    QStringList out;
    for (const auto &e : gallery())
        out << QString::fromLatin1(e.name);
    return out;
}

QString label(const QString &name)
{
    for (const auto &e : gallery())
        if (name == QLatin1String(e.name))
            return QCoreApplication::translate("Icons", e.label);
    return name;
}

bool isGalleryName(const QString &s) { return names().contains(s); }

QPixmap pixmap(const QString &nameOrPath, int size, const QColor &color)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    if (nameOrPath.isEmpty())
        return pm;
    for (const auto &e : gallery()) {
        if (nameOrPath == QLatin1String(e.name)) {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.scale(size / 100.0, size / 100.0);
            e.paint(p, color);
            return pm;
        }
    }
    // Imagem própria: recorta o centro em quadrado.
    QImageReader reader(nameOrPath);
    QImage img = reader.read();
    if (img.isNull())
        return pm;
    const int side = std::min(img.width(), img.height());
    img = img.copy((img.width() - side) / 2, (img.height() - side) / 2, side, side);
    return QPixmap::fromImage(img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

QIcon icon(const QString &nameOrPath, const QColor &color)
{
    QIcon i;
    for (int s : {16, 24, 32, 48, 64, 128})
        i.addPixmap(pixmap(nameOrPath, s, color));
    return i;
}

} // namespace brs::icons
