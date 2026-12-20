// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — hora prevista de início de cada item da fila (seção 7.1),
// com as mesmas regras de transição do motor.
#pragma once

#include <cstdint>
#include <vector>

#include "automation/QueueManager.h"

namespace brs {

// Depois de quantos ms do cue_in a faixa `cur` dá lugar à seguinte.
// -1 se a duração é desconhecida.
int64_t transitionOffsetMs(const QueueEntry &cur, const QueueEntry *next, int64_t crossfadeMs);

struct ScheduleRow {
    int64_t startMs = -1; // relógio absoluto (ms desde a época), -1 = desconhecido
    int64_t endMs = -1;
};

// firstStartMs: quando o primeiro item começa. Separadores recebem a hora da
// faixa seguinte e não andam o relógio.
std::vector<ScheduleRow> predictSchedule(const std::vector<QueueEntry> &queue, int64_t firstStartMs,
                                         int64_t crossfadeMs);

// Fim previsto da fila inteira (-1 se desconhecido).
int64_t predictedEnd(const std::vector<QueueEntry> &queue, int64_t firstStartMs, int64_t crossfadeMs);

} // namespace brs
