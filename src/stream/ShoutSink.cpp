// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stream/ShoutSink.h"

#include <shout/shout.h>

#include <QUrl>

#include "stream/IcyHttpSink.h"

#include <mutex>

namespace brs {

namespace {
void ensureShoutInit()
{
    static std::once_flag once;
    std::call_once(once, [] { shout_init(); });
}
} // namespace

ShoutSink::ShoutSink(ServerConfig cfg, int sampleRate, int channels)
    : m_cfg(std::move(cfg)), m_rate(sampleRate), m_channels(channels)
{
    ensureShoutInit();
}

ShoutSink::~ShoutSink() { disconnect(); }

bool ShoutSink::connect()
{
    disconnect();
    m_shout = shout_new();
    if (!m_shout) {
        m_error = QStringLiteral("shout_new falhou");
        return false;
    }
    const QByteArray host = m_cfg.host.toUtf8();
    const QByteArray pass = m_cfg.password.toUtf8();
    const QByteArray user = m_cfg.user.toUtf8();
    const QByteArray mount = m_cfg.mount.isEmpty() ? QByteArray("/") : m_cfg.mount.toUtf8();
    const QByteArray name = m_cfg.name.toUtf8();
    const QByteArray genre = m_cfg.genre.toUtf8();
    const QByteArray desc = m_cfg.description.toUtf8();
    const QByteArray url = m_cfg.url.toUtf8();
    const QByteArray bitrate = QByteArray::number(m_cfg.bitrateKbps);
    const QByteArray rate = QByteArray::number(m_rate);
    const QByteArray channels = QByteArray::number(m_channels);

    int err = SHOUTERR_SUCCESS;
    auto chk = [&](int r) {
        if (err == SHOUTERR_SUCCESS && r != SHOUTERR_SUCCESS)
            err = r;
    };
    chk(shout_set_host(m_shout, host.constData()));
    chk(shout_set_port(m_shout, static_cast<unsigned short>(m_cfg.port)));
    chk(shout_set_password(m_shout, pass.constData()));
    if (m_cfg.protocol == ServerConfig::Protocol::Icecast) {
        chk(shout_set_protocol(m_shout, SHOUT_PROTOCOL_HTTP));
        chk(shout_set_mount(m_shout, mount.constData()));
        chk(shout_set_user(m_shout, user.constData()));
    } else {
        chk(shout_set_protocol(m_shout, SHOUT_PROTOCOL_ICY));
        chk(shout_set_mount(m_shout, "/")); // sem mount a libshout 2.4.6 quebra nos metadados ICY
    }
    chk(shout_set_content_format(m_shout, SHOUT_FORMAT_MP3, SHOUT_USAGE_AUDIO, nullptr));
    chk(shout_set_tls(m_shout, m_cfg.tls ? SHOUT_TLS_AUTO_NO_PLAIN : SHOUT_TLS_DISABLED));
    chk(shout_set_nonblocking(m_shout, 0));
    chk(shout_set_agent(m_shout, "BrStream/" BRSTREAM_VERSION));
    if (!name.isEmpty())
        chk(shout_set_meta(m_shout, SHOUT_META_NAME, name.constData()));
    if (!genre.isEmpty())
        chk(shout_set_meta(m_shout, SHOUT_META_GENRE, genre.constData()));
    if (!desc.isEmpty())
        chk(shout_set_meta(m_shout, SHOUT_META_DESCRIPTION, desc.constData()));
    if (!url.isEmpty())
        chk(shout_set_meta(m_shout, SHOUT_META_URL, url.constData()));
    chk(shout_set_public(m_shout, m_cfg.isPublic ? 1 : 0));
    chk(shout_set_audio_info(m_shout, SHOUT_AI_BITRATE, bitrate.constData()));
    chk(shout_set_audio_info(m_shout, SHOUT_AI_SAMPLERATE, rate.constData()));
    chk(shout_set_audio_info(m_shout, SHOUT_AI_CHANNELS, channels.constData()));
    if (err != SHOUTERR_SUCCESS) {
        m_error = QString::fromUtf8(shout_get_error(m_shout));
        disconnect();
        return false;
    }
    err = shout_open(m_shout);
    if (err != SHOUTERR_SUCCESS && err != SHOUTERR_CONNECTED) {
        m_error = QStringLiteral("%1 (%2)").arg(QString::fromUtf8(shout_get_error(m_shout)), m_cfg.toDisplayUrl());
        disconnect();
        return false;
    }
    m_connected = true;
    return true;
}

void ShoutSink::disconnect()
{
    if (m_shout) {
        if (m_connected)
            shout_close(m_shout);
        shout_free(m_shout);
        m_shout = nullptr;
    }
    m_connected = false;
}

bool ShoutSink::send(const uint8_t *data, size_t size)
{
    if (!m_connected)
        return false;
    const int err = shout_send(m_shout, data, size);
    if (err != SHOUTERR_SUCCESS) {
        m_error = QString::fromUtf8(shout_get_error(m_shout));
        disconnect();
        return false;
    }
    return true;
}

bool ShoutSink::setMetadata(const QString &song)
{
    if (!m_connected)
        return false;
    if (m_cfg.protocol == ServerConfig::Protocol::Shoutcast1) {
        // SHOUTcast v1: o admin.cgi direto (o caminho ICY de metadados da libshout 2.4.6 trava).
        const int code = IcyHttpSink::httpGet(m_cfg.host, m_cfg.port, false,
                                              "/admin.cgi?pass=" + QUrl::toPercentEncoding(m_cfg.password)
                                                  + "&mode=updinfo&song=" + QUrl::toPercentEncoding(song),
                                              "User-Agent: Mozilla/5.0 (BrStream)\r\n");
        if (code != 200)
            m_error = QStringLiteral("metadados recusados (HTTP %1)").arg(code);
        return code == 200;
    }
    shout_metadata_t *meta = shout_metadata_new();
    const QByteArray text = song.toUtf8();
    int err = shout_metadata_add(meta, "song", text.constData());
    if (err == SHOUTERR_SUCCESS)
        err = shout_set_metadata_utf8(m_shout, meta);
    shout_metadata_free(meta);
    if (err != SHOUTERR_SUCCESS) {
        m_error = QString::fromUtf8(shout_get_error(m_shout));
        return false;
    }
    return true;
}

} // namespace brs
