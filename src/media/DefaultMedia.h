// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — provedor de mídia de produção: FFmpeg, JACK, LAME, libshout, TagLib.
#pragma once

#include "app/MediaProvider.h"

namespace brs {

class DefaultMedia final : public MediaProvider {
public:
    std::unique_ptr<AudioDecoder> decoder(const QString &path) override;
    std::unique_ptr<AudioBackend> backend(const QString &name) override;
    TrackInfo analyze(const QString &path, const std::atomic<bool> *cancel = nullptr) override;
    std::unique_ptr<Encoder> encoder(const QString &format) override;
    std::unique_ptr<StreamSink> sink(const ServerConfig &cfg, const QString &format, int sampleRate, int channels) override;
    QStringList encoderFormats() const override;
    TrackInfo quickTags(const QString &path) override;
};

} // namespace brs
