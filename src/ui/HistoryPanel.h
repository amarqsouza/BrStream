// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — histórico: faixas tocadas com hora, player e ouvintes; exportar CSV.
#pragma once

#include <QWidget>

class QDateEdit;
class QPushButton;
class QTableWidget;

namespace brs {

class Station;

class HistoryPanel : public QWidget {
    Q_OBJECT
public:
    explicit HistoryPanel(Station &station, QWidget *parent = nullptr);
    void refresh();
    QTableWidget *table() const { return m_table; }

protected:
    void changeEvent(QEvent *e) override;

private:
    Station &m_station;
    QDateEdit *m_from;
    QDateEdit *m_to;
    QPushButton *m_export;
    QTableWidget *m_table;
};

} // namespace brs
