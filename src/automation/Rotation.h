// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — Auto DJ: seleção por categoria, regras de separação, clockwheels
// e categoria de emergência (seções 7.2 a 7.4).
#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <vector>

#include "automation/QueueManager.h"
#include "library/Library.h"

namespace brs {

enum class SelectionMethod : uint8_t {
    Random = 0,
    LeastRecentlyPlayed = 1,
    Weighted = 2,
    InOrder = 3,
    CategoryQueue = 4, // embaralha a categoria inteira e só repete depois de tocar todas
};

QString selectionMethodName(SelectionMethod m);
SelectionMethod selectionMethodFromName(const QString &s);

struct SeparationRules {
    bool enforce = true;
    int titleMinutes = 180;
    int artistMinutes = 60;
    int albumMinutes = 30;
};

struct ClockSlot {
    enum class Type : uint8_t { Category, Playlist };
    Type type = Type::Category;
    int64_t categoryId = -1;
    SelectionMethod method = SelectionMethod::LeastRecentlyPlayed;
    std::optional<SeparationRules> rules; // vazio = regras globais
    QString playlistPath;                 // tipo playlist
    int playlistCount = 0;                // 0 = inteira
};

struct Clockwheel {
    int64_t id = -1;
    QString name;
    std::vector<ClockSlot> slots;
};

// Uma execução passada ou prevista, para as regras de separação.
struct PlayMark {
    int64_t trackId = -1;
    QString title;
    QString artist;
    QString album;
    int64_t atMs = 0;
};

class RotationEngine {
public:
    explicit RotationEngine(Library &lib, uint32_t seed = std::random_device{}());

    void setGlobalRules(const SeparationRules &r) { m_rules = r; }
    const SeparationRules &globalRules() const { return m_rules; }

    struct Pick {
        std::optional<TrackRecord> track;
        int relaxed = 0; // 0 = todas as regras; 1 = sem álbum; 2 = sem artista; 3 = sem título
        QString log;
    };
    // Escolhe uma faixa da categoria para tocar em `atMs`, respeitando as
    // regras contra o histórico e o que já está planejado.
    Pick pick(int64_t categoryId, SelectionMethod method, const SeparationRules &rules, int64_t atMs,
              const std::vector<PlayMark> &planned);

    // Viola alguma regra contra as marcas? (usado também pelos testes de aceite)
    static bool violates(const PlayMark &candidate, const std::vector<PlayMark> &marks, const SeparationRules &r,
                         int level = 0);

private:
    std::vector<PlayMark> historyMarks(int64_t atMs, const SeparationRules &r) const;
    Library &m_lib;
    SeparationRules m_rules;
    std::mt19937 m_rng;
};

// Clockwheels no banco e a grade semanal (clock_schedule).
class ClockwheelStore {
public:
    explicit ClockwheelStore(Library &lib) : m_lib(lib) {}
    std::vector<Clockwheel> all() const;
    std::optional<Clockwheel> byId(int64_t id) const;
    int64_t save(Clockwheel &c); // cria ou substitui
    bool remove(int64_t id);
    // Grade: clockwheel de cada dia (1 = segunda … 7 = domingo) e hora.
    bool setSchedule(int weekday, int hour, int64_t clockwheelId);
    std::optional<int64_t> scheduled(int weekday, int hour) const;
    // O clockwheel que vale nesse instante (grade, senão o padrão).
    std::optional<Clockwheel> forTime(const QDateTime &t) const;

private:
    Library &m_lib;
};

// Mantém a fila do player automático com pelo menos N itens.
class AutoDj {
public:
    AutoDj(Library &lib, RotationEngine &rotation, ClockwheelStore &clocks);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on) { m_enabled = on; }
    void setMinQueue(int n) { m_minQueue = n; }
    void setEmergencyCategory(int64_t id) { m_emergency = id; }
    int64_t emergencyCategory() const { return m_emergency; }
    // Clockwheel usado se a grade não tiver nada para a hora.
    void setDefaultClockwheel(const Clockwheel &c) { m_default = c; }

    // Completa a fila. `firstStartMs` = quando o próximo item vai começar
    // (fim previsto da fila atual); `planned` = o que já está na fila/no ar.
    // Devolve quantos itens entraram.
    int fill(QueueManager &queue, int64_t firstStartMs, std::vector<PlayMark> planned, int64_t crossfadeMs);

    // Sem nada para tocar (rotação falhou): uma faixa da categoria de emergência, sem regras.
    std::optional<QueueEntry> emergencyEntry();
    // Uma faixa da categoria (tocada há mais tempo, regras globais) — evento "inserir categoria".
    std::optional<QueueEntry> categoryEntry(int64_t categoryId, int64_t atMs, const std::vector<PlayMark> &planned,
                                            SelectionMethod method = SelectionMethod::LeastRecentlyPlayed, bool enforce = true);

    // "Trocar o clockwheel" (evento ou manual): vale no lugar da grade até `untilMs`
    // (0 = até ser trocado ou desfeito).
    void setOverride(std::optional<Clockwheel> c, int64_t untilMs = 0)
    {
        m_override = std::move(c);
        m_overrideUntil = untilMs;
    }
    const std::optional<Clockwheel> &overrideClock() const { return m_override; }
    int64_t overrideUntil() const { return m_overrideUntil; }
    // O clockwheel que vale em `atMs` (forçado, grade ou padrão).
    std::optional<Clockwheel> clockFor(int64_t atMs) const;

    // "Simular hora": a fila que o clockwheel geraria a partir de `startMs` até
    // `untilMs`, sem tocar nem mexer no estado deste Auto DJ.
    struct SimRow {
        int64_t startMs = 0;
        QueueEntry entry;
        QString slot; // categoria ou playlist de origem
    };
    std::vector<SimRow> simulate(const Clockwheel &c, int64_t startMs, int64_t untilMs, int64_t crossfadeMs,
                                 std::vector<PlayMark> planned = {});

    QStringList takeLog();
    // Itens de playlist pendentes de um slot do tipo playlist.
    std::function<std::vector<QueueEntry>(const QString &path)> loadPlaylist;

private:
    std::optional<QueueEntry> nextFromClock(int64_t atMs, std::vector<PlayMark> &planned);

    Library &m_lib;
    RotationEngine &m_rotation;
    ClockwheelStore &m_clocks;
    bool m_enabled = false;
    int m_minQueue = 3;
    int64_t m_emergency = -1;
    std::optional<Clockwheel> m_default;
    int64_t m_cursorClock = -2;
    int m_cursorHour = -1;
    size_t m_cursor = 0;
    std::vector<QueueEntry> m_playlistBuffer;
    QStringList m_log;
    std::optional<Clockwheel> m_override;
    int64_t m_overrideUntil = 0;
    QString m_lastSlot;
};

} // namespace brs
