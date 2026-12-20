// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — tudo o que depende das bibliotecas de mídia (FFmpeg, JACK, LAME,
// libshout, TagLib) passa por esta interface. A interface gráfica e a Station
// não conhecem as bibliotecas: os testes usam um provedor com WAV e o backend nulo.
#pragma once

#include <QString>
#include <QStringList>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace brs {

class AudioDecoder;
class AudioBackend;
class Encoder;
class StreamSink;
struct ServerConfig;

// Resultado da análise de uma faixa (tags + Gap Killer + loudness).
struct TrackInfo {
    bool ok = false;
    QString error;
    QString title;
    QString artist;
    QString album;
    QString genre;
    int year = 0;
    int64_t durationMs = -1;
    int64_t cueInMs = 0;
    int64_t cueOutMs = -1;
    float peakDb = -150.0f;
    float loudnessLufs = 0.0f; // 0 = não medido
    float tailRms3s = 0.0f;
    std::vector<uint8_t> waveform; // picos reduzidos (0..255), 100 por segundo
};

class MediaProvider {
public:
    virtual ~MediaProvider() = default;
    virtual std::unique_ptr<AudioDecoder> decoder(const QString &path) = 0;
    // name: "jack" ou "null"
    virtual std::unique_ptr<AudioBackend> backend(const QString &name) = 0;
    virtual TrackInfo analyze(const QString &path, const std::atomic<bool> *cancel = nullptr) = 0;
    // format: "mp3", "aac" (AAC-LC), "heaac" (HE-AAC v1), "heaacv2"
    virtual std::unique_ptr<Encoder> encoder(const QString &format) = 0;
    virtual std::unique_ptr<StreamSink> sink(const ServerConfig &cfg, const QString &format, int sampleRate, int channels) = 0;
    // Formatos disponíveis nesta instalação (o HE-AAC só com o fdkaac no PATH).
    virtual QStringList encoderFormats() const = 0;
    // Só as tags (rápido), para mostrar o item na fila antes da análise.
    virtual TrackInfo quickTags(const QString &path) = 0;
};

// Provedor sem bibliotecas externas: lê WAV, analisa com o detector de silêncio,
// codifica PCM e usa o backend nulo. Para testes e diagnóstico.
class BasicMediaProvider : public MediaProvider {
public:
    std::unique_ptr<AudioDecoder> decoder(const QString &path) override;
    std::unique_ptr<AudioBackend> backend(const QString &name) override;
    TrackInfo analyze(const QString &path, const std::atomic<bool> *cancel = nullptr) override;
    std::unique_ptr<Encoder> encoder(const QString &format) override;
    std::unique_ptr<StreamSink> sink(const ServerConfig &cfg, const QString &format, int sampleRate, int channels) override;
    QStringList encoderFormats() const override { return {QStringLiteral("mp3")}; }
    TrackInfo quickTags(const QString &path) override;

    // Analisa com qualquer decodificador (usado também pelo provedor FFmpeg).
    static TrackInfo analyzeWith(AudioDecoder &dec, float thresholdDb, const std::atomic<bool> *cancel);
    // Modo do backend nulo (testes podem querer Manual/Offline).
    int nullMode = 0; // 0 = Realtime, 1 = Offline, 2 = Manual
    int nullPeriod = 1024;
};

} // namespace brs
