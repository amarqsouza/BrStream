// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — abrir e salvar playlists como itens de fila (seção 7.5):
// .m3u/.m3u8/.pls e o formato próprio .brpl (JSON).
#pragma once

#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <vector>

#include "automation/QueueManager.h"

namespace brs {

// Configurações do player guardadas no .brpl. Só valem ao abrir com "substituir".
struct PlayerSettings {
    LoopMode loop = LoopMode::Off;
    QueueEndAction endAction = QueueEndAction::Stop;
    QString endPlaylist;
    QString output; // main | main_stream | stream | monitor:<id>
};

struct PlaylistLoad {
    std::vector<QueueEntry> entries;
    std::optional<PlayerSettings> settings; // só no .brpl
    QStringList warnings;
    QStringList missing;   // arquivos não encontrados
    QStringList relocated; // "antigo → novo"
};

// Acha o caminho novo de um arquivo sumido (ex.: pela biblioteca).
using Relocator = std::function<std::optional<QString>(const QueueEntry &missing)>;

// Abre qualquer playlist suportada, expandindo playlists dentro dela até `depth` níveis.
bool loadPlaylistEntries(const QString &path, PlaylistLoad &out, const Relocator &relocate = {}, int depth = 3);

// Salva .m3u8 (padrão) ou .brpl, pela extensão.
bool savePlaylistEntries(const QString &path, const std::vector<QueueEntry> &entries,
                         const std::optional<PlayerSettings> &settings = std::nullopt, QString *error = nullptr);

// Itens soltos numa fila (seção 8): arquivos, pastas (só músicas, em ordem
// natural) e playlists (inteiras, com os pontos e separadores do .brpl), na
// ordem recebida. As configurações de player de um .brpl não são aplicadas.
struct DropExpansion {
    std::vector<QueueEntry> entries;
    QStringList rejected;   // formatos não suportados
    QStringList warnings;   // listas ilegíveis, referências circulares
    int missing = 0;        // itens de playlist não encontrados
    QStringList relocated;
};
DropExpansion expandDrop(const QStringList &paths, const Relocator &relocate = {});

QString loopModeName(LoopMode m);
LoopMode loopModeFromName(const QString &s);
QString endActionName(QueueEndAction a);
QueueEndAction endActionFromName(const QString &s);

} // namespace brs
