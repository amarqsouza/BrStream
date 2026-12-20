// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automation/Playout.h"

#include "engine/AudioEngine.h"

namespace brs {

Playout::Playout(AudioEngine &engine, QueueManager::FileDecoderFactory factory) : m_engine(engine)
{
    for (int p = 0; p < kNumPlayers; ++p)
        m_players[size_t(p)] = std::make_unique<QueueManager>(engine, p, factory);
}

int Playout::poll()
{
    int count = 0;
    EngineEvent ev;
    while (m_engine.pollEvent(ev)) {
        ++count;
        if (onEvent)
            onEvent(ev);
        if (ev.player < kNumPlayers)
            m_players[ev.player]->handleEvent(ev);
    }
    for (auto &p : m_players)
        p->tick();
    return count;
}

} // namespace brs
