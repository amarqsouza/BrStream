// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/ElidedLabel.h"

#include <QPainter>
#include <QStyle>

namespace brs {

ElidedLabel::ElidedLabel(QWidget *parent) : QLabel(parent)
{
    setWordWrap(false);
    setTextFormat(Qt::PlainText);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
}

void ElidedLabel::setFullText(const QString &text)
{
    if (text == this->text())
        return;
    setText(text);
    updateTip();
}

// Altura de uma linha, com ou sem texto: o painel não pula quando a faixa muda.
static int lineHeight(const QLabel *l)
{
    const QMargins m = l->contentsMargins();
    return l->fontMetrics().height() + m.top() + m.bottom() + 2 * l->margin();
}

QSize ElidedLabel::minimumSizeHint() const
{
    // Cabe em qualquer largura: o texto encurta em vez de empurrar o painel.
    return {fontMetrics().averageCharWidth() * 3, lineHeight(this)};
}

QSize ElidedLabel::sizeHint() const
{
    return {std::min(fontMetrics().horizontalAdvance(text()) + 4, fontMetrics().averageCharWidth() * 40), lineHeight(this)};
}

void ElidedLabel::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const QRect r = contentsRect();
    const QString shown = fontMetrics().elidedText(text(), Qt::ElideRight, r.width());
    style()->drawItemText(&p, r, int(alignment()) | Qt::TextSingleLine, palette(), isEnabled(), shown, foregroundRole());
}

void ElidedLabel::resizeEvent(QResizeEvent *e)
{
    QLabel::resizeEvent(e);
    updateTip();
}

void ElidedLabel::updateTip()
{
    const bool cut = fontMetrics().horizontalAdvance(text()) > contentsRect().width();
    setToolTip(cut ? text() : QString());
}

} // namespace brs
