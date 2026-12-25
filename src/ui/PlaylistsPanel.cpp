// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/PlaylistsPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QFormLayout>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QDrag>
#include <QDragEnterEvent>
#include <QEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include "app/Station.h"
#include "ui/AgendaPanel.h"
#include "automation/PlaylistIO.h"
#include "library/Playlist.h"
#include "ui/MimeTypes.h"
#include "ui/QueueModel.h"

namespace brs {

namespace {
class PlaylistTree : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
    QString pathAt(QTreeWidgetItem *it) const { return it ? it->data(0, Qt::UserRole).toString() : QString(); }

protected:
    QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override
    {
        auto *md = new QMimeData;
        if (!items.isEmpty()) {
            const QString p = pathAt(items.first());
            md->setData(mime::kPlaylist, p.toUtf8());
            md->setUrls({QUrl::fromLocalFile(p)});
        }
        return md;
    }
    QStringList mimeTypes() const override { return {mime::kPlaylist, QStringLiteral("text/uri-list")}; }
};
} // namespace

PlaylistsPanel::PlaylistsPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QVBoxLayout(this);
    auto *bar = new QHBoxLayout;
    m_search = new QLineEdit(this);
    m_search->setClearButtonEnabled(true);
    m_recent = new QToolButton(this);
    m_refresh = new QToolButton(this);
    bar->addWidget(m_search, 1);
    bar->addWidget(m_recent);
    bar->addWidget(m_refresh);
    root->addLayout(bar);
    auto *tree = new PlaylistTree(this);
    m_tree = tree;
    m_tree->setColumnCount(4);
    m_tree->setRootIsDecorated(true);
    m_tree->setDragEnabled(true);
    m_tree->setDragDropMode(QAbstractItemView::DragDrop);
    m_tree->setAcceptDrops(true);
    m_tree->viewport()->setAcceptDrops(true);
    m_tree->viewport()->installEventFilter(this);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    root->addWidget(m_tree, 1);
    connect(m_search, &QLineEdit::textChanged, this, &PlaylistsPanel::refresh);
    connect(m_refresh, &QToolButton::clicked, this, &PlaylistsPanel::refresh);
    connect(m_recent, &QToolButton::clicked, this, &PlaylistsPanel::showRecent);
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, &PlaylistsPanel::contextMenu);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *it) {
        const QString p = pathOf(it);
        if (!p.isEmpty() && QFileInfo(p).isFile())
            openEditor(p);
    });
    retranslateUi();
}

void PlaylistsPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void PlaylistsPanel::retranslateUi()
{
    m_search->setPlaceholderText(tr("Search playlists…"));
    m_recent->setText(tr("Recent"));
    m_refresh->setText(tr("Refresh"));
    m_tree->setHeaderLabels({tr("Name"), tr("Tracks"), tr("Duration"), tr("Modified")});
    refresh();
}

QString PlaylistsPanel::pathOf(QTreeWidgetItem *it) const { return it ? it->data(0, Qt::UserRole).toString() : QString(); }

