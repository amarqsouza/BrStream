// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/ClockwheelPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimeEdit>
#include <QTimer>
#include <QVBoxLayout>

#include "app/Station.h"
#include "ui/QueueModel.h"

namespace brs {

namespace {
constexpr int kSlotRole = Qt::UserRole + 1;

QVariant packSlot(const ClockSlot &s)
{
    QVariantMap m;
    m[QStringLiteral("type")] = int(s.type);
    m[QStringLiteral("cat")] = qlonglong(s.categoryId);
    m[QStringLiteral("method")] = int(s.method);
    m[QStringLiteral("own")] = s.rules.has_value();
    if (s.rules) {
        m[QStringLiteral("enforce")] = s.rules->enforce;
        m[QStringLiteral("title")] = s.rules->titleMinutes;
        m[QStringLiteral("artist")] = s.rules->artistMinutes;
        m[QStringLiteral("album")] = s.rules->albumMinutes;
    }
    m[QStringLiteral("pl")] = s.playlistPath;
    m[QStringLiteral("count")] = s.playlistCount;
    return m;
}

ClockSlot unpackSlot(const QVariant &v)
{
    const QVariantMap m = v.toMap();
    ClockSlot s;
    s.type = ClockSlot::Type(m.value(QStringLiteral("type")).toInt());
    s.categoryId = m.value(QStringLiteral("cat"), -1).toLongLong();
    s.method = SelectionMethod(m.value(QStringLiteral("method")).toInt());
    if (m.value(QStringLiteral("own")).toBool()) {
        SeparationRules r;
        r.enforce = m.value(QStringLiteral("enforce")).toBool();
        r.titleMinutes = m.value(QStringLiteral("title")).toInt();
        r.artistMinutes = m.value(QStringLiteral("artist")).toInt();
        r.albumMinutes = m.value(QStringLiteral("album")).toInt();
        s.rules = r;
    }
    s.playlistPath = m.value(QStringLiteral("pl")).toString();
    s.playlistCount = m.value(QStringLiteral("count")).toInt();
    return s;
}

// Cor estável por clockwheel na grade.
QColor clockColor(int64_t id)
{
    static const QColor palette[] = {QColor(0xBB, 0xDE, 0xFB), QColor(0xC8, 0xE6, 0xC9), QColor(0xFF, 0xE0, 0xB2),
                                     QColor(0xE1, 0xBE, 0xE7), QColor(0xFF, 0xCD, 0xD2), QColor(0xB2, 0xEB, 0xF2),
                                     QColor(0xF0, 0xF4, 0xC3), QColor(0xD7, 0xCC, 0xC8)};
    return palette[size_t(id) % std::size(palette)];
}
} // namespace

// ---- Slot ----------------------------------------------------------------------

QString SlotDialog::methodLabel(SelectionMethod m)
{
    switch (m) {
    case SelectionMethod::Random: return tr("Random");
    case SelectionMethod::LeastRecentlyPlayed: return tr("Least recently played");
    case SelectionMethod::Weighted: return tr("Weighted");
    case SelectionMethod::InOrder: return tr("In order");
    case SelectionMethod::CategoryQueue: return tr("Category queue (all before repeating)");
    }
    return {};
}

SlotDialog::SlotDialog(Station &station, const ClockSlot &slot, QWidget *parent) : QDialog(parent), m_slot(slot)
{
    setWindowTitle(tr("Clockwheel slot"));
    auto *form = new QFormLayout(this);
    m_type = new QComboBox(this);
    m_type->addItem(tr("Track from a category"), int(ClockSlot::Type::Category));
    m_type->addItem(tr("Saved playlist"), int(ClockSlot::Type::Playlist));
    m_type->setCurrentIndex(slot.type == ClockSlot::Type::Playlist ? 1 : 0);
    m_category = new QComboBox(this);
    for (const CategoryRecord &c : station.library().categories())
        m_category->addItem(c.name, qlonglong(c.id));
    m_category->setCurrentIndex(std::max(0, m_category->findData(qlonglong(slot.categoryId))));
    m_method = new QComboBox(this);
    for (SelectionMethod m : {SelectionMethod::LeastRecentlyPlayed, SelectionMethod::Random, SelectionMethod::Weighted,
                              SelectionMethod::InOrder, SelectionMethod::CategoryQueue})
        m_method->addItem(methodLabel(m), int(m));
    m_method->setCurrentIndex(std::max(0, m_method->findData(int(slot.method))));
    m_ownRules = new QCheckBox(tr("Own separation rules (otherwise the global ones)"), this);
    m_ownRules->setChecked(slot.rules.has_value());
    const SeparationRules r = slot.rules.value_or(station.rotation().globalRules());
    m_enforce = new QCheckBox(tr("Enforce separation"), this);
    m_enforce->setChecked(r.enforce);
    auto minutes = [this](int v) {
        auto *sb = new QSpinBox(this);
        sb->setRange(0, 24 * 60);
        sb->setSuffix(tr(" min"));
        sb->setValue(v);
        return sb;
    };
    m_title = minutes(r.titleMinutes);
    m_artist = minutes(r.artistMinutes);
    m_album = minutes(r.albumMinutes);
    m_playlist = new QLineEdit(slot.playlistPath, this);
    m_browse = new QPushButton(tr("Browse…"), this);
    auto *row = new QWidget(this);
    auto *rl = new QHBoxLayout(row);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(m_playlist, 1);
    rl->addWidget(m_browse);
    m_count = new QSpinBox(this);
    m_count->setRange(0, 999);
    m_count->setSpecialValueText(tr("whole playlist"));
    m_count->setPrefix(tr("first "));
    m_count->setValue(slot.playlistCount);
    form->addRow(tr("Type"), m_type);
    form->addRow(tr("Category"), m_category);
    form->addRow(tr("Method"), m_method);
    form->addRow(QString(), m_ownRules);
    form->addRow(QString(), m_enforce);
    form->addRow(tr("Same title every"), m_title);
    form->addRow(tr("Same artist every"), m_artist);
    form->addRow(tr("Same album every"), m_album);
    form->addRow(tr("Playlist"), row);
    form->addRow(tr("Tracks"), m_count);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(bb);
    connect(m_type, &QComboBox::currentIndexChanged, this, &SlotDialog::sync);
    connect(m_ownRules, &QCheckBox::toggled, this, &SlotDialog::sync);
    connect(m_browse, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Playlist"), m_playlist->text(),
                                                       tr("Playlists (*.m3u *.m3u8 *.pls *.brpl)"));
        if (!f.isEmpty())
            m_playlist->setText(f);
    });
    sync();
}

