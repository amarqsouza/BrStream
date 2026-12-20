// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/LibraryPanel.h"

#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSplitter>
#include <QStandardPaths>
#include <QTableView>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QCheckBox>
#include <QUrl>
#include <QVBoxLayout>

#include "app/Station.h"
#include "library/Importer.h"
#include "library/Playlist.h"
#include "ui/MimeTypes.h"
#include "ui/QueueModel.h"

namespace brs {

// ---- Modelo -----------------------------------------------------------------

void TrackTableModel::setTracks(std::vector<TrackRecord> tracks)
{
    beginResetModel();
    m_tracks = std::move(tracks);
    endResetModel();
}

QVariant TrackTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_tracks.size()))
        return {};
    const TrackRecord &t = m_tracks[size_t(index.row())];
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case ColTitle: return t.missing ? tr("%1 (not found)").arg(t.title) : t.title;
        case ColArtist: return t.artist;
        case ColAlbum: return t.album;
        case ColDuration: {
            const int64_t end = t.cueOutMs >= 0 ? t.cueOutMs : t.durationMs;
            return formatDuration(end >= 0 ? end - t.cueInMs : -1);
        }
        case ColPlays: return t.playCount;
        case ColLastPlayed:
            return t.lastPlayedAt > 0 ? QLocale().toString(QDateTime::fromMSecsSinceEpoch(t.lastPlayedAt), QLocale::ShortFormat)
                                      : QString();
        }
    } else if (role == Qt::ToolTipRole) {
        return t.path;
    } else if (role == Qt::ForegroundRole && t.missing) {
        return QColor(160, 160, 160);
    } else if (role == Qt::TextAlignmentRole && (index.column() == ColDuration || index.column() == ColPlays)) {
        return int(Qt::AlignRight | Qt::AlignVCenter);
    }
    return {};
}

QVariant TrackTableModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    switch (section) {
    case ColTitle: return tr("Title");
    case ColArtist: return tr("Artist");
    case ColAlbum: return tr("Album");
    case ColDuration: return tr("Duration");
    case ColPlays: return tr("Plays");
    case ColLastPlayed: return tr("Last played");
    }
    return {};
}

Qt::ItemFlags TrackTableModel::flags(const QModelIndex &index) const
{
    return QAbstractTableModel::flags(index) | Qt::ItemIsDragEnabled;
}

QStringList TrackTableModel::mimeTypes() const { return {mime::kTracks, QStringLiteral("text/uri-list")}; }

QMimeData *TrackTableModel::mimeData(const QModelIndexList &indexes) const
{
    std::vector<int> rows;
    for (const auto &i : indexes)
        if (i.column() == 0)
            rows.push_back(i.row());
    std::sort(rows.begin(), rows.end());
    std::vector<int64_t> ids;
    QList<QUrl> urls;
    for (int r : rows) {
        ids.push_back(m_tracks[size_t(r)].id);
        urls << QUrl::fromLocalFile(m_tracks[size_t(r)].path);
    }
    auto *md = new QMimeData;
    md->setData(mime::kTracks, mime::packTracks(ids));
    md->setUrls(urls);
    return md;
}

// ---- Painel -------------------------------------------------------------------