void PlaylistsPanel::refresh()
{
    const QString dir = m_station.playlistsDir();
    QDir().mkpath(dir);
    m_tree->clear();
    QHash<QString, QTreeWidgetItem *> folders;
    const QString filter = m_search->text();
    QDirIterator it(dir, {QStringLiteral("*.m3u"), QStringLiteral("*.m3u8"), QStringLiteral("*.pls"), QStringLiteral("*.brpl")},
                    QDir::Files, QDirIterator::Subdirectories);
    QStringList files;
    while (it.hasNext())
        files << it.next();
    files.sort(Qt::CaseInsensitive);
    for (const QString &f : std::as_const(files)) {
        const QFileInfo fi(f);
        if (!filter.isEmpty() && !fi.completeBaseName().contains(filter, Qt::CaseInsensitive))
            continue;
        Info &info = m_cache[f];
        if (info.mtime != fi.lastModified().toMSecsSinceEpoch()) {
            // Conta faixas e duração (em cache até o arquivo mudar).
            PlaylistLoad pl;
            loadPlaylistEntries(f, pl);
            info = Info{fi.lastModified().toMSecsSinceEpoch(), 0, 0};
            for (const auto &e : pl.entries)
                if (!e.isSeparator()) {
                    ++info.tracks;
                    if (e.playMs() > 0)
                        info.durationMs += e.playMs();
                }
        }
        // Subpastas viram nós da árvore.
        QTreeWidgetItem *parent = nullptr;
        const QString rel = QDir(dir).relativeFilePath(fi.absolutePath());
        if (rel != QLatin1String(".")) {
            QString acc;
            for (const QString &part : rel.split(QLatin1Char('/'))) {
                acc += (acc.isEmpty() ? QString() : QStringLiteral("/")) + part;
                if (!folders.contains(acc)) {
                    auto *fold = parent ? new QTreeWidgetItem(parent, {part}) : new QTreeWidgetItem(m_tree, {part});
                    fold->setFlags(Qt::ItemIsEnabled);
                    folders.insert(acc, fold);
                }
                parent = folders.value(acc);
            }
        }
        const QStringList cols{fi.completeBaseName(), QString::number(info.tracks), formatDuration(info.durationMs),
                               QLocale().toString(fi.lastModified(), QLocale::ShortFormat)};
        auto *item = parent ? new QTreeWidgetItem(parent, cols) : new QTreeWidgetItem(m_tree, cols);
        item->setData(0, Qt::UserRole, f);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled);
    }
    m_tree->expandAll();
}

bool PlaylistsPanel::appendToPlaylist(const QString &playlist, const QStringList &files)
{
    PlaylistLoad pl;
    if (!loadPlaylistEntries(playlist, pl, {}, 1))
        return false;
    const DropExpansion x = expandDrop(files);
    std::vector<QueueEntry> entries = pl.entries;
    entries.insert(entries.end(), x.entries.begin(), x.entries.end());
    QString err;
    const bool ok = savePlaylistEntries(playlist, entries, pl.settings, &err);
    refresh();
    return ok;
}

// Soltar faixas ou arquivos sobre uma playlist acrescenta ao fim dela.
bool PlaylistsPanel::eventFilter(QObject *o, QEvent *e)
{
    if (o != m_tree->viewport())
        return QWidget::eventFilter(o, e);
    if (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove) {
        auto *de = static_cast<QDragMoveEvent *>(e);
        const QString target = pathOf(m_tree->itemAt(de->position().toPoint()));
        const bool ok = de->mimeData()->hasUrls() && !de->mimeData()->hasFormat(mime::kPlaylist) && !target.isEmpty();
        if (ok)
            mime::acceptCopy(de);
        else
            de->ignore();
        return true;
    }
    if (e->type() == QEvent::Drop) {
        auto *de = static_cast<QDropEvent *>(e);
        const QString target = pathOf(m_tree->itemAt(de->position().toPoint()));
        QStringList files;
        for (const QUrl &u : de->mimeData()->urls())
            if (u.isLocalFile() && u.toLocalFile() != target)
                files << u.toLocalFile();
        if (!target.isEmpty() && !files.isEmpty())
            appendToPlaylist(target, files);
        mime::acceptCopy(de);
        return true;
    }
    return QWidget::eventFilter(o, e);
}

void PlaylistsPanel::showRecent()
{
    QMenu menu(this);
    const QStringList recent = m_station.settings().value(QStringLiteral("playlists/recent")).toStringList();
    for (const QString &r : recent.mid(0, 15)) {
        QMenu *sub = menu.addMenu(QFileInfo(r).completeBaseName());
        sub->addAction(tr("Add to Player 1"), this, [this, r] { m_station.openPlaylist(0, r, false); });
        sub->addAction(tr("Add to Player 2"), this, [this, r] { m_station.openPlaylist(1, r, false); });
    }
    if (recent.isEmpty())
        menu.addAction(tr("(none)"))->setEnabled(false);
    menu.exec(m_recent->mapToGlobal(QPoint(0, m_recent->height())));
}