void SlotDialog::sync()
{
    auto *form = static_cast<QFormLayout *>(layout());
    const bool cat = m_type->currentData().toInt() == int(ClockSlot::Type::Category);
    const bool own = cat && m_ownRules->isChecked();
    form->setRowVisible(m_category, cat);
    form->setRowVisible(m_method, cat);
    form->setRowVisible(m_ownRules, cat);
    for (QWidget *w : {static_cast<QWidget *>(m_enforce), static_cast<QWidget *>(m_title), static_cast<QWidget *>(m_artist),
                       static_cast<QWidget *>(m_album)})
        form->setRowVisible(w, own);
    form->setRowVisible(m_playlist->parentWidget(), !cat);
    form->setRowVisible(m_count, !cat);
}

ClockSlot SlotDialog::slot() const
{
    ClockSlot s;
    s.type = ClockSlot::Type(m_type->currentData().toInt());
    if (s.type == ClockSlot::Type::Category) {
        s.categoryId = m_category->currentData().toLongLong();
        s.method = SelectionMethod(m_method->currentData().toInt());
        if (m_ownRules->isChecked()) {
            SeparationRules r;
            r.enforce = m_enforce->isChecked();
            r.titleMinutes = m_title->value();
            r.artistMinutes = m_artist->value();
            r.albumMinutes = m_album->value();
            s.rules = r;
        }
    } else {
        s.playlistPath = m_playlist->text().trimmed();
        s.playlistCount = m_count->value();
    }
    return s;
}

// ---- Painel --------------------------------------------------------------------

