// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — vista da fila com arrastar e soltar (seção 7.1): linha indicadora,
// itens arrastados semitransparentes, rolagem automática nas bordas, prévia da
// hora prevista, Esc cancela, Alt+↑/↓/Home/End, Delete e Ctrl+Z/Ctrl+Shift+Z.
#pragma once

#include <QTreeView>

#include <vector>

namespace brs {

class Station;
class QueueModel;

class QueueView : public QTreeView {
    Q_OBJECT
public:
    QueueView(Station &station, QueueModel *model, QWidget *parent = nullptr);

    std::vector<uint64_t> selectedIds() const;
    void selectIds(const std::vector<uint64_t> &ids);
    // Move a seleção (Alt+↑/↓: ±1; Alt+Home/End: topo/fim).
    void moveSelection(int delta, bool toEdge);
    void removeSelection();

Q_SIGNALS:
    void editTrackRequested(int64_t trackId, const QString &path);
    void savePlaylistRequested();

protected:
    void startDrag(Qt::DropActions supported) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dragMoveEvent(QDragMoveEvent *e) override;
    void dragLeaveEvent(QDragLeaveEvent *e) override;
    void dropEvent(QDropEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;

private:
    int dropRow(const QPoint &pos) const;
    void insertSeparator();

    Station &m_station;
    QueueModel *m_model;
};

} // namespace brs
