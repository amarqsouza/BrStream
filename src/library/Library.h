// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — biblioteca: faixas, categorias, histórico, filas salvas, estado
// dos players, configurações e quadro de vinhetas (seção 6).
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <QVariant>

#include <cstdint>
#include <optional>
#include <vector>

#include "automation/QueueManager.h"
#include "library/Database.h"
#include "stream/ServerConfig.h"

namespace brs {

struct TrackInfo;

struct TrackRecord {
    int64_t id = -1;
    QString path;
    QString title;
    QString artist;
    QString album;
    int year = 0;
    QString genre;
    int64_t durationMs = -1;
    int64_t cueInMs = 0;
    int64_t introMs = 0;
    int64_t fadeOutMs = -1;
    int64_t cueOutMs = -1;
    double loudnessLufs = 0.0;
    double peakDbfs = -150.0;
    bool noFade = false;
    double weight = 1.0;
    int64_t addedAt = 0;      // ms desde a época
    int64_t lastPlayedAt = 0; // 0 = nunca
    int playCount = 0;
    int64_t fileMtime = 0;
    int64_t fileSize = 0;
    bool missing = false;
    bool analyzed = false;
    bool userCues = false;    // pontos editados à mão: a análise não sobrescreve
};

struct CategoryRecord {
    int64_t id = -1;
    QString name;
    int64_t parentId = -1;
    QString color;
    bool noFade = false;
    QString kind = QStringLiteral("music"); // music | jingle | ad | voice | sfx | other
};

struct HistoryRecord {
    int64_t id = -1;
    int64_t trackId = -1;
    QString path;
    QString title;
    QString artist;
    QString album;
    int64_t startedAt = 0;
    int64_t endedAt = 0;
    QString source; // auto | manual | script | drop
    int player = 1; // 1 | 2
    int listeners = -1;
};

struct PlayerStateRecord {
    int player = 0;
    QString output = QStringLiteral("main_stream"); // main | main_stream | stream | monitor:<id> | none
    int loopMode = 0;
    int onQueueEnd = 0;
    bool stopOtherOnStart = false;
    int stopOtherFadeMs = 3000;
    std::optional<double> duckDb; // vazio = não abaixar
    QString endPlaylist;
    double fader = 1.0;
    QString currentJson; // faixa que estava no ar (recuperação)
    int64_t currentPosMs = 0;
};

struct SfxButtonRecord {
    int64_t id = -1;
    int64_t page = -1;
    int slot = 0;
    QString label;
    QString icon;
    QString color;
    QString path;
    QString hotkey;
    bool duckMusic = false;
    bool stopOthers = false;
    bool loop = false;
};

struct SfxPageRecord {
    int64_t id = -1;
    int position = 0;
    QString name;
    int rows = 3;
    int cols = 4;
};

// Um encoder configurado (seção 12): formato, taxa e destino.
struct EncoderConfig {
    int64_t id = -1;
    QString name;
    bool enabled = true;
    QString format = QStringLiteral("mp3"); // mp3 | aac | heaac | heaacv2
    int bitrateKbps = 128;
    int sampleRate = 48000;
    int channels = 2;
    ServerConfig target;
};

class Library {
public:
    explicit Library(Database &db) : m_db(db) {}

    Database &database() { return m_db; }

    // ---- Faixas ----
    int64_t addOrUpdateTrack(TrackRecord &t); // pelo caminho (chave natural)
    std::optional<TrackRecord> trackById(int64_t id) const;
    std::optional<TrackRecord> trackByPath(const QString &path) const;
    std::vector<TrackRecord> search(const QString &text, int64_t categoryId = -1, int limit = 1000) const;
    std::vector<TrackRecord> tracksInCategory(int64_t categoryId, bool includeMissing = false) const;
    int trackCount() const;
    // Resultado da análise: só preenche os pontos se não foram editados à mão.
    bool applyAnalysis(int64_t trackId, const TrackInfo &info);
    // Edição manual dos pontos (editor de faixa).
    bool setCuePoints(int64_t trackId, int64_t cueIn, int64_t intro, int64_t fadeOut, int64_t cueOut);
    bool setMissing(int64_t trackId, bool missing);
    bool setPath(int64_t trackId, const QString &path);
    bool setTrackFields(const TrackRecord &t); // título, artista, álbum, peso, no_fade...
    bool removeTrack(int64_t trackId);
    bool markPlayed(int64_t trackId, int64_t whenMs);
    std::vector<TrackRecord> tracksNotAnalyzed(int limit = 100) const;

    // ---- Categorias ----
    int64_t addCategory(CategoryRecord &c);
    bool updateCategory(const CategoryRecord &c);
    bool removeCategory(int64_t id);
    std::vector<CategoryRecord> categories() const;
    std::optional<CategoryRecord> categoryByName(const QString &name) const;
    std::optional<CategoryRecord> categoryById(int64_t id) const;
    bool addToCategory(int64_t trackId, int64_t categoryId);
    bool removeFromCategory(int64_t trackId, int64_t categoryId);
    std::vector<int64_t> categoriesOf(int64_t trackId) const;
    // A faixa é de alguma categoria "sem fade" (ou marcada assim).
    bool isNoFade(int64_t trackId) const;
    // Tipo da primeira categoria da faixa (metadados de jingles/comerciais, seção 12.3).
    QString kindOf(int64_t trackId) const;

    // ---- Histórico ----
    int64_t addHistory(HistoryRecord &h);
    bool endHistory(int64_t historyId, int64_t endedAt);
    bool setHistoryListeners(int64_t historyId, int listeners);
    std::vector<HistoryRecord> history(int64_t fromMs, int64_t toMs, int limit = 10000) const;
    // Últimas execuções (para as regras de separação).
    std::vector<HistoryRecord> recentHistory(int64_t sinceMs) const;
    bool exportHistoryCsv(const QString &file, int64_t fromMs, int64_t toMs, QString *error = nullptr) const;

    // ---- Filas e estado (recuperação após queda, seção 5.8) ----
    bool saveQueue(int player, const std::vector<QueueEntry> &entries);
    std::vector<QueueEntry> loadQueue(int player) const;
    bool savePlayerState(const PlayerStateRecord &s);
    std::optional<PlayerStateRecord> playerState(int player) const;

    // ---- Scripts PAL (seção 11) ----
    struct ScriptRecord {
        int64_t id = -1;
        QString name;
        QString path;
        bool autostart = false;
    };
    std::vector<ScriptRecord> scripts() const;
    int64_t saveScript(ScriptRecord &s);
    bool removeScript(int64_t id);

    // ---- Encoders ----
    std::vector<EncoderConfig> encoders() const;
    int64_t saveEncoder(EncoderConfig &e);
    bool removeEncoder(int64_t id);

    // ---- Configurações ----
    QVariant setting(const QString &key, const QVariant &def = {}) const;
    bool setSetting(const QString &key, const QVariant &value);

    // ---- Quadro de vinhetas ----
    std::vector<SfxPageRecord> sfxPages() const;
    std::vector<SfxButtonRecord> sfxButtons() const;
    // Substitui o quadro inteiro (Salvar do modo de edição).
    bool saveSfxBoard(std::vector<SfxPageRecord> &pages, std::vector<SfxButtonRecord> &buttons);

    QString lastError() const { return m_error; }

private:
    bool fail(const QString &e) const;
    Database &m_db;
    mutable QString m_error;
};

TrackRecord trackFromInfo(const QString &path, const TrackInfo &info);
// Converte uma faixa da biblioteca num item de fila.
QueueEntry entryFromTrack(const TrackRecord &t, bool noFade);

} // namespace brs