ClockwheelPanel::ClockwheelPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QVBoxLayout(this);
    m_active = new QLabel(this);
    root->addWidget(m_active);
    m_tabs = new QTabWidget(this);
    root->addWidget(m_tabs, 1);

    // --- Editor ---
    auto *editor = new QWidget(m_tabs);
    auto *eh = new QHBoxLayout(editor);
    auto *left = new QVBoxLayout;
    m_clocks = new QListWidget(editor);
    left->addWidget(m_clocks, 1);
    m_new = new QPushButton(editor);
    m_rename = new QPushButton(editor);
    m_dup = new QPushButton(editor);
    m_delete = new QPushButton(editor);
    m_default = new QPushButton(editor);
    for (QPushButton *b : {m_new, m_rename, m_dup, m_delete, m_default})
        left->addWidget(b);
    eh->addLayout(left, 1);
    auto *mid = new QVBoxLayout;
    m_slots = new QListWidget(editor);
    m_slots->setDragDropMode(QAbstractItemView::InternalMove); // arrastar para reordenar
    m_slots->setDefaultDropAction(Qt::MoveAction);
    m_slots->setSelectionMode(QAbstractItemView::SingleSelection);
    mid->addWidget(m_slots, 1);
    auto *sb = new QHBoxLayout;
    m_addCat = new QPushButton(editor);
    m_addPl = new QPushButton(editor);
    m_editSlot = new QPushButton(editor);
    m_removeSlot = new QPushButton(editor);
    for (QPushButton *b : {m_addCat, m_addPl, m_editSlot, m_removeSlot})
        sb->addWidget(b);
    mid->addLayout(sb);
    auto *force = new QHBoxLayout;
    m_forceMinutes = new QSpinBox(editor);
    m_forceMinutes->setRange(0, 24 * 60);
    m_forceMinutes->setValue(60);
    m_force = new QPushButton(editor);
    m_unforce = new QPushButton(editor);
    force->addWidget(m_force);
    force->addWidget(m_forceMinutes);
    force->addWidget(m_unforce);
    force->addStretch(1);
    mid->addLayout(force);
    eh->addLayout(mid, 2);
    auto *right = new QVBoxLayout;
    auto *simBar = new QHBoxLayout;
    m_simHour = new QTimeEdit(QTime(QTime::currentTime().hour(), 0), editor);
    m_simHour->setDisplayFormat(QStringLiteral("HH:mm"));
    m_simulate = new QPushButton(editor);
    simBar->addWidget(m_simHour);
    simBar->addWidget(m_simulate);
    simBar->addStretch(1);
    right->addLayout(simBar);
    m_sim = new QTableWidget(0, 4, editor);
    m_sim->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_sim->verticalHeader()->hide();
    m_sim->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    right->addWidget(m_sim, 1);
    m_simTotals = new QLabel(editor);
    right->addWidget(m_simTotals);
    eh->addLayout(right, 3);
    m_tabs->addTab(editor, QString());

    // --- Grade semanal ---
    auto *gridPage = new QWidget(m_tabs);
    auto *gv = new QVBoxLayout(gridPage);
    m_grid = new QTableWidget(24, 7, gridPage);
    m_grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_grid->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_grid->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    QStringList hours;
    for (int h = 0; h < 24; ++h)
        hours << QStringLiteral("%1:00").arg(h, 2, 10, QLatin1Char('0'));
    m_grid->setVerticalHeaderLabels(hours);
    gv->addWidget(m_grid, 1);
    auto *gb = new QHBoxLayout;
    m_gridClock = new QComboBox(gridPage);
    m_gridClock->setSizeAdjustPolicy(QComboBox::AdjustToContents); // a largura acompanha a troca de idioma
    m_gridApply = new QPushButton(gridPage);
    m_gridClear = new QPushButton(gridPage);
    gb->addWidget(m_gridClock, 1);
    gb->addWidget(m_gridApply);
    gb->addWidget(m_gridClear);
    gv->addLayout(gb);
    m_tabs->addTab(gridPage, QString());

    // --- Ligações ---
    connect(m_clocks, &QListWidget::currentRowChanged, this, &ClockwheelPanel::loadSlots);
    connect(m_new, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString n = QInputDialog::getText(this, tr("New clockwheel"), tr("Name:"), QLineEdit::Normal, QString(), &ok);
        if (!ok || n.trimmed().isEmpty())
            return;
        Clockwheel c;
        c.name = n.trimmed();
        m_station.clockwheels().save(c);
        refresh();
        selectClock(c.id);
    });
    connect(m_rename, &QPushButton::clicked, this, [this] {
        auto c = m_station.clockwheels().byId(currentClockId());
        if (!c)
            return;
        bool ok = false;
        const QString n = QInputDialog::getText(this, tr("Rename clockwheel"), tr("Name:"), QLineEdit::Normal, c->name, &ok);
        if (!ok || n.trimmed().isEmpty())
            return;
        c->name = n.trimmed();
        m_station.clockwheels().save(*c);
        refresh();
    });
    connect(m_dup, &QPushButton::clicked, this, [this] {
        auto c = m_station.clockwheels().byId(currentClockId());
        if (!c)
            return;
        c->id = -1;
        c->name = tr("%1 (copy)").arg(c->name);
        m_station.clockwheels().save(*c);
        refresh();
        selectClock(c->id);
    });
    connect(m_delete, &QPushButton::clicked, this, [this] {
        auto c = m_station.clockwheels().byId(currentClockId());
        if (!c || QMessageBox::question(this, tr("Delete clockwheel"),
                                        tr("Delete \"%1\"? Its hours in the weekly grid go back to the default.").arg(c->name))
                      != QMessageBox::Yes)
            return;
        m_station.clockwheels().remove(c->id);
        if (m_station.library().setting(QStringLiteral("autodj.default_clockwheel"), -1).toLongLong() == c->id)
            m_station.library().setSetting(QStringLiteral("autodj.default_clockwheel"), qlonglong(-1));
        refresh();
    });
    connect(m_default, &QPushButton::clicked, this, [this] {
        if (currentClockId() >= 0)
            m_station.library().setSetting(QStringLiteral("autodj.default_clockwheel"), qlonglong(currentClockId()));
        refresh();
    });
    connect(m_slots->model(), &QAbstractItemModel::rowsMoved, this, [this] { saveSlotsFromList(); });
    auto editSlot = [this] {
        QListWidgetItem *it = m_slots->currentItem();
        if (!it)
            return;
        SlotDialog dlg(m_station, unpackSlot(it->data(kSlotRole)), this);
        if (dlg.exec() != QDialog::Accepted)
            return;
        it->setData(kSlotRole, packSlot(dlg.slot()));
        it->setText(slotText(dlg.slot()));
        saveSlotsFromList();
    };
    connect(m_editSlot, &QPushButton::clicked, this, editSlot);
    connect(m_slots, &QListWidget::itemDoubleClicked, this, editSlot);
    connect(m_addCat, &QPushButton::clicked, this, [this] {
        ClockSlot s;
        SlotDialog dlg(m_station, s, this);
        if (dlg.exec() == QDialog::Accepted)
            addSlot(dlg.slot());
    });
    connect(m_addPl, &QPushButton::clicked, this, [this] {
        ClockSlot s;
        s.type = ClockSlot::Type::Playlist;
        SlotDialog dlg(m_station, s, this);
        if (dlg.exec() == QDialog::Accepted)
            addSlot(dlg.slot());
    });
    connect(m_removeSlot, &QPushButton::clicked, this, [this] {
        delete m_slots->currentItem();
        saveSlotsFromList();
    });
    connect(m_simulate, &QPushButton::clicked, this, [this] {
        simulateHour(QDateTime(QDate::currentDate(), QTime(m_simHour->time().hour(), 0)));
    });
    connect(m_force, &QPushButton::clicked, this, [this] {
        if (currentClockId() >= 0)
            m_station.setClockOverride(currentClockId(), m_forceMinutes->value());
    });
    connect(m_unforce, &QPushButton::clicked, this, [this] { m_station.setClockOverride(-1, 0); });
    connect(m_gridApply, &QPushButton::clicked, this, [this] { applyToGridSelection(m_gridClock->currentData().toLongLong()); });
    connect(m_gridClear, &QPushButton::clicked, this, [this] { applyToGridSelection(-1); });
    connect(&station, &Station::clockOverrideChanged, this, &ClockwheelPanel::updateActive);
    auto *t = new QTimer(this);
    t->setInterval(30000);
    connect(t, &QTimer::timeout, this, &ClockwheelPanel::updateActive);
    t->start();
    retranslateUi();
}

void ClockwheelPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void ClockwheelPanel::retranslateUi()
{
    m_tabs->setTabText(0, tr("Editor"));
    m_tabs->setTabText(1, tr("Weekly grid"));
    m_new->setText(tr("New…"));
    m_rename->setText(tr("Rename…"));
    m_dup->setText(tr("Duplicate"));
    m_delete->setText(tr("Delete"));
    m_default->setText(tr("Use as default"));
    m_addCat->setText(tr("Add category…"));
    m_addPl->setText(tr("Add playlist…"));
    m_editSlot->setText(tr("Edit…"));
    m_removeSlot->setText(tr("Remove"));
    m_simulate->setText(tr("Simulate hour"));
    m_force->setText(tr("Use now for"));
    m_forceMinutes->setSuffix(tr(" min"));
    m_forceMinutes->setSpecialValueText(tr("until changed"));
    m_unforce->setText(tr("Back to the grid"));
    //: Column: the time the item starts (a noun, not the verb).
    m_sim->setHorizontalHeaderLabels({tr("Start"), tr("Title"), tr("Duration"), tr("From")});
    m_gridApply->setText(tr("Apply to selected hours"));
    m_gridClear->setText(tr("Clear (use default)"));
    QStringList days;
    for (int d = 1; d <= 7; ++d)
        days << QLocale().dayName(d, QLocale::ShortFormat);
    m_grid->setHorizontalHeaderLabels(days);
    refresh();
}

