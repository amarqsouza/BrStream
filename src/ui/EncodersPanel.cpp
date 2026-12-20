// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/EncodersPanel.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "app/Station.h"
#include "ui/QueueModel.h"
#include "ui/StreamDialog.h"

namespace brs {

EncodersPanel::EncodersPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QVBoxLayout(this);
    m_table = new QTableWidget(0, 6, this);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    root->addWidget(m_table, 1);
    auto *bar = new QHBoxLayout;
    m_add = new QPushButton(this);
    m_edit = new QPushButton(this);
    m_remove = new QPushButton(this);
    m_start = new QPushButton(this);
    m_stop = new QPushButton(this);
    m_startAll = new QPushButton(this);
    m_stopAll = new QPushButton(this);
    for (QPushButton *b : {m_add, m_edit, m_remove, m_start, m_stop})
        bar->addWidget(b);
    bar->addStretch(1);
    bar->addWidget(m_startAll);
    bar->addWidget(m_stopAll);
    root->addLayout(bar);
    m_listeners = new QLabel(this);
    root->addWidget(m_listeners);

    connect(m_add, &QPushButton::clicked, this, &EncodersPanel::addEncoder);
    connect(m_edit, &QPushButton::clicked, this, &EncodersPanel::editSelected);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, &EncodersPanel::editSelected);
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const int64_t id = selectedId();
        if (id >= 0 && QMessageBox::question(this, tr("Remove encoder"), tr("Remove the selected encoder?")) == QMessageBox::Yes) {
            m_station.removeEncoder(id);
            refresh();
        }
    });
    connect(m_start, &QPushButton::clicked, this, [this] {
        QString err;
        if (selectedId() >= 0 && !m_station.startEncoder(selectedId(), &err))
            QMessageBox::warning(this, tr("Encoder"), err);
        refresh();
    });
    connect(m_stop, &QPushButton::clicked, this, [this] {
        m_station.stopEncoder(selectedId());
        refresh();
    });
    connect(m_startAll, &QPushButton::clicked, this, [this] {
        QStringList errors;
        m_station.startAllEncoders(&errors);
        if (!errors.isEmpty())
            QMessageBox::warning(this, tr("Encoders"), errors.join(QLatin1Char('\n')));
        refresh();
    });
    connect(m_stopAll, &QPushButton::clicked, this, [this] {
        m_station.stopAllEncoders();
        refresh();
    });
    connect(&station, &Station::encodersChanged, this, &EncodersPanel::refresh);
    connect(&station, &Station::listenersChanged, this, &EncodersPanel::updateStatus);
    auto *t = new QTimer(this);
    t->setInterval(1000);
    connect(t, &QTimer::timeout, this, &EncodersPanel::updateStatus);
    t->start();
    retranslateUi();
}

void EncodersPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void EncodersPanel::retranslateUi()
{
    m_table->setHorizontalHeaderLabels({tr("Name"), tr("Format"), tr("Server"), tr("Status"), tr("Rate"), tr("Connected")});
    m_add->setText(tr("Add…"));
    m_edit->setText(tr("Configure…"));
    m_remove->setText(tr("Remove"));
    //: Button: start the selected encoder (a verb).
    m_start->setText(tr("Start"));
    m_stop->setText(tr("Stop"));
    m_startAll->setText(tr("Start all"));
    m_stopAll->setText(tr("Stop all"));
    refresh();
}

int64_t EncodersPanel::selectedId() const
{
    const int r = m_table->currentRow();
    return r >= 0 && m_table->item(r, 0) ? m_table->item(r, 0)->data(Qt::UserRole).toLongLong() : -1;
}

void EncodersPanel::refresh()
{
    const int64_t sel = selectedId();
    const auto list = m_station.encoders();
    m_table->setRowCount(int(list.size()));
    for (int i = 0; i < int(list.size()); ++i) {
        const EncoderConfig &e = list[size_t(i)];
        auto *name = new QTableWidgetItem(e.name);
        name->setData(Qt::UserRole, qlonglong(e.id));
        m_table->setItem(i, 0, name);
        m_table->setItem(i, 1, new QTableWidgetItem(QStringLiteral("%1 %2 kbps").arg(Station::formatLabel(e.format)).arg(e.bitrateKbps)));
        m_table->setItem(i, 2, new QTableWidgetItem(e.target.toDisplayUrl()));
        for (int c = 3; c < 6; ++c)
            m_table->setItem(i, c, new QTableWidgetItem);
        if (e.id == sel)
            m_table->selectRow(i);
    }
    updateStatus();
}

void EncodersPanel::updateStatus()
{
    for (int i = 0; i < m_table->rowCount(); ++i) {
        const int64_t id = m_table->item(i, 0)->data(Qt::UserRole).toLongLong();
        QString state = tr("stopped"), rate, up;
        QColor color(120, 120, 120);
        if (m_station.encoderRunning(id)) {
            const auto st = m_station.encoderStats(id);
            switch (st.state) {
            case StreamOutput::State::Connected:
                state = tr("on air");
                color = QColor(46, 125, 50);
                rate = QStringLiteral("%1 kbps").arg(st.kbps, 0, 'f', 0);
                up = formatDuration(st.connectedForMs);
                break;
            case StreamOutput::State::Connecting: state = tr("connecting"); color = QColor(249, 168, 37); break;
            case StreamOutput::State::Retrying:
                state = tr("retrying: %1").arg(st.lastError);
                color = st.retryingForMs > 60000 ? QColor(198, 40, 40) : QColor(249, 168, 37);
                break;
            case StreamOutput::State::Standby: state = tr("standby"); color = QColor(84, 110, 122); break;
            case StreamOutput::State::Stopped: break;
            }
        }
        m_table->item(i, 3)->setText(state);
        m_table->item(i, 3)->setForeground(color);
        m_table->item(i, 4)->setText(rate);
        m_table->item(i, 5)->setText(up);
    }
    m_listeners->setText(tr("Listeners: %1 (peak %2)").arg(m_station.listeners()).arg(m_station.listenerPeak()));
}

void EncodersPanel::addEncoder()
{
    EncoderConfig e;
    e.name = tr("Encoder %1").arg(m_station.encoders().size() + 1);
    EncoderDialog dlg(e, m_station.encoderFormats(), this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    EncoderConfig c = dlg.config();
    m_station.saveEncoder(c);
    refresh();
}

void EncodersPanel::editSelected()
{
    const int64_t id = selectedId();
    for (const EncoderConfig &e : m_station.encoders()) {
        if (e.id != id)
            continue;
        EncoderDialog dlg(e, m_station.encoderFormats(), this);
        if (dlg.exec() != QDialog::Accepted)
            return;
        EncoderConfig c = dlg.config();
        m_station.saveEncoder(c);
        // Mudar formato ou taxa reinicia só este encoder (seção 12.0).
        if (m_station.encoderRunning(id)) {
            m_station.stopEncoder(id);
            m_station.startEncoder(id);
        }
        refresh();
        return;
    }
}

} // namespace brs
