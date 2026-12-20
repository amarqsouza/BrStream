// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "automation/Schedule.h"

#include <algorithm>

namespace brs {

int64_t transitionOffsetMs(const QueueEntry &cur, const QueueEntry *next, int64_t crossfadeMs)
{
    const int64_t len = cur.playMs();
    if (len < 0)
        return -1;
    if (!next || cur.noFade || next->noFade || crossfadeMs <= 0)
        return len;
    if (cur.fadeOutMs >= 0)
        return std::clamp<int64_t>(cur.fadeOutMs - cur.cueInMs, 0, len);
    return len - std::min(crossfadeMs, len / 2);
}

std::vector<ScheduleRow> predictSchedule(const std::vector<QueueEntry> &q, int64_t firstStartMs, int64_t xf)
{
    std::vector<ScheduleRow> rows(q.size());
    int64_t t = firstStartMs;
    std::vector<size_t> pendingSeparators;
    for (size_t i = 0; i < q.size(); ++i) {
        if (q[i].isSeparator()) {
            pendingSeparators.push_back(i);
            continue;
        }
        for (size_t s : pendingSeparators)
            rows[s].startMs = rows[s].endMs = t;
        pendingSeparators.clear();
        rows[i].startMs = t;
        const int64_t len = q[i].playMs();
        rows[i].endMs = (t >= 0 && len >= 0) ? t + len : -1;
        const QueueEntry *next = nullptr;
        for (size_t j = i + 1; j < q.size(); ++j)
            if (!q[j].isSeparator()) {
                next = &q[j];
                break;
            }
        const int64_t off = transitionOffsetMs(q[i], next, xf);
        t = (t >= 0 && off >= 0) ? t + off : -1;
    }
    for (size_t s : pendingSeparators)
        rows[s].startMs = rows[s].endMs = t;
    return rows;
}

int64_t predictedEnd(const std::vector<QueueEntry> &q, int64_t firstStartMs, int64_t xf)
{
    const auto rows = predictSchedule(q, firstStartMs, xf);
    int64_t end = firstStartMs;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (q[i].isSeparator())
            continue;
        if (rows[i].endMs < 0)
            return -1;
        end = std::max(end, rows[i].endMs);
    }
    return end;
}

} // namespace brs
