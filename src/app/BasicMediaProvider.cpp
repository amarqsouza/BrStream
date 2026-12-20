// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/MediaProvider.h"

#include <QFileInfo>

#include <algorithm>
#include <cmath>

#include "decode/WavDecoder.h"
#include "dsp/Curves.h"
#include "dsp/LoudnessAnalyzer.h"
#include "dsp/SilenceDetector.h"
#include "encode/Encoder.h"
#include "engine/AudioBackend.h"
#include "stream/ServerConfig.h"
#include "stream/StreamSink.h"

namespace brs {

std::unique_ptr<AudioDecoder> BasicMediaProvider::decoder(const QString &path)
{
    if (QFileInfo(path).suffix().compare(QLatin1String("wav"), Qt::CaseInsensitive) == 0)
        return std::make_unique<WavDecoder>(path);
    return nullptr;
}

std::unique_ptr<AudioBackend> BasicMediaProvider::backend(const QString &)
{
    const auto mode = nullMode == 1 ? NullBackend::Mode::Offline
                                    : (nullMode == 2 ? NullBackend::Mode::Manual : NullBackend::Mode::Realtime);
    return std::make_unique<NullBackend>(mode, 48000, nullPeriod);
}

TrackInfo BasicMediaProvider::analyzeWith(AudioDecoder &dec, float thresholdDb, const std::atomic<bool> *cancel)
{
    constexpr int kRate = 22050;
    TrackInfo r;
    if (!dec.open(kRate)) {
        r.error = dec.errorString();
        return r;
    }
    SilenceDetector det(kRate, thresholdDb);
    LoudnessAnalyzer loud(kRate);
    std::vector<float> buf(8192 * 2);
    const int wfBlock = kRate / 100; // forma de onda: 100 picos por segundo
    int inBlock = 0;
    float blockPeak = 0.0f;
    for (;;) {
        if (cancel && cancel->load())
            return r;
        const int n = dec.decode(buf.data(), 8192);
        if (n < 0) {
            if (det.totalFrames() == 0) {
                r.error = dec.errorString();
                return r;
            }
            break;
        }
        if (n == 0)
            break;
        det.process(buf.data(), n);
        loud.process(buf.data(), n);
        for (int i = 0; i < n; ++i) {
            blockPeak = std::max({blockPeak, std::fabs(buf[size_t(i) * 2]), std::fabs(buf[size_t(i) * 2 + 1])});
            if (++inBlock == wfBlock) {
                r.waveform.push_back(uint8_t(std::min(255.0f, blockPeak * 255.0f)));
                inBlock = 0;
                blockPeak = 0.0f;
            }
        }
    }
    det.finish();
    if (det.totalFrames() == 0) {
        r.error = QStringLiteral("empty");
        return r;
    }
    r.ok = true;
    r.durationMs = det.totalFrames() * 1000 / kRate;
    if (det.firstSoundFrame() >= 0) {
        r.cueInMs = det.firstSoundFrame() * 1000 / kRate;
        r.cueOutMs = (det.soundEndFrame() * 1000 + kRate - 1) / kRate;
    } else {
        r.cueOutMs = r.durationMs;
    }
    r.peakDb = gainToDb(det.peak());
    r.tailRms3s = det.tailRms(3.0);
    const double lufs = loud.integratedLufs();
    r.loudnessLufs = lufs > -70.0 ? float(lufs) : 0.0f;
    return r;
}

TrackInfo BasicMediaProvider::analyze(const QString &path, const std::atomic<bool> *cancel)
{
    auto dec = decoder(path);
    if (!dec) {
        TrackInfo r;
        r.error = QStringLiteral("unsupported");
        return r;
    }
    TrackInfo r = analyzeWith(*dec, -45.0f, cancel);
    if (r.ok)
        r.title = QFileInfo(path).completeBaseName();
    return r;
}

TrackInfo BasicMediaProvider::quickTags(const QString &path)
{
    TrackInfo r;
    r.ok = true;
    r.title = QFileInfo(path).completeBaseName();
    WavDecoder d(path);
    if (d.open(48000))
        r.durationMs = d.durationMs();
    return r;
}

std::unique_ptr<Encoder> BasicMediaProvider::encoder(const QString &) { return std::make_unique<PcmEncoder>(); }

namespace {
// Destino que só descarta (o provedor básico não tem servidor).
class NullSink final : public StreamSink {
public:
    explicit NullSink(QString d) : m_desc(std::move(d)) {}
    bool connect() override { return m_connected = true; }
    void disconnect() override { m_connected = false; }
    bool isConnected() const override { return m_connected; }
    bool send(const uint8_t *, size_t) override { return m_connected; }
    bool setMetadata(const QString &) override { return true; }
    QString describe() const override { return m_desc; }

private:
    QString m_desc;
    bool m_connected = false;
};
} // namespace

std::unique_ptr<StreamSink> BasicMediaProvider::sink(const ServerConfig &cfg, const QString &, int, int)
{
    return std::make_unique<NullSink>(cfg.toDisplayUrl());
}

} // namespace brs
