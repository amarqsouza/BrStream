// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — marcação da thread de áudio de tempo real.
//
// Em builds com BRSTREAM_RT_ALLOC_CHECK, o operator new/delete global verifica
// se está sendo chamado de dentro do callback de áudio e aborta (seção 17).
#pragma once

#include <atomic>
#include <cstdint>

namespace brs::rt {

// Marca/desmarca a thread atual como "callback de áudio".
void enterRealtime() noexcept;
void leaveRealtime() noexcept;
bool inRealtime() noexcept;

// Quantas alocações foram feitas na thread de áudio (só com a verificação ligada
// e o modo "contar" em vez de "abortar"; usado nos testes).
uint64_t realtimeAllocationCount() noexcept;
void setAbortOnRealtimeAllocation(bool abortOnViolation) noexcept;

// Escopo RAII para marcar um trecho como tempo real.
class RealtimeScope {
public:
    RealtimeScope() noexcept { enterRealtime(); }
    ~RealtimeScope() { leaveRealtime(); }
    RealtimeScope(const RealtimeScope &) = delete;
    RealtimeScope &operator=(const RealtimeScope &) = delete;
};

} // namespace brs::rt
