// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — Agenda (Event Scheduler, seção 10): lista de eventos, próximo
// disparo e o editor com todos os gatilhos e ações.
#pragma once

#include <QDialog>
#include <QWidget>

#include "automation/EventScheduler.h"

class QCheckBox;
class QComboBox;
class QDateEdit;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QTimeEdit;

namespace brs {

class Station;

class EventDialog : public QDialog {
    Q_OBJECT
public:
    EventDialog(Station &station, const ScheduledEvent &e, QWidget *parent = nullptr);
    ScheduledEvent event() const;
    static QString actionLabel(ScheduledEvent::Action a);

    // Para os testes.
    QComboBox *actionCombo() const { return m_action; }
    QComboBox *repeatCombo() const { return m_repeat; }

private:
    void syncVisibility();
    Station &m_station;
    ScheduledEvent m_event;
    QLineEdit *m_name;
    QCheckBox *m_enabled;
    QComboBox *m_repeat;
    QTimeEdit *m_time;
    QDateEdit *m_date;
    QWidget *m_days;
    QCheckBox *m_day[7];
    QSpinBox *m_every;
    QCheckBox *m_missed;
    QComboBox *m_action;
    QComboBox *m_player;
    QLineEdit *m_path;
    QPushButton *m_browse;
    QCheckBox *m_replace;
    QCheckBox *m_play;
    QCheckBox *m_interrupt;
    QComboBox *m_ref;
    QSpinBox *m_minutes;
};

class AgendaPanel : public QWidget {
    Q_OBJECT
public:
    explicit AgendaPanel(Station &station, QWidget *parent = nullptr);
    QTableWidget *table() const { return m_table; }
    void refresh();
    void addEvent(const ScheduledEvent &prefill = {});
    void editSelected();

    static QString triggerText(const ScheduledEvent &e);
    static QString actionText(Station &station, const ScheduledEvent &e);

protected:
    void changeEvent(QEvent *e) override;

private:
    void retranslateUi();
    int64_t selectedId() const;

    Station &m_station;
    QTableWidget *m_table;
    QPushButton *m_add, *m_edit, *m_remove, *m_runNow;
};

} // namespace brs
