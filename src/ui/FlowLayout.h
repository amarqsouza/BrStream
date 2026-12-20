// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — layout que põe os itens lado a lado e quebra para a linha de
// baixo quando falta largura (opções da fila em painéis estreitos ou em
// idiomas de texto longo). Itens com alinhamento à direita ficam encostados
// na margem direita da linha.
#pragma once

#include <QLayout>
#include <QList>

namespace brs {

class FlowLayout : public QLayout {
public:
    explicit FlowLayout(QWidget *parent = nullptr, int hSpacing = 12, int vSpacing = 2);
    ~FlowLayout() override;

    void addItem(QLayoutItem *item) override;
    int count() const override;
    QLayoutItem *itemAt(int index) const override;
    QLayoutItem *takeAt(int index) override;
    Qt::Orientations expandingDirections() const override;
    bool hasHeightForWidth() const override;
    int heightForWidth(int width) const override;
    QSize minimumSize() const override;
    QSize sizeHint() const override;
    void setGeometry(const QRect &rect) override;

private:
    int doLayout(const QRect &rect, bool apply) const;
    QList<QLayoutItem *> m_items;
    int m_h, m_v;
};

} // namespace brs
