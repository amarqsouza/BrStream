// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — Event Scheduler (seção 10). Gatilhos: horário fixo (diário, dias da
// semana, data única) e "a cada N minutos". Precisão de ±1 s. Eventos perdidos
// (programa fechado) não rodam ao abrir, exceto os marcados "executar se perdido".
#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <functional>
#include <vector>

namespace brs {

class Library;

struct ScheduledEvent {
    enum class Repeat { Daily, Weekdays, Once, EveryMinutes };
    // Seção 10. RunScript roda o arquivo .pal pelo ScriptHost, como os do painel Scripts.
    enum class Action {
        LoadPlaylist,
        StartAutoDj,
        StopAutoDj,
        InsertTrack,
        PlayNow,
        Custom,
        InsertCategory,
        SetClockwheel,
        StartEncoder,
        StopEncoder,
        StartRecording,
        StopRecording,
        RunScript,
    };

    int64_t id = -1;
    QString name;
    bool enabled = true;
    // Gatilho
    Repeat repeat = Repeat::Daily;
    QTime time;              // Daily/Weekdays/Once
    int weekdays = 0x7F;     // bits 0..6 = segunda..domingo (Weekdays)
    QDate date;              // Once
    int everyMinutes = 0;    // EveryMinutes
    bool runIfMissed = false;
    // Ação
    Action action = Action::LoadPlaylist;
    int player = 0;
    QString path;            // playlist ou faixa
    bool replace = false;
    bool playNow = false;
    bool interrupt = false;  // PlayNow: cortar em vez de crossfade
    int64_t refId = -1;      // categoria, clockwheel ou encoder (-1 = todos os encoders)
    int minutes = 60;        // SetClockwheel: por quanto tempo (0 = até trocar de novo)

    QJsonObject triggerJson() const;
    QJsonObject actionJson() const;
    static QList<Action> allActions();
    static ScheduledEvent fromJson(int64_t id, const QString &name, bool enabled, const QJsonObject &trigger,
                                   const QJsonObject &action);
    // Próximo disparo estritamente depois de `after` (inválido se nunca mais).
    QDateTime nextAfter(const QDateTime &after) const;
};

class EventScheduler : public QObject {
    Q_OBJECT
public:
    explicit EventScheduler(Library &lib, QObject *parent = nullptr);

    std::vector<ScheduledEvent> events() const;
    int64_t save(ScheduledEvent &e);
    bool remove(int64_t id);

    // Começa a vigiar o relógio. `lastRun` = quando o programa rodou pela última vez
    // (para os "executar se perdido").
    void start(const QDateTime &lastRun = {});
    void stop();
    // Verifica agora (o timer chama a cada 200 ms; os testes chamam direto).
    void check(const QDateTime &now);

    std::function<void(const ScheduledEvent &)> onFire;
    // Relógio (os testes podem simular).
    std::function<QDateTime()> clock = [] { return QDateTime::currentDateTime(); };

Q_SIGNALS:
    void fired(const QString &name);
    void eventsChanged();

private:
    Library &m_lib;
    QTimer m_timer;
    QDateTime m_lastCheck;
};

} // namespace brs
