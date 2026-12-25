// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — tipos MIME dos arrastos internos (seção 8).
#pragma once

#include <QByteArray>
#include <QDataStream>
#include <QDropEvent>
#include <QIODevice>
#include <QList>
#include <QMimeData>
#include <QString>

#include <cstdint>
#include <vector>

namespace brs::mime {

// Itens de uma fila: player de origem + ids (arrastar move; Ctrl copia).
inline const QString kQueueItems = QStringLiteral("application/x-brstream-queue-items");
// Faixas da biblioteca (ids no banco).
inline const QString kTracks = QStringLiteral("application/x-brstream-tracks");
// Playlist do painel (caminho).
inline const QString kPlaylist = QStringLiteral("application/x-brstream-playlist");
// Botão do quadro de vinhetas (página, posição) — troca de lugar no modo de edição.
inline const QString kSfxButton = QStringLiteral("application/x-brstream-sfx-button");

// Aceita sempre como cópia. Com o Shift, o sistema propõe mover, e quem aceita "mover" pode
// fazer o gerenciador de arquivos apagar o original (no Windows, é o que acontece).
inline void acceptCopy(QDropEvent *e)
{
    e->setDropAction(Qt::CopyAction);
    e->accept();
}

inline QByteArray packQueueItems(int player, const std::vector<uint64_t> &ids)
{
    QByteArray b;
    QDataStream s(&b, QIODevice::WriteOnly);
    s << qint32(player) << quint32(ids.size());
    for (uint64_t id : ids)
        s << quint64(id);
    return b;
}

inline bool unpackQueueItems(const QByteArray &b, int &player, std::vector<uint64_t> &ids)
{
    QDataStream s(b);
    qint32 p = 0;
    quint32 n = 0;
    s >> p >> n;
    player = p;
    ids.clear();
    for (quint32 i = 0; i < n && !s.atEnd(); ++i) {
        quint64 id = 0;
        s >> id;
        ids.push_back(id);
    }
    return s.status() == QDataStream::Ok;
}

inline QByteArray packTracks(const std::vector<int64_t> &ids)
{
    QByteArray b;
    QDataStream s(&b, QIODevice::WriteOnly);
    s << quint32(ids.size());
    for (int64_t id : ids)
        s << qint64(id);
    return b;
}

inline std::vector<int64_t> unpackTracks(const QByteArray &b)
{
    QDataStream s(b);
    quint32 n = 0;
    s >> n;
    std::vector<int64_t> ids;
    for (quint32 i = 0; i < n && !s.atEnd(); ++i) {
        qint64 id = 0;
        s >> id;
        ids.push_back(id);
    }
    return ids;
}

} // namespace brs::mime
