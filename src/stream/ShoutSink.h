// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — envio por libshout (Icecast 2 e SHOUTcast v1).
#pragma once

#include "stream/ServerConfig.h"
#include "stream/StreamSink.h"

typedef struct shout shout_t;

namespace brs {

class ShoutSink final : public StreamSink {
public:
    // format: "mp3" (libshout só leva MP3 e Ogg; AAC usa o IcyHttpSink, Fase 2).
    ShoutSink(ServerConfig cfg, int sampleRate, int channels);
    ~ShoutSink() override;

    bool connect() override;
    void disconnect() override;
    bool isConnected() const override { return m_connected; }
    bool send(const uint8_t *data, size_t size) override;
    bool setMetadata(const QString &song) override;
    QString describe() const override { return m_cfg.toDisplayUrl(); }

private:
    ServerConfig m_cfg;
    int m_rate;
    int m_channels;
    shout_t *m_shout = nullptr;
    bool m_connected = false;
};

} // namespace brs
