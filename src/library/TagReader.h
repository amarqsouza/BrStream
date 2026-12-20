// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — leitura de tags (TagLib 2).
#pragma once

#include <QString>

#include <cstdint>

namespace brs {

struct TrackTags {
    bool ok = false;
    QString title;
    QString artist;
    QString album;
    QString genre;
    int year = 0;
    int64_t durationMs = -1;
};

TrackTags readTags(const QString &path);

} // namespace brs
