// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — leitura e gravação de listas (.m3u, .m3u8, .pls) e varredura de pastas.
#pragma once

#include <QString>
#include <QStringList>

#include <cstdint>
#include <vector>

namespace brs {

struct PlaylistItem {
    QString path;          // absoluto
    QString title;
    QString artist;
    int64_t durationMs = -1;
    bool exists = true;
};

namespace playlist {

// Extensões de áudio aceitas (seção 6.2).
const QStringList &audioExtensions();
const QStringList &playlistExtensions();
bool isAudioFile(const QString &path);
bool isPlaylistFile(const QString &path);

// Lê uma lista. Caminhos relativos são resolvidos pela pasta da lista.
bool load(const QString &path, std::vector<PlaylistItem> &items, QString *error = nullptr);

// Grava .m3u8 com #EXTINF. Caminhos dentro da pasta da lista ficam relativos (seção 7.5).
bool saveM3u8(const QString &path, const std::vector<PlaylistItem> &items, QString *error = nullptr);

// Caminho como deve ser gravado numa lista que fica em `listDir`.
QString pathForList(const QString &absPath, const QString &listDir);

// Conteúdo de áudio de uma pasta, recursivo, em ordem natural de nome (seção 8).
QStringList scanFolder(const QString &dir);

} // namespace playlist
} // namespace brs