LibraryPanel::LibraryPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    setAcceptDrops(true);
    auto *root = new QVBoxLayout(this);
    auto *bar = new QHBoxLayout;
    m_importFolder = new QToolButton(this);
    m_importFiles = new QToolButton(this);
    m_verify = new QToolButton(this);
    m_search = new QLineEdit(this);
    m_search->setClearButtonEnabled(true);
    bar->addWidget(m_importFolder);
    bar->addWidget(m_importFiles);
    bar->addWidget(m_verify);
    bar->addWidget(m_search, 1);
    root->addLayout(bar);
    auto *split = new QSplitter(this);
    m_cats = new QTreeWidget(split);
    m_cats->setHeaderHidden(true);
    m_cats->setContextMenuPolicy(Qt::CustomContextMenu);
    m_model = new TrackTableModel(this);
    m_table = new QTableView(split);
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setDragEnabled(true);
    m_table->setDragDropMode(QAbstractItemView::DragOnly);
    m_table->verticalHeader()->hide();
    // Colunas: números do tamanho do conteúdo, artista e álbum com largura
    // inicial, e o título com o que sobra (nunca estreito demais: se faltar
    // espaço, aparece a barra de rolagem em vez de "Tí…").
    QHeaderView *hh = m_table->horizontalHeader();
    hh->setMinimumSectionSize(40);
    hh->setStretchLastSection(false);
    hh->setSectionResizeMode(QHeaderView::Interactive);
    for (int c : {TrackTableModel::ColDuration, TrackTableModel::ColPlays, TrackTableModel::ColLastPlayed})
        hh->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    hh->resizeSection(TrackTableModel::ColArtist, 150);
    hh->resizeSection(TrackTableModel::ColAlbum, 130);
    m_table->viewport()->installEventFilter(this);
    connect(hh, &QHeaderView::sectionResized, this, [this](int section) {
        if (section != TrackTableModel::ColTitle)
            QTimer::singleShot(0, this, &LibraryPanel::fitTitleColumn);
    });
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    split->setStretchFactor(1, 3);
    split->setSizes({170, 600});
    root->addWidget(split, 1);
    m_count = new QLabel(this);
    root->addWidget(m_count);

    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(120); // busca instantânea
    connect(m_search, &QLineEdit::textChanged, m_debounce, qOverload<>(&QTimer::start));
    connect(m_debounce, &QTimer::timeout, this, &LibraryPanel::refresh);
    connect(m_cats, &QTreeWidget::currentItemChanged, this, &LibraryPanel::refresh);
    connect(m_cats, &QTreeWidget::customContextMenuRequested, this, &LibraryPanel::categoryMenu);
    connect(m_table, &QTableView::customContextMenuRequested, this, &LibraryPanel::contextMenu);
    connect(m_table, &QTableView::doubleClicked, this, [this](const QModelIndex &i) {
        const TrackRecord &t = m_model->track(i.row());
        Q_EMIT editTrackRequested(t.id, t.path);
    });
    connect(m_importFolder, &QToolButton::clicked, this, &LibraryPanel::importFolder);
    connect(m_importFiles, &QToolButton::clicked, this, &LibraryPanel::importFiles);
    connect(m_verify, &QToolButton::clicked, this, &LibraryPanel::verifyLibrary);
    // Resultados da análise chegam aos poucos: atualiza sem pressa.
    auto *later = new QTimer(this);
    later->setSingleShot(true);
    later->setInterval(700);
    connect(later, &QTimer::timeout, this, &LibraryPanel::refresh);
    connect(&station, &Station::libraryChanged, later, qOverload<>(&QTimer::start));
    retranslateUi();
}

void LibraryPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void LibraryPanel::retranslateUi()
{
    m_importFolder->setText(tr("Import folder…"));
    m_importFiles->setText(tr("Import files…"));
    m_verify->setText(tr("Verify library"));
    m_search->setPlaceholderText(tr("Search title, artist, album…"));
    rebuildCategories();
}

void LibraryPanel::rebuildCategories()
{
    const int64_t cur = currentCategory();
    const QSignalBlocker b(m_cats);
    m_cats->clear();
    auto *all = new QTreeWidgetItem(m_cats, {tr("All tracks")});
    all->setData(0, Qt::UserRole, qlonglong(-1));
    QHash<qlonglong, QTreeWidgetItem *> items;
    const auto cats = m_station.library().categories();
    for (const auto &c : cats) {
        auto *it = new QTreeWidgetItem({c.name});
        it->setData(0, Qt::UserRole, qlonglong(c.id));
        if (!c.color.isEmpty()) {
            QPixmap pm(12, 12);
            pm.fill(QColor(c.color));
            it->setIcon(0, QIcon(pm));
        }
        items.insert(c.id, it);
    }
    for (const auto &c : cats) {
        QTreeWidgetItem *it = items.value(c.id);
        if (c.parentId >= 0 && items.contains(c.parentId))
            items.value(c.parentId)->addChild(it);
        else
            m_cats->addTopLevelItem(it);
    }
    m_cats->expandAll();
    QTreeWidgetItem *sel = all;
    for (auto *it : std::as_const(items))
        if (it->data(0, Qt::UserRole).toLongLong() == cur)
            sel = it;
    m_cats->setCurrentItem(sel);
    refresh();
}

int64_t LibraryPanel::currentCategory() const
{
    const QTreeWidgetItem *it = m_cats->currentItem();
    return it ? it->data(0, Qt::UserRole).toLongLong() : -1;
}

void LibraryPanel::setSearch(const QString &text)
{
    m_search->setText(text);
    refresh();
}

void LibraryPanel::refresh()
{
    m_model->setTracks(m_station.library().search(m_search->text(), currentCategory(), 5000));
    m_count->setText(tr("%n track(s)", "", m_model->rowCount()));
    fitTitleColumn();
}