QString ClockwheelPanel::slotText(const ClockSlot &s) const
{
    if (s.type == ClockSlot::Type::Playlist) {
        const QString name = QFileInfo(s.playlistPath).completeBaseName();
        return s.playlistCount > 0 ? tr("Playlist: %1 (first %2)").arg(name).arg(s.playlistCount)
                                   : tr("Playlist: %1").arg(name);
    }
    QString cat = tr("(category removed)");
    if (auto c = m_station.library().categoryById(s.categoryId))
        cat = c->name;
    QString text = QStringLiteral("%1 — %2").arg(cat, SlotDialog::methodLabel(s.method));
    if (s.rules)
        text += s.rules->enforce ? tr(" — own rules") : tr(" — no separation");
    return text;
}

int64_t ClockwheelPanel::currentClockId() const
{
    QListWidgetItem *it = m_clocks->currentItem();
    return it ? it->data(Qt::UserRole).toLongLong() : -1;
}

void ClockwheelPanel::selectClock(int64_t id)
{
    for (int i = 0; i < m_clocks->count(); ++i)
        if (m_clocks->item(i)->data(Qt::UserRole).toLongLong() == id)
            m_clocks->setCurrentRow(i);
}

void ClockwheelPanel::refresh()
{
    const int64_t sel = currentClockId();
    const int64_t def = m_station.library().setting(QStringLiteral("autodj.default_clockwheel"), -1).toLongLong();
    {
        const QSignalBlocker b(m_clocks);
        m_clocks->clear();
        m_gridClock->clear();
        for (const Clockwheel &c : m_station.clockwheels().all()) {
            auto *it = new QListWidgetItem(c.id == def ? tr("%1 (default)").arg(c.name) : c.name, m_clocks);
            it->setData(Qt::UserRole, qlonglong(c.id));
            it->setBackground(clockColor(c.id));
            it->setForeground(QColor(0x21, 0x21, 0x21));
            m_gridClock->addItem(c.name, qlonglong(c.id));
        }
    }
    selectClock(sel);
    if (m_clocks->currentRow() < 0 && m_clocks->count() > 0)
        m_clocks->setCurrentRow(0);
    loadSlots();
    refreshGrid();
    updateActive();
}

