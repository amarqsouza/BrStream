// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "encode/LameEncoder.h"

#include <lame/lame.h>

#include <vector>

namespace brs {

LameEncoder::~LameEncoder() { close(); }

bool LameEncoder::open(int sampleRate, int channels, int bitrateKbps)
{
    close();
    m_channels = channels;
    m_lame = lame_init();
    if (!m_lame) {
        m_error = QStringLiteral("lame_init falhou");
        return false;
    }
    lame_set_in_samplerate(m_lame, sampleRate);
    lame_set_out_samplerate(m_lame, sampleRate);
    lame_set_num_channels(m_lame, channels);
    lame_set_mode(m_lame, channels == 1 ? MONO : JOINT_STEREO);
    lame_set_VBR(m_lame, vbr_off); // CBR (seção 12.1)
    lame_set_brate(m_lame, bitrateKbps);
    lame_set_quality(m_lame, 3);
    lame_set_bWriteVbrTag(m_lame, 0); // fluxo contínuo: sem cabeçalho Xing
    if (lame_init_params(m_lame) < 0) {
        m_error = QStringLiteral("parâmetros MP3 inválidos (%1 Hz, %2 kbps)").arg(sampleRate).arg(bitrateKbps);
        close();
        return false;
    }
    return true;
}

bool LameEncoder::encode(const float *in, int frames, std::vector<uint8_t> &out)
{
    if (!m_lame)
        return false;
    const size_t base = out.size();
    const size_t room = size_t(1.25 * frames) + 7200;
    out.resize(base + room);
    int n;
    if (m_channels == 2) {
        n = lame_encode_buffer_interleaved_ieee_float(m_lame, in, frames, out.data() + base, int(room));
    } else {
        n = lame_encode_buffer_ieee_float(m_lame, in, in, frames, out.data() + base, int(room));
    }
    if (n < 0) {
        out.resize(base);
        m_error = QStringLiteral("erro do LAME (%1)").arg(n);
        return false;
    }
    out.resize(base + size_t(n));
    return true;
}

void LameEncoder::flush(std::vector<uint8_t> &out)
{
    if (!m_lame)
        return;
    const size_t base = out.size();
    out.resize(base + 7200);
    const int n = lame_encode_flush(m_lame, out.data() + base, 7200);
    out.resize(base + size_t(n > 0 ? n : 0));
}

void LameEncoder::close()
{
    if (m_lame) {
        lame_close(m_lame);
        m_lame = nullptr;
    }
}

} // namespace brs
