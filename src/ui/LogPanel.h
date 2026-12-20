// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — eventos do sistema com filtro por nível (seção 13.2).
#pragma once

#include <QWidget>

class QComboBox;
class QListWidget;

namespace brs {

class LogPanel : public QWidget {
    Q_OBJECT
public:
    explicit LogPanel(QWidget *parent = nullptr);
    void append(const QString &level, const QString &text);
    int count() const;

protected:
    void changeEvent(QEvent *e) override;

private:
    void applyFilter();
    QComboBox *m_level;
    QListWidget *m_list;
};

} // namespace brs
