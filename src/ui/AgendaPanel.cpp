// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/AgendaPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimeEdit>
#include <QTimer>
#include <QVBoxLayout>

#include "app/Station.h"

namespace brs {

using Action = ScheduledEvent::Action;
using Repeat = ScheduledEvent::Repeat;

QString EventDialog::actionLabel(Action a)
{
    switch (a) {
    case Action::LoadPlaylist: return tr("Load a playlist");
    case Action::InsertTrack: return tr("Insert a track at the top of the queue");
    case Action::InsertCategory: return tr("Insert a track from a category at the top of the queue");
    case Action::PlayNow: return tr("Play a track now");
    case Action::SetClockwheel: return tr("Switch the clockwheel");
    case Action::StartAutoDj: return tr("Turn Auto DJ on");
    case Action::StopAutoDj: return tr("Turn Auto DJ off");
    case Action::StartEncoder: return tr("Start an encoder");
    case Action::StopEncoder: return tr("Stop an encoder");
    case Action::StartRecording: return tr("Start recording");
    case Action::StopRecording: return tr("Stop recording");
    case Action::RunScript: return tr("Run a PAL script");
    case Action::Custom: return tr("Nothing (reminder only)");
    }
    return {};
}

EventDialog::EventDialog(Station &station, const ScheduledEvent &e, QWidget *parent)
    : QDialog(parent), m_station(station), m_event(e)
{
    setWindowTitle(tr("Event"));
    auto *form = new QFormLayout(this);
    m_name = new QLineEdit(e.name, this);
    m_enabled = new QCheckBox(tr("Enabled"), this);
    m_enabled->setChecked(e.enabled);
    // Gatilho
    m_repeat = new QComboBox(this);
    m_repeat->addItem(tr("Every day"), int(Repeat::Daily));
    m_repeat->addItem(tr("On these days of the week"), int(Repeat::Weekdays));
    m_repeat->addItem(tr("Once, on a date"), int(Repeat::Once));
    m_repeat->addItem(tr("Every N minutes"), int(Repeat::EveryMinutes));
    m_repeat->setCurrentIndex(std::max(0, m_repeat->findData(int(e.repeat))));
    m_time = new QTimeEdit(e.time.isValid() ? e.time : QTime::currentTime().addSecs(3600), this);
    m_time->setDisplayFormat(QStringLiteral("HH:mm:ss"));
    m_date = new QDateEdit(e.date.isValid() ? e.date : QDate::currentDate(), this);
    m_date->setCalendarPopup(true);
    m_days = new QWidget(this);
    auto *dl = new QHBoxLayout(m_days);
    dl->setContentsMargins(0, 0, 0, 0);
    for (int i = 0; i < 7; ++i) {
        m_day[i] = new QCheckBox(QLocale().dayName(i + 1, QLocale::ShortFormat), m_days);
        m_day[i]->setChecked(e.weekdays & (1 << i));
        dl->addWidget(m_day[i]);
    }
    m_every = new QSpinBox(this);
    m_every->setRange(1, 1440);
    m_every->setSuffix(tr(" min"));
    m_every->setValue(e.everyMinutes > 0 ? e.everyMinutes : 30);
    m_missed = new QCheckBox(tr("Run if missed (program was closed)"), this);
    m_missed->setChecked(e.runIfMissed);
    // Ação
    m_action = new QComboBox(this);
    for (Action a : ScheduledEvent::allActions())
        m_action->addItem(actionLabel(a), int(a));
    m_action->setCurrentIndex(std::max(0, m_action->findData(int(e.action))));
    m_player = new QComboBox(this);
    m_player->addItem(tr("Player 1"), 0);
    m_player->addItem(tr("Player 2"), 1);
    m_player->setCurrentIndex(e.player == 1 ? 1 : 0);
    m_path = new QLineEdit(e.path, this);
    m_browse = new QPushButton(tr("Browse…"), this);
    auto *pathRow = new QWidget(this);
    auto *pl = new QHBoxLayout(pathRow);
    pl->setContentsMargins(0, 0, 0, 0);
    pl->addWidget(m_path, 1);
    pl->addWidget(m_browse);
    m_replace = new QCheckBox(tr("Replace the queue (otherwise add to the end)"), this);
    m_replace->setChecked(e.replace);
    m_play = new QCheckBox(tr("Start playing"), this);
    m_play->setChecked(e.playNow);
    m_interrupt = new QCheckBox(tr("Interrupt (cut) instead of crossfading"), this);
    m_interrupt->setChecked(e.interrupt);
    m_ref = new QComboBox(this);
    m_minutes = new QSpinBox(this);
    m_minutes->setRange(0, 24 * 60);
    m_minutes->setSuffix(tr(" min"));
    m_minutes->setSpecialValueText(tr("until changed"));
    m_minutes->setValue(e.minutes);

    form->addRow(tr("Name"), m_name);
    form->addRow(QString(), m_enabled);
    form->addRow(tr("Repeat"), m_repeat);
    form->addRow(tr("Time"), m_time);
    form->addRow(tr("Date"), m_date);
    form->addRow(tr("Days"), m_days);
    form->addRow(tr("Every"), m_every);
    form->addRow(QString(), m_missed);
    form->addRow(tr("Action"), m_action);
    form->addRow(tr("Player"), m_player);
    form->addRow(tr("File"), pathRow);
    form->addRow(tr("Item"), m_ref);
    form->addRow(tr("For"), m_minutes);
    form->addRow(QString(), m_replace);
    form->addRow(QString(), m_play);
    form->addRow(QString(), m_interrupt);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(bb);

    connect(m_repeat, &QComboBox::currentIndexChanged, this, &EventDialog::syncVisibility);
    connect(m_action, &QComboBox::currentIndexChanged, this, [this] {
        m_ref->setProperty("filled", QVariant());
        syncVisibility();
    });
    connect(m_browse, &QPushButton::clicked, this, [this] {
        const Action a = Action(m_action->currentData().toInt());
        QString f;
        if (a == Action::StartRecording)
            f = QFileDialog::getExistingDirectory(this, tr("Recording folder"), m_path->text());
        else if (a == Action::LoadPlaylist)
            f = QFileDialog::getOpenFileName(this, tr("Playlist"), m_path->text(),
                                             tr("Playlists (*.m3u *.m3u8 *.pls *.brpl)"));
        else if (a == Action::RunScript)
            f = QFileDialog::getOpenFileName(this, tr("PAL script"), m_path->text(), tr("PAL scripts (*.pal)"));
        else
            f = QFileDialog::getOpenFileName(this, tr("Track"), m_path->text());
        if (!f.isEmpty())
            m_path->setText(f);
    });
    syncVisibility();
}

void EventDialog::syncVisibility()
{
    auto *form = static_cast<QFormLayout *>(layout());
    const Repeat r = Repeat(m_repeat->currentData().toInt());
    form->setRowVisible(m_time, r != Repeat::EveryMinutes);
    form->setRowVisible(m_date, r == Repeat::Once);
    form->setRowVisible(m_days, r == Repeat::Weekdays);
    form->setRowVisible(m_every, r == Repeat::EveryMinutes);
    const Action a = Action(m_action->currentData().toInt());
    const bool usesPlayer = a == Action::LoadPlaylist || a == Action::InsertTrack || a == Action::InsertCategory
                            || a == Action::PlayNow;
    const bool usesPath = a == Action::LoadPlaylist || a == Action::InsertTrack || a == Action::PlayNow
                          || a == Action::StartRecording || a == Action::RunScript;
    const bool usesRef = a == Action::InsertCategory || a == Action::SetClockwheel || a == Action::StartEncoder
                         || a == Action::StopEncoder;
    form->setRowVisible(m_player, usesPlayer);
    form->setRowVisible(m_path->parentWidget(), usesPath);
    form->setRowVisible(m_ref, usesRef);
    form->setRowVisible(m_minutes, a == Action::SetClockwheel);
    form->setRowVisible(m_replace, a == Action::LoadPlaylist);
    form->setRowVisible(m_play, a == Action::LoadPlaylist);
    form->setRowVisible(m_interrupt, a == Action::PlayNow);
    m_path->setPlaceholderText(a == Action::StartRecording ? tr("(the folder in the settings)") : QString());
    if (usesRef && !m_ref->property("filled").isValid()) {
        m_ref->clear();
        if (a == Action::InsertCategory) {
            for (const CategoryRecord &c : m_station.library().categories())
                m_ref->addItem(c.name, qlonglong(c.id));
        } else if (a == Action::SetClockwheel) {
            for (const Clockwheel &c : m_station.clockwheels().all())
                m_ref->addItem(c.name, qlonglong(c.id));
        } else {
            m_ref->addItem(tr("All encoders"), qlonglong(-1));
            for (const EncoderConfig &c : m_station.encoders())
                m_ref->addItem(c.name, qlonglong(c.id));
        }
        m_ref->setCurrentIndex(std::max(0, m_ref->findData(qlonglong(m_event.refId))));
        m_ref->setProperty("filled", true);
    }
}

ScheduledEvent EventDialog::event() const
{
    ScheduledEvent e = m_event;
    e.name = m_name->text().trimmed();
    e.enabled = m_enabled->isChecked();
    e.repeat = Repeat(m_repeat->currentData().toInt());
    e.time = m_time->time();
    e.date = m_date->date();
    e.weekdays = 0;
    for (int i = 0; i < 7; ++i)
        if (m_day[i]->isChecked())
            e.weekdays |= 1 << i;
    e.everyMinutes = m_every->value();
    e.runIfMissed = m_missed->isChecked();
    e.action = Action(m_action->currentData().toInt());
    e.player = m_player->currentData().toInt();
    e.path = m_path->text().trimmed();
    e.replace = m_replace->isChecked();
    e.playNow = m_play->isChecked();
    e.interrupt = m_interrupt->isChecked();
    e.refId = m_ref->count() > 0 ? m_ref->currentData().toLongLong() : -1;
    e.minutes = m_minutes->value();
    if (e.name.isEmpty())
        e.name = actionLabel(e.action);
    return e;
}

// ---------------------------------------------------------------------------

AgendaPanel::AgendaPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QVBoxLayout(this);
    m_table = new QTableWidget(0, 5, this);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    root->addWidget(m_table, 1);
    auto *bar = new QHBoxLayout;
    m_add = new QPushButton(this);
    m_edit = new QPushButton(this);
    m_remove = new QPushButton(this);
    m_runNow = new QPushButton(this);
    for (QPushButton *b : {m_add, m_edit, m_remove, m_runNow})
        bar->addWidget(b);
    bar->addStretch(1);
    root->addLayout(bar);
    connect(m_add, &QPushButton::clicked, this, [this] { addEvent(); });
    connect(m_edit, &QPushButton::clicked, this, &AgendaPanel::editSelected);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, &AgendaPanel::editSelected);
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        // A caixinha da primeira coluna liga/desliga o evento. Salvar reconstrói a
        // tabela (pela fila de eventos, nunca dentro deste sinal: o item ainda está em uso).
        if (it->column() != 0)
            return;
        const int64_t id = it->data(Qt::UserRole).toLongLong();
        const bool on = it->checkState() == Qt::Checked;
        for (ScheduledEvent e : m_station.scheduler().events())
            if (e.id == id && e.enabled != on) {
                e.enabled = on;
                m_station.scheduler().save(e);
                break;
            }
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        if (selectedId() >= 0 && QMessageBox::question(this, tr("Remove event"), tr("Remove the selected event?")) == QMessageBox::Yes) {
            m_station.scheduler().remove(selectedId());
            refresh();
        }
    });
    connect(m_runNow, &QPushButton::clicked, this, [this] {
        for (const ScheduledEvent &e : m_station.scheduler().events())
            if (e.id == selectedId() && m_station.scheduler().onFire)
                m_station.scheduler().onFire(e);
    });
    connect(&station.scheduler(), &EventScheduler::fired, this, &AgendaPanel::refresh, Qt::QueuedConnection);
    connect(&station.scheduler(), &EventScheduler::eventsChanged, this, &AgendaPanel::refresh, Qt::QueuedConnection);
    auto *t = new QTimer(this);
    t->setInterval(30000); // "próximo" se atualiza sozinho
    connect(t, &QTimer::timeout, this, &AgendaPanel::refresh);
    t->start();
    retranslateUi();
}

void AgendaPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void AgendaPanel::retranslateUi()
{
    m_table->setHorizontalHeaderLabels({tr("Event"), tr("Next"), tr("When"), tr("Action"), tr("If missed")});
    m_add->setText(tr("Add…"));
    m_edit->setText(tr("Edit…"));
    m_remove->setText(tr("Remove"));
    m_runNow->setText(tr("Run now"));
    refresh();
}

QString AgendaPanel::triggerText(const ScheduledEvent &e)
{
    const QString t = e.time.toString(QStringLiteral("HH:mm:ss"));
    switch (e.repeat) {
    case Repeat::Daily: return tr("every day at %1").arg(t);
    case Repeat::Weekdays: {
        QStringList days;
        for (int i = 0; i < 7; ++i)
            if (e.weekdays & (1 << i))
                days << QLocale().dayName(i + 1, QLocale::ShortFormat);
        return tr("%1 at %2").arg(days.join(QStringLiteral(", ")), t);
    }
    case Repeat::Once: return tr("on %1 at %2").arg(QLocale().toString(e.date, QLocale::ShortFormat), t);
    case Repeat::EveryMinutes: return tr("every %n minute(s)", nullptr, e.everyMinutes);
    }
    return {};
}

QString AgendaPanel::actionText(Station &station, const ScheduledEvent &e)
{
    QString detail;
    switch (e.action) {
    case Action::LoadPlaylist:
    case Action::InsertTrack:
    case Action::PlayNow:
        detail = tr("Player %1: %2").arg(e.player + 1).arg(QFileInfo(e.path).fileName());
        break;
    case Action::InsertCategory:
        for (const CategoryRecord &c : station.library().categories())
            if (c.id == e.refId)
                detail = tr("Player %1: %2").arg(e.player + 1).arg(c.name);
        break;
    case Action::SetClockwheel:
        if (auto c = station.clockwheels().byId(e.refId))
            detail = c->name;
        break;
    case Action::StartEncoder:
    case Action::StopEncoder:
        detail = tr("all");
        for (const EncoderConfig &c : station.encoders())
            if (c.id == e.refId)
                detail = c.name;
        break;
    case Action::RunScript: detail = QFileInfo(e.path).fileName(); break;
    default: break;
    }
    return detail.isEmpty() ? EventDialog::actionLabel(e.action)
                            : QStringLiteral("%1 — %2").arg(EventDialog::actionLabel(e.action), detail);
}

