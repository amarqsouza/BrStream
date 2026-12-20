// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — biblioteca (seção 13.2): árvore de categorias + tabela de faixas com
// busca instantânea; editar tags/pontos; arrastar para qualquer fila ou player.
#pragma once

#include <QAbstractTableModel>
#include <QWidget>

#include <vector>

#include "library/Library.h"

class QLineEdit;
class QTableView;
class QTimer;
class QToolButton;
class QTreeWidget;
class QLabel;

namespace brs {

class Station;

class TrackTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { ColTitle, ColArtist, ColAlbum, ColDuration, ColPlays, ColLastPlayed, ColCount };
    explicit TrackTableModel(QObject *parent = nullptr) : QAbstractTableModel(parent) {}
    void setTracks(std::vector<TrackRecord> tracks);
    const TrackRecord &track(int row) const { return m_tracks[size_t(row)]; }
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_tracks.size()); }
    int columnCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : ColCount; }
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;

private:
    std::vector<TrackRecord> m_tracks;
};

class LibraryPanel : public QWidget {
    Q_OBJECT
public:
    explicit LibraryPanel(Station &station, QWidget *parent = nullptr);
    void refresh();
    void setSearch(const QString &text);
    TrackTableModel *model() const { return m_model; }
    QTableView *table() const { return m_table; }
    int64_t currentCategory() const;

    void importFolder();
    void importFiles();
    void verifyLibrary();

Q_SIGNALS:
    void editTrackRequested(int64_t trackId, const QString &path);

protected:
    void changeEvent(QEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    void retranslateUi();
    void fitTitleColumn();
    void rebuildCategories();
    std::vector<int64_t> selectedIds() const;
    void contextMenu(const QPoint &pos);
    void categoryMenu(const QPoint &pos);

    Station &m_station;
    QTreeWidget *m_cats;
    QLineEdit *m_search;
    QTableView *m_table;
    TrackTableModel *m_model;
    QTimer *m_debounce;
    QToolButton *m_importFolder;
    QToolButton *m_importFiles;
    QToolButton *m_verify;
    QLabel *m_count;
};

} // namespace brs
