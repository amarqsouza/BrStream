// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — HE-AAC v1/v2 pelo programa fdkaac como processo externo: PCM
// float pela entrada padrão, ADTS pela saída (seção 12.1). Nunca linka a
// libfdk-aac. Se o processo cair ou travar, só este encoder é reiniciado.
#pragma once

#include <sys/types.h>

#include "encode/Encoder.h"

namespace brs {

class FdkaacProcessEncoder final : public Encoder {
public:
    explicit FdkaacProcessEncoder(bool heAacV2) : m_v2(heAacV2) {}
    ~FdkaacProcessEncoder() override;

    // O encoder só aparece se o fdkaac estiver no PATH.
    static bool available();

    bool open(int sampleRate, int channels, int bitrateKbps) override;
    bool encode(const float *interleaved, int frames, std::vector<uint8_t> &out) override;
    void flush(std::vector<uint8_t> &out) override;
    void close() override;
    QString mimeType() const override { return QStringLiteral("audio/aacp"); }
    QString formatName() const override { return m_v2 ? QStringLiteral("HE-AAC v2") : QStringLiteral("HE-AAC"); }
    pid_t pid() const { return m_pid; }

private:
    bool pump(const uint8_t *data, size_t size, std::vector<uint8_t> &out, int timeoutMs);
    void readAvailable(std::vector<uint8_t> &out);
    bool alive();

    bool m_v2;
    pid_t m_pid = -1;
    int m_in = -1;  // stdin do fdkaac
    int m_out = -1; // stdout do fdkaac
};

} // namespace brs
