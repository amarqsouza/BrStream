// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — modelo da fila de um player (seção 7.1). A primeira linha é a
// faixa no ar (travada); depois vêm os itens da fila com a hora prevista.
#pragma once

#include <QAbstractTableModel>
#include <QHash>
#include <QSet>

#include <cstdint>
#include <functional>
#include <vector>

#include "automation/QueueManager.h"

namespace brs {

class Station;
enum class DropImportMode;

class QueueModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { ColStart, ColTitle, ColArtist, ColDuration, ColCategory, ColCount };
    enum Role { IdRole = Qt::UserRole + 1, PathRole, SeparatorRole, PinnedRole };

    QueueModel(Station &station, int player, QObject *parent = nullptr);

    int player() const { return m_player; }
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    Qt::DropActions supportedDropActions() const override;
    Qt::DropActions supportedDragActions() const override;
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    bool canDropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                         const QModelIndex &parent) const override;
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column, const QModelIndex &parent) override;

    // Linha do modelo ↔ posição na fila (a linha 0 é a faixa no ar, se houver).
    int offset() const;
    int queuePosForRow(int row) const;
    uint64_t idAt(int row) const;
    int rowOfId(uint64_t id) const;
    bool isCurrentRow(int row) const { return offset() == 1 && row == 0; }

    // Hora prevista durante o arrasto (prévia), como se os itens já estivessem em `row`.
    void setDragPreview(const std::vector<uint64_t> &ids, int row);
    void clearDragPreview();
    // Itens sendo arrastados (desenhados semitransparentes no lugar de origem).
    void setDragging(const QSet<uint64_t> &ids);

    void refresh();      // a fila mudou
    void refreshTimes(); // só as horas (1×/s)

    // Pergunta o modo de importação quando a configuração é "ask" (seção 8).
    std::function<bool(DropImportMode &mode)> askImportMode;
    // Quanto tempo levou a última soltura (aceite: interface responsiva).
    qint64 lastDropMs() const { return m_lastDropMs; }

private:
    struct Times {
        std::vector<int64_t> start; // por linha do modelo
        int64_t currentStart = -1;
    };
    Times computeTimes(const std::vector<QueueEntry> &entries) const;
    const QueueEntry *entryAt(int row) const;
    QString formatClock(int64_t ms) const;

    Station &m_station;
    int m_player;
    Times m_times;
    QHash<uint64_t, int64_t> m_previewStart; // id → hora prevista na prévia
    bool m_previewing = false;
    QSet<uint64_t> m_dragging;
    qint64 m_lastDropMs = 0;
};

QString formatDuration(int64_t ms);

} // namespace brs