void PlaylistsPanel::contextMenu(const QPoint &pos)
{
    const QString p = pathOf(m_tree->itemAt(pos));
    if (p.isEmpty())
        return;
    QMenu menu(this);
    menu.addAction(tr("Add to Player 1 queue"), this, [this, p] { m_station.openPlaylist(0, p, false); });
    menu.addAction(tr("Add to Player 2 queue"), this, [this, p] { m_station.openPlaylist(1, p, false); });
    menu.addAction(tr("Edit…"), this, [this, p] { openEditor(p); });
    menu.addAction(tr("Schedule…"), this, [this, p] {
        // Event Scheduler: carregar a playlist num player num horário (seção 10).
        ScheduledEvent e;
        e.name = tr("Playlist %1").arg(QFileInfo(p).completeBaseName());
        e.repeat = ScheduledEvent::Repeat::Once;
        const QDateTime when = QDateTime::currentDateTime().addSecs(3600);
        e.date = when.date();
        e.time = QTime(when.time().hour(), 0);
        e.action = ScheduledEvent::Action::LoadPlaylist;
        e.path = p;
        e.playNow = true;
        EventDialog dlg(m_station, e, this);
        if (dlg.exec() != QDialog::Accepted)
            return;
        ScheduledEvent ev = dlg.event();
        m_station.scheduler().save(ev);
    });
    menu.addSeparator();
    menu.addAction(tr("Rename…"), this, [this, p] {
        bool ok = false;
        const QFileInfo fi(p);
        const QString n = QInputDialog::getText(this, tr("Rename playlist"), tr("Name:"), QLineEdit::Normal,
                                                fi.completeBaseName(), &ok);
        if (ok && !n.isEmpty() && !QFile::rename(p, fi.absolutePath() + QLatin1Char('/') + playlist::fileNameFor(n) + QLatin1Char('.') + fi.suffix()))
            QMessageBox::warning(this, tr("Rename playlist"), tr("Could not rename the file."));
        refresh();
    });
    menu.addAction(tr("Duplicate"), this, [this, p] {
        const QFileInfo fi(p);
        QString copy = fi.absolutePath() + QLatin1Char('/') + tr("%1 (copy)").arg(fi.completeBaseName()) + QLatin1Char('.') + fi.suffix();
        for (int i = 2; QFile::exists(copy); ++i)
            copy = fi.absolutePath() + QLatin1Char('/') + tr("%1 (copy %2)").arg(fi.completeBaseName()).arg(i)
                   + QLatin1Char('.') + fi.suffix();
        QFile::copy(p, copy);
        refresh();
    });
    menu.addAction(tr("Delete (to the trash)"), this, [this, p] {
        if (QMessageBox::question(this, tr("Delete playlist"), tr("Move \"%1\" to the trash?").arg(QFileInfo(p).fileName()))
            == QMessageBox::Yes)
            QFile::moveToTrash(p);
        refresh();
    });
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

// Editor simples: uma fila "fora do ar" (não toca) com arrastar, remover e salvar.
void PlaylistsPanel::openEditor(const QString &playlist)
{
    PlaylistLoad pl;
    if (!loadPlaylistEntries(playlist, pl, {}, 1))
        return;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Playlist: %1").arg(QFileInfo(playlist).fileName()));
    auto *lay = new QVBoxLayout(&dlg);
    auto *list = new QListWidget(&dlg);
    list->setDragDropMode(QAbstractItemView::InternalMove);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    for (size_t i = 0; i < pl.entries.size(); ++i) {
        const QueueEntry &e = pl.entries[i];
        auto *it = new QListWidgetItem(e.isSeparator() ? QStringLiteral("── %1 ──").arg(e.title)
                                                       : QStringLiteral("%1   %2").arg(e.displayName(), formatDuration(e.playMs())),
                                       list);
        it->setData(Qt::UserRole, int(i));
        if (e.missing)
            it->setForeground(Qt::gray);
    }
    lay->addWidget(list);
    auto *remove = new QPushButton(tr("Remove selected"), &dlg);
    connect(remove, &QPushButton::clicked, list, [list] { qDeleteAll(list->selectedItems()); });
    lay->addWidget(remove);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(bb);
    dlg.resize(520, 600);
    if (dlg.exec() != QDialog::Accepted)
        return;
    std::vector<QueueEntry> out;
    for (int i = 0; i < list->count(); ++i)
        out.push_back(pl.entries[size_t(list->item(i)->data(Qt::UserRole).toInt())]);
    QString err;
    if (!savePlaylistEntries(playlist, out, pl.settings, &err))
        QMessageBox::warning(this, tr("Save playlist"), err);
    refresh();
}

} // namespace brs