int64_t AgendaPanel::selectedId() const
{
    const int r = m_table->currentRow();
    return r >= 0 && m_table->item(r, 0) ? m_table->item(r, 0)->data(Qt::UserRole).toLongLong() : -1;
}

void AgendaPanel::refresh()
{
    const int64_t sel = selectedId();
    const QSignalBlocker block(m_table);
    auto events = m_station.scheduler().events();
    const QDateTime now = QDateTime::currentDateTime();
    // Ordem: o próximo a disparar primeiro; desligados e vencidos no fim.
    std::stable_sort(events.begin(), events.end(), [&](const ScheduledEvent &a, const ScheduledEvent &b) {
        const QDateTime na = a.enabled ? a.nextAfter(now) : QDateTime(), nb = b.enabled ? b.nextAfter(now) : QDateTime();
        if (na.isValid() != nb.isValid())
            return na.isValid();
        return na < nb;
    });
    m_table->setRowCount(int(events.size()));
    for (int i = 0; i < int(events.size()); ++i) {
        const ScheduledEvent &e = events[size_t(i)];
        auto *name = new QTableWidgetItem(e.name);
        name->setData(Qt::UserRole, qlonglong(e.id));
        name->setFlags(name->flags() | Qt::ItemIsUserCheckable);
        name->setCheckState(e.enabled ? Qt::Checked : Qt::Unchecked);
        m_table->setItem(i, 0, name);
        const QDateTime next = e.enabled ? e.nextAfter(now) : QDateTime();
        m_table->setItem(i, 1, new QTableWidgetItem(next.isValid() ? QLocale().toString(next, QStringLiteral("ddd dd/MM HH:mm:ss"))
                                                                   : QStringLiteral("—")));
        m_table->setItem(i, 2, new QTableWidgetItem(triggerText(e)));
        m_table->setItem(i, 3, new QTableWidgetItem(actionText(m_station, e)));
        m_table->setItem(i, 4, new QTableWidgetItem(e.runIfMissed ? tr("run") : tr("skip")));
        if (e.id == sel)
            m_table->selectRow(i);
    }
}

void AgendaPanel::addEvent(const ScheduledEvent &prefill)
{
    EventDialog dlg(m_station, prefill, this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    ScheduledEvent e = dlg.event();
    e.id = -1;
    m_station.scheduler().save(e);
    refresh();
}

void AgendaPanel::editSelected()
{
    for (const ScheduledEvent &e : m_station.scheduler().events()) {
        if (e.id != selectedId())
            continue;
        EventDialog dlg(m_station, e, this);
        if (dlg.exec() != QDialog::Accepted)
            return;
        ScheduledEvent edited = dlg.event();
        m_station.scheduler().save(edited);
        refresh();
        return;
    }
}

} // namespace brs
