// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — quadro de vinhetas (seção 9.1): páginas de botões, vinhetas
// pré-carregadas na RAM (até 30 s), disparo sobre a música e o arquivo .brfx.
#pragma once

#include <QHash>
#include <QString>
#include <QThreadPool>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "engine/EngineTypes.h"

namespace brs {

class AudioEngine;
class Library;
class MediaProvider;
class TrackStream;

struct SfxButton {
    QString label;   // até 12 caracteres
    QString icon;    // nome na galeria ou caminho de imagem
    QString color;   // vazio = padrão
    QString path;    // vazio = botão vazio
    QString hotkey;
    bool duckMusic = false;
    bool stopOthers = false;
    bool loop = false;
    bool isEmpty() const { return path.isEmpty(); }
};

struct SfxPage {
    QString name;
    int rows = 3;
    int cols = 4;
    std::vector<SfxButton> buttons; // rows × cols
    void resize(int r, int c);
};

class SfxBoard {
public:
    static constexpr int kMaxRamSeconds = 30;
    static constexpr int kLabelMax = 12;

    SfxBoard(AudioEngine &engine, MediaProvider &media);
    ~SfxBoard();

    // ---- Configuração ----
    const std::vector<SfxPage> &pages() const { return m_pages; }
    void setPages(std::vector<SfxPage> pages); // "Salvar" do modo de edição
    bool load(Library &lib);
    bool save(Library &lib) const;
    // Exporta/importa .brfx (JSON, caminhos relativos ao arquivo).
    bool exportBrfx(const QString &file, QString *error = nullptr) const;
    bool importBrfx(const QString &file, QString *error = nullptr);
    static std::vector<SfxPage> defaultPages();

    // ---- Operação ----
    // Clicar: toca; clicar de novo na que está tocando: para com fade de 100 ms.
    void toggle(int page, int slot);
    void stopAll();
    bool isPlaying(int page, int slot) const;
    // Progresso (0..1) e tempo restante (ms) da vinheta no botão; -1 se não toca.
    double progress(int page, int slot, const EngineSnapshot &s, int64_t *remainingMs = nullptr) const;
    // Arquivo longo demais para a RAM (aviso no modo de edição).
    bool isLongFile(const QString &path) const;
    // Pré-carrega em segundo plano todos os arquivos do quadro.
    void preloadAll();
    bool waitPreloaded(int timeoutMs);

    void handleEvent(const EngineEvent &ev);

private:
    struct Buffer {
        std::vector<float> data;
        int64_t frames = 0;
        bool tooLong = false;
        bool failed = false;
    };
    struct Playing {
        int page;
        int slot;
        std::shared_ptr<Buffer> buffer;
        std::unique_ptr<TrackStream> stream;
        bool userStop = false;
        bool loop = false;
    };
    std::shared_ptr<Buffer> bufferFor(const QString &path);
    std::shared_ptr<Buffer> decode(const QString &path) const;
    uint64_t fire(int page, int slot);

    AudioEngine &m_engine;
    MediaProvider &m_media;
    std::vector<SfxPage> m_pages;
    mutable std::mutex m_cacheMutex;
    QHash<QString, std::shared_ptr<Buffer>> m_cache;
    std::map<uint64_t, Playing> m_playing;
    QThreadPool m_pool;
};

} // namespace brs