void LibraryPanel::fitTitleColumn()
{
    QHeaderView *hh = m_table->horizontalHeader();
    int others = 0;
    for (int c = 0; c < TrackTableModel::ColCount; ++c)
        if (c != TrackTableModel::ColTitle && !hh->isSectionHidden(c))
            others += hh->sectionSize(c);
    const int want = std::max(fontMetrics().averageCharWidth() * 24, m_table->viewport()->width() - others);
    if (hh->sectionSize(TrackTableModel::ColTitle) != want)
        hh->resizeSection(TrackTableModel::ColTitle, want);
}

bool LibraryPanel::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_table->viewport() && e->type() == QEvent::Resize)
        QTimer::singleShot(0, this, &LibraryPanel::fitTitleColumn);
    return QWidget::eventFilter(o, e);
}

std::vector<int64_t> LibraryPanel::selectedIds() const
{
    std::vector<int64_t> ids;
    for (const QModelIndex &i : m_table->selectionModel()->selectedRows())
        ids.push_back(m_model->track(i.row()).id);
    return ids;
}

void LibraryPanel::importFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Import folder"),
                                                          QStandardPaths::writableLocation(QStandardPaths::MusicLocation));
    if (dir.isEmpty())
        return;
    m_station.importer().importFiles(Importer::expand({dir}), currentCategory());
}

void LibraryPanel::importFiles()
{
    QStringList globs;
    for (const QString &e : playlist::audioExtensions() + playlist::playlistExtensions())
        globs << QStringLiteral("*.") + e;
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Import files or playlists"),
                                                            QStandardPaths::writableLocation(QStandardPaths::MusicLocation),
                                                            tr("Audio and playlists (%1)").arg(globs.join(QLatin1Char(' '))));
    if (!files.isEmpty())
        m_station.importer().importFiles(Importer::expand(files), currentCategory());
}

// "Verificar biblioteca": marca os sumidos e reencontra os movidos (tamanho + duração + tags).
void LibraryPanel::verifyLibrary()
{
    Library &lib = m_station.library();
    const auto all = lib.search(QString(), -1, 1000000);
    std::vector<TrackRecord> missing;
    for (const auto &t : all) {
        const bool exists = QFileInfo::exists(t.path);
        if (exists != !t.missing)
            lib.setMissing(t.id, !exists);
        if (!exists)
            missing.push_back(t);
    }
    int found = 0;
    if (!missing.empty()) {
        const QString dir = QFileDialog::getExistingDirectory(
            this, tr("%n file(s) missing. Folder to search for moved files:", "", int(missing.size())),
            QStandardPaths::writableLocation(QStandardPaths::MusicLocation));
        if (!dir.isEmpty()) {
            for (const QString &f : playlist::scanFolder(dir)) {
                const QFileInfo fi(f);
                for (auto it = missing.begin(); it != missing.end(); ++it) {
                    if (it->fileSize != fi.size())
                        continue;
                    const TrackInfo tags = m_station.media().quickTags(f);
                    const bool sameTags = tags.title == it->title && tags.artist == it->artist;
                    const bool sameDur = it->durationMs < 0 || tags.durationMs < 0 || std::llabs(tags.durationMs - it->durationMs) < 1500;
                    if (sameTags && sameDur) {
                        lib.setPath(it->id, f);
                        ++found;
                        missing.erase(it);
                        break;
                    }
                }
            }
        }
    }
    refresh();
    QMessageBox::information(this, tr("Verify library"),
                             tr("%1 file(s) relocated, %2 still missing.").arg(found).arg(missing.size()));
}

