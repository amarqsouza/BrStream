// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — área de rolagem dos painéis acopláveis. Só rola quando o painel
// não cabe nem no seu tamanho *mínimo*: o QScrollArea comum, quando algum item
// ajusta a altura à largura (texto com quebra de linha), passa a exigir a
// altura *preferida* e rola cedo demais, espremendo filas e listas.
#pragma once

#include <QScrollArea>

class QTimer;

namespace brs {

class PanelScroll : public QScrollArea {
    Q_OBJECT
public:
    explicit PanelScroll(QWidget *parent = nullptr);
    void setPanel(QWidget *panel);
    // Altura mínima do painel nesta largura (com as quebras de linha).
    int minimumHeightFor(int width) const;

protected:
    void resizeEvent(QResizeEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void fit();
    QTimer *m_refit;
};

} // namespace brs
