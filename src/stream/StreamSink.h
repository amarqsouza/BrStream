// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — destino de um encoder (servidor Icecast/SHOUTcast ou arquivo).
#pragma once

#include <QString>

#include <cstddef>
#include <cstdint>

namespace brs {

class StreamSink {
public:
    virtual ~StreamSink() = default;
    // Conecta (bloqueante; roda na thread do encoder).
    virtual bool connect() = 0;
    virtual void disconnect() = 0;
    virtual bool isConnected() const = 0;
    // Envia bytes codificados. false = conexão caiu.
    virtual bool send(const uint8_t *data, size_t size) = 0;
    // Troca o "Artista - Título" sem interromper o áudio (seção 12.3).
    virtual bool setMetadata(const QString &song) = 0;
    virtual QString describe() const = 0;
    virtual QString errorString() const { return m_error; }

protected:
    QString m_error;
};

} // namespace brs
