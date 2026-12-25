// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/QueueView.h"

#include <QContextMenuEvent>
#include <QDateTime>
#include <QDrag>
#include <QDragEnterEvent>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QRegularExpression>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QTimer>

#include "app/Station.h"
#include "ui/MimeTypes.h"
#include "ui/QueueModel.h"

namespace brs {

QueueView::QueueView(Station &station, QueueModel *model, QWidget *parent)
    : QTreeView(parent), m_station(station), m_model(model)
{
    setModel(model);
    setRootIsDecorated(false);
    setUniformRowHeights(true);
    setAlternatingRowColors(true);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::MoveAction);
    setAutoScroll(true);
    setAutoScrollMargin(28); // perto da borda, rola sozinha
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(QueueModel::ColStart, QHeaderView::ResizeToContents);
    header()->setSectionResizeMode(QueueModel::ColTitle, QHeaderView::Stretch);
    header()->setSectionResizeMode(QueueModel::ColArtist, QHeaderView::Stretch);
    header()->setSectionResizeMode(QueueModel::ColDuration, QHeaderView::ResizeToContents);
    header()->setSectionResizeMode(QueueModel::ColCategory, QHeaderView::ResizeToContents);
    auto *timer = new QTimer(this);
    timer->setInterval(1000);
    connect(timer, &QTimer::timeout, model, &QueueModel::refreshTimes);
    timer->start();
    connect(this, &QTreeView::doubleClicked, this, [this](const QModelIndex &i) {
        const QueueEntry *e = nullptr;
        const uint64_t id = m_model->idAt(i.row());
        if (id)
            e = m_station.player(m_model->player()).entry(id);
        if (e && !e->isSeparator())
            Q_EMIT editTrackRequested(e->trackId, e->path);
    });
}

std::vector<uint64_t> QueueView::selectedIds() const
{
    std::vector<std::pair<int, uint64_t>> rows;
    for (const QModelIndex &i : selectionModel()->selectedRows())
        if (const uint64_t id = m_model->idAt(i.row()))
            rows.emplace_back(i.row(), id);
    std::sort(rows.begin(), rows.end());
    std::vector<uint64_t> out;
    for (const auto &[r, id] : rows)
        out.push_back(id);
    return out;
}

void QueueView::selectIds(const std::vector<uint64_t> &ids)
{
    QItemSelection sel;
    for (uint64_t id : ids) {
        const int r = m_model->rowOfId(id);
        if (r >= 0)
            sel.select(m_model->index(r, 0), m_model->index(r, QueueModel::ColCount - 1));
    }
    selectionModel()->select(sel, QItemSelectionModel::ClearAndSelect);
    if (!ids.empty())
        scrollTo(m_model->index(std::max(0, m_model->rowOfId(ids.front())), 0));
}

void QueueView::startDrag(Qt::DropActions supported)
{
    const std::vector<uint64_t> ids = selectedIds();
    if (ids.empty())
        return;
    QMimeData *md = m_model->mimeData(selectionModel()->selectedIndexes());
    auto *drag = new QDrag(this);
    drag->setMimeData(md);
    // Rótulo do arrasto: quantas faixas.
    QPixmap pm(220, 24);
    pm.fill(QColor(40, 40, 40, 200));
    QPainter p(&pm);
    p.setPen(Qt::white);
    p.drawText(pm.rect().adjusted(6, 0, -6, 0), Qt::AlignVCenter,
               tr("%n item(s)", "", int(ids.size())));
    p.end();
    drag->setPixmap(pm);
    m_model->setDragging(QSet<uint64_t>(ids.begin(), ids.end()));
    // A fila é alterada por quem recebe (QueueManager); a vista nunca apaga linhas.
    drag->exec(supported, Qt::MoveAction);
    m_model->setDragging({});
    m_model->clearDragPreview();
}

int QueueView::dropRow(const QPoint &pos) const
{
    const QModelIndex i = indexAt(pos);
    if (!i.isValid())
        return m_model->rowCount();
    const QRect r = visualRect(i);
    int row = i.row() + (pos.y() > r.center().y() ? 1 : 0);
    return std::max(row, m_model->offset()); // nada entra antes da faixa no ar
}

void QueueView::dragEnterEvent(QDragEnterEvent *e)
{
    QTreeView::dragEnterEvent(e);
    if (!m_model->canDropMimeData(e->mimeData(), e->proposedAction(), -1, -1, {}))
        return;
    if (e->mimeData()->hasFormat(mime::kQueueItems))
        e->acceptProposedAction();
    else
        mime::acceptCopy(e);
}

void QueueView::dragMoveEvent(QDragMoveEvent *e)
{
    QTreeView::dragMoveEvent(e); // linha indicadora e rolagem automática
    const QMimeData *md = e->mimeData();
    if (!m_model->canDropMimeData(md, e->proposedAction(), -1, -1, {})) {
        e->ignore();
        return;
    }
    if (md->hasFormat(mime::kQueueItems)) {
        int from = 0;
        std::vector<uint64_t> ids;
        mime::unpackQueueItems(md->data(mime::kQueueItems), from, ids);
        // Entre filas: arrastar move; Ctrl+arrastar copia.
        if (from != m_model->player())
            e->setDropAction((e->modifiers() & Qt::ControlModifier) ? Qt::CopyAction : Qt::MoveAction);
        else
            e->setDropAction(Qt::MoveAction);
        if (from == m_model->player())
            m_model->setDragPreview(ids, dropRow(e->position().toPoint()));
    } else {
        e->setDropAction(Qt::CopyAction);
    }
    e->accept();
}

void QueueView::dragLeaveEvent(QDragLeaveEvent *e)
{
    m_model->clearDragPreview(); // soltar fora da lista cancela sem mudar nada
    QTreeView::dragLeaveEvent(e);
}

