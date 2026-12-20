// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — clockwheels (seção 7.4): editor de slots com arrastar para
// reordenar, "simular hora" (fila de exemplo sem tocar) e a grade semanal.
#pragma once

#include <QDialog>
#include <QWidget>

#include "automation/Rotation.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTabWidget;
class QTimeEdit;

namespace brs {

class Station;

class SlotDialog : public QDialog {
    Q_OBJECT
public:
    SlotDialog(Station &station, const ClockSlot &slot, QWidget *parent = nullptr);
    ClockSlot slot() const;
    static QString methodLabel(SelectionMethod m);

private:
    void sync();
    ClockSlot m_slot;
    QComboBox *m_type;
    QComboBox *m_category;
    QComboBox *m_method;
    QCheckBox *m_ownRules;
    QCheckBox *m_enforce;
    QSpinBox *m_title, *m_artist, *m_album;
    QLineEdit *m_playlist;
    QPushButton *m_browse;
    QSpinBox *m_count;
};

class ClockwheelPanel : public QWidget {
    Q_OBJECT
public:
    explicit ClockwheelPanel(Station &station, QWidget *parent = nullptr);

    // Para os testes e o menu.
    QListWidget *clockList() const { return m_clocks; }
    QListWidget *slotList() const { return m_slots; }
    QTableWidget *grid() const { return m_grid; }
    QTableWidget *simulation() const { return m_sim; }
    QComboBox *gridClock() const { return m_gridClock; }
    void refresh();
    int64_t currentClockId() const;
    void selectClock(int64_t id);
    void simulateHour(const QDateTime &start);
    void applyToGridSelection(int64_t clockId);
    void addSlot(const ClockSlot &s);
    QString slotText(const ClockSlot &s) const;

protected:
    void changeEvent(QEvent *e) override;

private:
    void retranslateUi();
    void loadSlots();
    void saveSlotsFromList();
    void refreshGrid();
    void updateActive();

    Station &m_station;
    QTabWidget *m_tabs;
    QListWidget *m_clocks;
    QPushButton *m_new, *m_rename, *m_dup, *m_delete, *m_default;
    QListWidget *m_slots;
    QPushButton *m_addCat, *m_addPl, *m_editSlot, *m_removeSlot;
    QTimeEdit *m_simHour;
    QPushButton *m_simulate;
    QTableWidget *m_sim;
    QLabel *m_simTotals;
    QSpinBox *m_forceMinutes;
    QPushButton *m_force, *m_unforce;
    QLabel *m_active;
    QTableWidget *m_grid;
    QComboBox *m_gridClock;
    QPushButton *m_gridApply, *m_gridClear;
    bool m_loading = false;
};

} // namespace brs
