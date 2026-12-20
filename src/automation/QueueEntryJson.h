// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — QueueEntry ↔ JSON (fila salva no banco e playlists .brpl).
#pragma once

#include <QJsonObject>
#include <QString>

#include "automation/QueueManager.h"

namespace brs {

// listDir não vazio: caminhos dentro dessa pasta ficam relativos (seção 7.5).
QJsonObject entryToJson(const QueueEntry &e, const QString &listDir = {});
QueueEntry entryFromJson(const QJsonObject &o, const QString &listDir = {});

} // namespace brs