void QueueView::dropEvent(QDropEvent *e)
{
    const int row = dropRow(e->position().toPoint());
    Qt::DropAction action = e->dropAction();
    if (e->mimeData()->hasFormat(mime::kQueueItems)) {
        int from = 0;
        std::vector<uint64_t> ids;
        mime::unpackQueueItems(e->mimeData()->data(mime::kQueueItems), from, ids);
        action = (from != m_model->player() && (e->modifiers() & Qt::ControlModifier)) ? Qt::CopyAction : Qt::MoveAction;
        m_model->dropMimeData(e->mimeData(), action, row, 0, {});
        if (from == m_model->player())
            selectIds(ids);
        // Ignore para a origem não tentar apagar as linhas.
        e->setDropAction(Qt::IgnoreAction);
        e->accept();
    } else {
        m_model->dropMimeData(e->mimeData(), Qt::CopyAction, row, 0, {});
        mime::acceptCopy(e);
    }
    m_model->clearDragPreview();
    stopAutoScroll();
    setState(NoState);
    viewport()->update();
}

void QueueView::moveSelection(int delta, bool toEdge)
{
    const std::vector<uint64_t> ids = selectedIds();
    if (ids.empty())
        return;
    QueueManager &q = m_station.player(m_model->player());
    int first = q.indexOf(ids.front()), last = q.indexOf(ids.back());
    int row;
    if (toEdge)
        row = delta < 0 ? 0 : int(q.entries().size());
    else
        row = delta < 0 ? first - 1 : last + 2;
    q.moveMany(ids, std::clamp(row, 0, int(q.entries().size())));
    selectIds(ids);
}

void QueueView::removeSelection()
{
    m_station.player(m_model->player()).removeMany(selectedIds());
}

void QueueView::insertSeparator()
{
    bool ok = false;
    const QString label = QInputDialog::getText(this, tr("Time marker"), tr("Label (e.g. \"12:00 — Top of the hour\")"),
                                                QLineEdit::Normal, QString(), &ok);
    if (!ok || label.isEmpty())
        return;
    QueueEntry sep;
    sep.kind = QueueEntry::Kind::Separator;
    sep.title = label;
    const QRegularExpressionMatch m = QRegularExpression(QStringLiteral("(\\d{1,2})[:h](\\d{2})")).match(label);
    if (m.hasMatch())
        sep.scheduled = QTime(m.captured(1).toInt(), m.captured(2).toInt());
    const auto sel = selectedIds();
    QueueManager &q = m_station.player(m_model->player());
    q.insert(sel.empty() ? -1 : q.indexOf(sel.front()), sep);
}

void QueueView::keyPressEvent(QKeyEvent *e)
{
    const auto mods = e->modifiers();
    QueueManager &q = m_station.player(m_model->player());
    if (mods == Qt::AltModifier) {
        switch (e->key()) {
        case Qt::Key_Up: moveSelection(-1, false); return;
        case Qt::Key_Down: moveSelection(+1, false); return;
        case Qt::Key_Home: moveSelection(-1, true); return;
        case Qt::Key_End: moveSelection(+1, true); return;
        }
    }
    if (e->matches(QKeySequence::Delete) || e->key() == Qt::Key_Delete) {
        removeSelection();
        return;
    }
    if (e->matches(QKeySequence::Undo)) {
        q.undo();
        return;
    }
    if (e->matches(QKeySequence::Redo) || (e->key() == Qt::Key_Z && mods == (Qt::ControlModifier | Qt::ShiftModifier))) {
        q.redo();
        return;
    }
    if (e->matches(QKeySequence::Save)) {
        Q_EMIT savePlaylistRequested();
        return;
    }
    QTreeView::keyPressEvent(e);
}

void QueueView::contextMenuEvent(QContextMenuEvent *e)
{
    const int p = m_model->player();
    QueueManager &q = m_station.player(p);
    const auto ids = selectedIds();
    QMenu menu(this);
    QAction *remove = menu.addAction(tr("Remove"), this, &QueueView::removeSelection);
    remove->setEnabled(!ids.empty());
    QAction *lock = menu.addAction(tr("Lock (automation won't remove)"));
    lock->setCheckable(true);
    lock->setEnabled(ids.size() == 1);
    if (ids.size() == 1)
        lock->setChecked(q.entry(ids.front()) && q.entry(ids.front())->locked);
    connect(lock, &QAction::toggled, this, [&q, ids](bool on) { q.setLocked(ids.front(), on); });
    menu.addSeparator();
    menu.addAction(tr("Move to Player %1").arg(2 - p), this, [this, ids, p] { m_station.transfer(p, 1 - p, ids, -1, false); })
        ->setEnabled(!ids.empty());
    menu.addAction(tr("Copy to Player %1").arg(2 - p), this, [this, ids, p] { m_station.transfer(p, 1 - p, ids, -1, true); })
        ->setEnabled(!ids.empty());
    menu.addSeparator();
    menu.addAction(tr("Insert time marker…"), this, &QueueView::insertSeparator);
    menu.addAction(tr("Shuffle"), this, [&q] { q.shuffle(uint32_t(QDateTime::currentMSecsSinceEpoch())); });
    menu.addAction(tr("Clear queue"), this, [&q] { q.clear(); });
    menu.addSeparator();
    menu.addAction(tr("Undo"), this, [&q] { q.undo(); })->setEnabled(q.canUndo());
    menu.addAction(tr("Redo"), this, [&q] { q.redo(); })->setEnabled(q.canRedo());
    menu.addAction(tr("Save queue as playlist…"), this, &QueueView::savePlaylistRequested);
    menu.exec(e->globalPos());
}

} // namespace brs
