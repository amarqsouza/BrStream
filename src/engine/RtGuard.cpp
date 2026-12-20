// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/RtGuard.h"

#include <cstdio>
#include <cstdlib>
#include <new>

namespace brs::rt {

namespace {
thread_local int t_realtimeDepth = 0;
std::atomic<uint64_t> g_rtAllocations{0};
std::atomic<bool> g_abortOnViolation{true};
} // namespace

void enterRealtime() noexcept { ++t_realtimeDepth; }
void leaveRealtime() noexcept { --t_realtimeDepth; }
bool inRealtime() noexcept { return t_realtimeDepth > 0; }
uint64_t realtimeAllocationCount() noexcept { return g_rtAllocations.load(); }
void setAbortOnRealtimeAllocation(bool v) noexcept { g_abortOnViolation.store(v); }

#ifdef BRSTREAM_RT_ALLOC_CHECK
static void onRealtimeAllocation() noexcept
{
    g_rtAllocations.fetch_add(1, std::memory_order_relaxed);
    if (g_abortOnViolation.load(std::memory_order_relaxed)) {
        static const char msg[] = "BrStream: alocação de memória na thread de áudio!\n";
        std::fwrite(msg, 1, sizeof(msg) - 1, stderr);
        std::abort();
    }
}
#endif

} // namespace brs::rt

#ifdef BRSTREAM_RT_ALLOC_CHECK
// Substitui o operator new/delete global para pegar alocações no callback.
void *operator new(std::size_t size)
{
    if (brs::rt::t_realtimeDepth > 0)
        brs::rt::onRealtimeAllocation();
    if (size == 0)
        size = 1;
    if (void *p = std::malloc(size))
        return p;
    throw std::bad_alloc();
}

void *operator new[](std::size_t size) { return operator new(size); }

void *operator new(std::size_t size, const std::nothrow_t &) noexcept
{
    if (brs::rt::t_realtimeDepth > 0)
        brs::rt::onRealtimeAllocation();
    return std::malloc(size ? size : 1);
}

void *operator new[](std::size_t size, const std::nothrow_t &t) noexcept { return operator new(size, t); }

void operator delete(void *p) noexcept
{
    if (p && brs::rt::t_realtimeDepth > 0)
        brs::rt::onRealtimeAllocation();
    std::free(p);
}

void operator delete[](void *p) noexcept { operator delete(p); }
void operator delete(void *p, std::size_t) noexcept { operator delete(p); }
void operator delete[](void *p, std::size_t) noexcept { operator delete(p); }
#endif