void LibraryPanel::contextMenu(const QPoint &pos)
{
    const auto ids = selectedIds();
    if (ids.empty())
        return;
    QMenu menu(this);
    menu.addAction(tr("Add to Player 1 queue"), this, [this, ids] { m_station.enqueueTracks(0, ids, -1); });
    menu.addAction(tr("Add to Player 2 queue"), this, [this, ids] { m_station.enqueueTracks(1, ids, -1); });
    menu.addSeparator();
    const TrackRecord first = m_model->track(m_table->selectionModel()->selectedRows().first().row());
    menu.addAction(tr("Preview (monitoring card)"), this, [this, first] { m_station.preview(first.path, first.cueInMs); });
    menu.addAction(tr("Stop preview"), &m_station, &Station::stopPreview);
    menu.addAction(tr("Edit track…"), this, [this, first] { Q_EMIT editTrackRequested(first.id, first.path); });
    QMenu *add = menu.addMenu(tr("Add to category"));
    for (const auto &c : m_station.library().categories())
        add->addAction(c.name, this, [this, ids, id = c.id] {
            for (int64_t t : ids)
                m_station.library().addToCategory(t, id);
            refresh();
        });
    const int64_t cat = currentCategory();
    if (cat >= 0)
        menu.addAction(tr("Remove from this category"), this, [this, ids, cat] {
            for (int64_t t : ids)
                m_station.library().removeFromCategory(t, cat);
            refresh();
        });
    menu.addAction(tr("Remove from library"), this, [this, ids] {
        if (QMessageBox::question(this, tr("Remove"), tr("Remove %n track(s) from the library? The files stay on disk.", "",
                                                        int(ids.size())))
            == QMessageBox::Yes) {
            for (int64_t t : ids)
                m_station.library().removeTrack(t);
            refresh();
        }
    });
    menu.exec(m_table->viewport()->mapToGlobal(pos));
}

void LibraryPanel::categoryMenu(const QPoint &pos)
{
    QMenu menu(this);
    const int64_t cat = currentCategory();
    Library &lib = m_station.library();
    auto edit = [this, &lib](CategoryRecord c) {
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Category"));
        auto *form = new QFormLayout(&dlg);
        auto *name = new QLineEdit(c.name, &dlg);
        auto *kind = new QComboBox(&dlg);
        const QStringList kinds{QStringLiteral("music"), QStringLiteral("jingle"), QStringLiteral("ad"),
                                QStringLiteral("voice"), QStringLiteral("sfx"), QStringLiteral("other")};
        const QStringList labels{tr("Music"), tr("Jingle"), tr("Commercial"), tr("Voice"), tr("Sound effect"), tr("Other")};
        for (int i = 0; i < kinds.size(); ++i)
            kind->addItem(labels[i], kinds[i]);
        kind->setCurrentIndex(std::max(0, kind->findData(c.kind)));
        auto *noFade = new QCheckBox(tr("No crossfade (hard cut)"), &dlg);
        noFade->setChecked(c.noFade);
        auto *color = new QPushButton(c.color.isEmpty() ? tr("Color…") : c.color, &dlg);
        QString chosen = c.color;
        connect(color, &QPushButton::clicked, &dlg, [&] {
            const QColor col = QColorDialog::getColor(chosen.isEmpty() ? Qt::gray : QColor(chosen), &dlg);
            if (col.isValid()) {
                chosen = col.name();
                color->setText(chosen);
            }
        });
        form->addRow(tr("Name"), name);
        form->addRow(tr("Type"), kind);
        form->addRow(QString(), noFade);
        form->addRow(tr("Color"), color);
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        form->addRow(bb);
        if (dlg.exec() != QDialog::Accepted || name->text().isEmpty())
            return;
        c.name = name->text();
        c.kind = kind->currentData().toString();
        c.noFade = noFade->isChecked();
        c.color = chosen;
        if (c.id < 0)
            lib.addCategory(c);
        else
            lib.updateCategory(c);
        rebuildCategories();
    };
    menu.addAction(tr("New category…"), this, [edit] { edit(CategoryRecord{}); });
    if (cat >= 0) {
        menu.addAction(tr("New subcategory…"), this, [edit, cat] {
            CategoryRecord c;
            c.parentId = cat;
            edit(c);
        });
        menu.addAction(tr("Edit category…"), this, [edit, &lib, cat] {
            if (auto c = lib.categoryById(cat))
                edit(*c);
        });
        menu.addAction(tr("Delete category"), this, [this, &lib, cat] {
            if (QMessageBox::question(this, tr("Delete category"), tr("Delete the category? The tracks stay in the library."))
                == QMessageBox::Yes) {
                lib.removeCategory(cat);
                rebuildCategories();
            }
        });
    }
    menu.exec(m_cats->viewport()->mapToGlobal(pos));
}

void LibraryPanel::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasUrls() && !e->mimeData()->hasFormat(mime::kTracks))
        e->acceptProposedAction();
}

void LibraryPanel::dropEvent(QDropEvent *e)
{
    QStringList paths;
    for (const QUrl &u : e->mimeData()->urls())
        if (u.isLocalFile())
            paths << u.toLocalFile();
    m_station.importer().importFiles(Importer::expand(paths), currentCategory());
    e->acceptProposedAction();
}

} // namespace brs