void ClockwheelPanel::loadSlots()
{
    m_loading = true;
    m_slots->clear();
    if (auto c = m_station.clockwheels().byId(currentClockId()))
        for (const ClockSlot &s : c->slots) {
            auto *it = new QListWidgetItem(slotText(s), m_slots);
            it->setData(kSlotRole, packSlot(s));
        }
    m_loading = false;
}

void ClockwheelPanel::addSlot(const ClockSlot &s)
{
    auto *it = new QListWidgetItem(slotText(s), m_slots);
    it->setData(kSlotRole, packSlot(s));
    m_slots->setCurrentItem(it);
    saveSlotsFromList();
}

void ClockwheelPanel::saveSlotsFromList()
{
    if (m_loading)
        return;
    auto c = m_station.clockwheels().byId(currentClockId());
    if (!c)
        return;
    c->slots.clear();
    for (int i = 0; i < m_slots->count(); ++i)
        c->slots.push_back(unpackSlot(m_slots->item(i)->data(kSlotRole)));
    m_station.clockwheels().save(*c);
}

void ClockwheelPanel::simulateHour(const QDateTime &start)
{
    auto c = m_station.clockwheels().byId(currentClockId());
    m_sim->setRowCount(0);
    if (!c)
        return;
    const int64_t t0 = start.toMSecsSinceEpoch();
    const auto rows = m_station.autoDj().simulate(*c, t0, t0 + 3600000, m_station.crossfadeMs());
    m_sim->setRowCount(int(rows.size()));
    int64_t total = 0;
    for (int i = 0; i < int(rows.size()); ++i) {
        const auto &r = rows[size_t(i)];
        m_sim->setItem(i, 0, new QTableWidgetItem(QDateTime::fromMSecsSinceEpoch(r.startMs).toString(QStringLiteral("HH:mm:ss"))));
        m_sim->setItem(i, 1, new QTableWidgetItem(r.entry.displayName()));
        m_sim->setItem(i, 2, new QTableWidgetItem(formatDuration(r.entry.playMs())));
        m_sim->setItem(i, 3, new QTableWidgetItem(r.slot));
        total += r.entry.playMs();
    }
    m_simTotals->setText(rows.empty() ? tr("Nothing to play: check the slots and the categories.")
                                      : tr("%n item(s), %1 of audio", nullptr, int(rows.size())).arg(formatDuration(total)));
}

void ClockwheelPanel::refreshGrid()
{
    std::map<int64_t, QString> names;
    for (const Clockwheel &c : m_station.clockwheels().all())
        names[c.id] = c.name;
    for (int d = 0; d < 7; ++d)
        for (int h = 0; h < 24; ++h) {
            auto *it = new QTableWidgetItem;
            if (auto id = m_station.clockwheels().scheduled(d + 1, h); id && names.count(*id)) {
                it->setText(names[*id]);
                it->setBackground(clockColor(*id));
                it->setForeground(QColor(0x21, 0x21, 0x21));
                it->setData(Qt::UserRole, qlonglong(*id));
            } else {
                it->setData(Qt::UserRole, qlonglong(-1));
                it->setForeground(QColor(0x9E, 0x9E, 0x9E));
                it->setText(tr("default"));
            }
            m_grid->setItem(h, d, it);
        }
}

void ClockwheelPanel::applyToGridSelection(int64_t clockId)
{
    for (const QModelIndex &i : m_grid->selectionModel()->selectedIndexes())
        m_station.clockwheels().setSchedule(i.column() + 1, i.row(), clockId);
    refreshGrid();
    updateActive();
}

void ClockwheelPanel::updateActive()
{
    const auto active = m_station.activeClockwheel();
    const auto &ov = m_station.autoDj().overrideClock();
    QString text = active ? tr("Now: %1").arg(active->name) : tr("Now: no clockwheel (Auto DJ uses the emergency category)");
    if (ov && active && ov->id == active->id) {
        const int64_t until = m_station.autoDj().overrideUntil();
        text += until > 0 ? tr(" — forced until %1").arg(QDateTime::fromMSecsSinceEpoch(until).toString(QStringLiteral("HH:mm")))
                          : tr(" — forced until changed");
    }
    m_active->setText(text);
    m_unforce->setEnabled(ov.has_value());
}

} // namespace brs
