// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/HistoryPanel.h"

#include <QDateEdit>
#include <QEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "app/Station.h"

namespace brs {

HistoryPanel::HistoryPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QVBoxLayout(this);
    auto *bar = new QHBoxLayout;
    m_from = new QDateEdit(QDate::currentDate(), this);
    m_to = new QDateEdit(QDate::currentDate(), this);
    m_from->setCalendarPopup(true);
    m_to->setCalendarPopup(true);
    m_export = new QPushButton(this);
    bar->addWidget(m_from);
    bar->addWidget(m_to);
    bar->addStretch(1);
    bar->addWidget(m_export);
    root->addLayout(bar);
    m_table = new QTableWidget(this);
    m_table->setColumnCount(6);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    root->addWidget(m_table, 1);
    connect(m_from, &QDateEdit::dateChanged, this, &HistoryPanel::refresh);
    connect(m_to, &QDateEdit::dateChanged, this, &HistoryPanel::refresh);
    connect(m_export, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, tr("Export history"), QStringLiteral("historico.csv"),
                                                       tr("CSV (*.csv)"));
        if (f.isEmpty())
            return;
        QString err;
        const int64_t from = QDateTime(m_from->date(), QTime(0, 0)).toMSecsSinceEpoch();
        const int64_t to = QDateTime(m_to->date().addDays(1), QTime(0, 0)).toMSecsSinceEpoch();
        if (!m_station.library().exportHistoryCsv(f, from, to, &err))
            QMessageBox::warning(this, tr("Export history"), err);
    });
    connect(&station, &Station::trackStarted, this, [this] { QTimer::singleShot(200, this, &HistoryPanel::refresh); });
    QEvent ev(QEvent::LanguageChange);
    changeEvent(&ev);
}

void HistoryPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange) {
        m_export->setText(tr("Export CSV…"));
        m_table->setHorizontalHeaderLabels(
            {tr("Time"), tr("Player"), tr("Source"), tr("Artist"), tr("Title"), tr("Listeners")});
        refresh();
    }
    QWidget::changeEvent(e);
}

void HistoryPanel::refresh()
{
    if (!m_table)
        return;
    const int64_t from = QDateTime(m_from->date(), QTime(0, 0)).toMSecsSinceEpoch();
    const int64_t to = QDateTime(m_to->date().addDays(1), QTime(0, 0)).toMSecsSinceEpoch();
    const auto rows = m_station.library().history(from, to, 5000);
    m_table->setRowCount(int(rows.size()));
    const bool h24 = m_station.settings().value(QStringLiteral("general/clock_24h"), true).toBool();
    for (int i = 0; i < int(rows.size()); ++i) {
        const HistoryRecord &h = rows[size_t(i)];
        const QDateTime t = QDateTime::fromMSecsSinceEpoch(h.startedAt);
        const QString when = QLocale().toString(t.date(), QLocale::ShortFormat) + QLatin1Char(' ')
                             + QLocale().toString(t.time(), h24 ? QStringLiteral("HH:mm:ss") : QStringLiteral("h:mm:ss AP"));
        m_table->setItem(i, 0, new QTableWidgetItem(when));
        m_table->setItem(i, 1, new QTableWidgetItem(QString::number(h.player)));
        m_table->setItem(i, 2, new QTableWidgetItem(h.source));
        m_table->setItem(i, 3, new QTableWidgetItem(h.artist));
        m_table->setItem(i, 4, new QTableWidgetItem(h.title));
        m_table->setItem(i, 5, new QTableWidgetItem(h.listeners >= 0 ? QString::number(h.listeners) : QString()));
    }
}

} // namespace brs
