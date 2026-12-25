// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — modo sem interface (operação de servidor e teste de longa duração).
#pragma once

#include <QString>
#include <QStringList>

namespace brs {

class MediaProvider;
struct StationPaths;

struct HeadlessOptions {
    QStringList sources;   // pastas, arquivos ou playlists
    QString streamUrl;     // icecast://source:senha@host:porta/mount
    QStringList encoders;  // formato:kbps:url (repetível): mp3, aac, heaac, heaacv2
    int bitrateKbps = 128;
    QString audio = QStringLiteral("jack");
    bool connectCards = true; // --no-connect: não liga as saídas às placas
    int durationSec = 0;   // 0 = até ser interrompido
    QString reportPath;    // JSON com as métricas, reescrito a cada 10 s
    bool loop = true;      // recoloca as fontes quando a fila acaba
    int standbySec = 300;
    int crossfadeMs = 4000;
};

int runHeadless(MediaProvider &media, const StationPaths &paths, const HeadlessOptions &opt);

} // namespace brs
