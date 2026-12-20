// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "media/DefaultMedia.h"

#include <QFileInfo>

#include "decode/FfmpegDecoder.h"
#include "encode/FdkaacProcessEncoder.h"
#include "encode/FfmpegAacEncoder.h"
#include "encode/LameEncoder.h"
#include "engine/AudioBackend.h"
#include "engine/JackBackend.h"
#include "library/TagReader.h"
#include "stream/IcyHttpSink.h"
#include "stream/ShoutSink.h"

namespace brs {

std::unique_ptr<AudioDecoder> DefaultMedia::decoder(const QString &path) { return FfmpegDecoder::create(path); }

std::unique_ptr<AudioBackend> DefaultMedia::backend(const QString &name)
{
    if (name == QLatin1String("null"))
        return std::make_unique<NullBackend>(NullBackend::Mode::Realtime, 48000, 1024);
    return std::make_unique<JackBackend>();
}

namespace {
void applyTags(TrackInfo &r, const TrackTags &t, const QString &path)
{
    r.title = t.title.isEmpty() ? QFileInfo(path).completeBaseName() : t.title;
    r.artist = t.artist;
    r.album = t.album;
    r.genre = t.genre;
    r.year = t.year;
    if (r.durationMs < 0)
        r.durationMs = t.durationMs;
}
} // namespace

TrackInfo DefaultMedia::analyze(const QString &path, const std::atomic<bool> *cancel)
{
    FfmpegDecoder dec(path);
    TrackInfo r = BasicMediaProvider::analyzeWith(dec, -45.0f, cancel);
    applyTags(r, readTags(path), path);
    return r;
}

TrackInfo DefaultMedia::quickTags(const QString &path)
{
    TrackInfo r;
    const TrackTags t = readTags(path);
    r.ok = t.ok;
    applyTags(r, t, path);
    return r;
}

std::unique_ptr<Encoder> DefaultMedia::encoder(const QString &format)
{
    if (format == QLatin1String("aac"))
        return std::make_unique<FfmpegAacEncoder>();
    if (format == QLatin1String("heaac"))
        return std::make_unique<FdkaacProcessEncoder>(false);
    if (format == QLatin1String("heaacv2"))
        return std::make_unique<FdkaacProcessEncoder>(true);
    return std::make_unique<LameEncoder>();
}

std::unique_ptr<StreamSink> DefaultMedia::sink(const ServerConfig &cfg, const QString &format, int sampleRate, int channels)
{
    // MP3 pela libshout; AAC pelo cliente próprio (a libshout não leva AAC).
    if (format == QLatin1String("mp3"))
        return std::make_unique<ShoutSink>(cfg, sampleRate, channels);
    const QString mime = format == QLatin1String("aac") ? QStringLiteral("audio/aac") : QStringLiteral("audio/aacp");
    return std::make_unique<IcyHttpSink>(cfg, mime, sampleRate, channels);
}

QStringList DefaultMedia::encoderFormats() const
{
    QStringList f{QStringLiteral("mp3"), QStringLiteral("aac")};
    if (FdkaacProcessEncoder::available())
        f << QStringLiteral("heaac") << QStringLiteral("heaacv2");
    return f;
}

} // namespace brs
