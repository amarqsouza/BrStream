// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "library/TagReader.h"

#include <QFile>

#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/tag.h>

namespace brs {

namespace {
QString qs(const TagLib::String &s) { return QString::fromStdString(s.to8Bit(true)).trimmed(); }
} // namespace

TrackTags readTags(const QString &path)
{
    TrackTags t;
    const QByteArray file = QFile::encodeName(path);
    TagLib::FileRef ref(file.constData(), true, TagLib::AudioProperties::Fast);
    if (ref.isNull())
        return t;
    t.ok = true;
    if (const TagLib::Tag *tag = ref.tag()) {
        t.title = qs(tag->title());
        t.artist = qs(tag->artist());
        t.album = qs(tag->album());
        t.genre = qs(tag->genre());
        t.year = int(tag->year());
    }
    if (const TagLib::AudioProperties *ap = ref.audioProperties())
        t.durationMs = ap->lengthInMilliseconds();
    return t;
}

} // namespace brs
