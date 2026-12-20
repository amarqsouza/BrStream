// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — decodificador WAV sem dependências (PCM 16/24/32 bits e float),
// com reamostragem linear. Usado nos testes e no provedor básico.
#pragma once

#include <QFile>
#include <QString>

#include <vector>

#include "decode/AudioDecoder.h"

namespace brs {

class WavDecoder final : public AudioDecoder {
public:
    explicit WavDecoder(QString path);
    bool open(int sampleRate) override;
    bool seekMs(int64_t ms) override;
    int decode(float *out, int maxFrames) override;
    int64_t durationMs() const override;
    QString errorString() const override { return m_error; }

    int fileRate() const { return m_rate; }

private:
    bool readSourceFrames(int64_t first, int count, std::vector<float> &dst);

    QString m_path;
    QString m_error;
    QFile m_file;
    int m_outRate = 48000;
    int m_rate = 0;
    int m_channels = 0;
    int m_bits = 0;
    bool m_float = false;
    qint64 m_dataOffset = 0;
    int64_t m_frames = 0;
    double m_srcPos = 0.0; // posição na taxa do arquivo
    std::vector<float> m_tmp;
};

} // namespace brs
