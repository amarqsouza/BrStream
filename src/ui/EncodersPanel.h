// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — painel Encoders (seção 13.2): lista com status, iniciar/parar, configurar.
#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QTableWidget;

namespace brs {

class Station;

class EncodersPanel : public QWidget {
    Q_OBJECT
public:
    explicit EncodersPanel(Station &station, QWidget *parent = nullptr);
    QTableWidget *table() const { return m_table; }
    void refresh();
    void addEncoder();
    void editSelected();

protected:
    void changeEvent(QEvent *e) override;

private:
    void retranslateUi();
    void updateStatus();
    int64_t selectedId() const;

    Station &m_station;
    QTableWidget *m_table;
    QPushButton *m_add, *m_edit, *m_remove, *m_start, *m_stop, *m_startAll, *m_stopAll;
    QLabel *m_listeners;
};

} // namespace brs
