// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — rótulo de uma linha que encurta o texto com "…" quando falta
// largura (títulos e artistas das faixas). O texto inteiro fica na dica.
#pragma once

#include <QLabel>

namespace brs {

class ElidedLabel : public QLabel {
    Q_OBJECT
public:
    explicit ElidedLabel(QWidget *parent = nullptr);

    // Define o texto e a dica (o texto inteiro, quando não cabe).
    void setFullText(const QString &text);

    QSize minimumSizeHint() const override;
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    void updateTip();
};

} // namespace brs
