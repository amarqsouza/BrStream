// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — painel de playlists (seção 7.5): a pasta de playlists com nome,
// faixas, duração e data; busca; recentes; renomear, duplicar, excluir (lixeira);
// arrastar para as filas; soltar faixas numa playlist; editor fora do ar.
#pragma once

#include <QHash>
#include <QWidget>

class QLineEdit;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace brs {

class Station;

class PlaylistsPanel : public QWidget {
    Q_OBJECT
public:
    explicit PlaylistsPanel(Station &station, QWidget *parent = nullptr);
    void refresh();
    QTreeWidget *tree() const { return m_tree; }
    // Acrescenta arquivos ao fim de uma playlist (soltar faixas sobre ela).
    bool appendToPlaylist(const QString &playlist, const QStringList &files);
    void openEditor(const QString &playlist);

protected:
    void changeEvent(QEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Info {
        qint64 mtime = 0;
        int tracks = 0;
        int64_t durationMs = 0;
    };
    void retranslateUi();
    QString pathOf(QTreeWidgetItem *it) const;
    void contextMenu(const QPoint &pos);
    void showRecent();

    Station &m_station;
    QLineEdit *m_search;
    QToolButton *m_recent;
    QToolButton *m_refresh;
    QTreeWidget *m_tree;
    QHash<QString, Info> m_cache;
};

} // namespace brs
