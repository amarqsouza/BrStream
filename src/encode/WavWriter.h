// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — gravador WAV (testes, referências e gravação em arquivo).
#pragma once

#include <QString>

#include <cstdint>
#include <cstdio>
#include <vector>

namespace brs {

class WavWriter {
public:
    enum class Format { Float32, Int16 };

    WavWriter() = default;
    ~WavWriter();
    WavWriter(const WavWriter &) = delete;
    WavWriter &operator=(const WavWriter &) = delete;

    bool open(const QString &path, int sampleRate, int channels = 2, Format fmt = Format::Float32);
    bool write(const float *interleaved, int frames);
    bool close();
    bool isOpen() const { return m_file != nullptr; }
    uint64_t framesWritten() const { return m_frames; }

    // Lê um WAV (float32 ou int16) inteiro, intercalado. Para os testes.
    static bool read(const QString &path, std::vector<float> &out, int &sampleRate, int &channels);

private:
    bool writeHeader();
    std::FILE *m_file = nullptr;
    int m_rate = 48000;
    int m_channels = 2;
    Format m_fmt = Format::Float32;
    uint64_t m_frames = 0;
    std::vector<int16_t> m_tmp;
};

} // namespace brs
