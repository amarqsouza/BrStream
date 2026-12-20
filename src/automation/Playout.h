// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — liga o motor aos dois players: distribui os eventos e mantém os
// decks alimentados. Chamado periodicamente pela thread de controle.
#pragma once

#include <array>
#include <functional>
#include <memory>

#include "automation/QueueManager.h"

namespace brs {

class AudioEngine;

class Playout {
public:
    Playout(AudioEngine &engine, QueueManager::FileDecoderFactory factory);

    QueueManager &player(int p) { return *m_players[size_t(p)]; }
    AudioEngine &engine() { return m_engine; }

    // Lê os eventos do motor, repassa aos players e faz a pré-carga.
    // Devolve quantos eventos tratou.
    int poll();

    // Todo evento passa por aqui antes de ir aos players (log, testes).
    std::function<void(const EngineEvent &)> onEvent;

private:
    AudioEngine &m_engine;
    std::array<std::unique_ptr<QueueManager>, kNumPlayers> m_players;
};

} // namespace brs
