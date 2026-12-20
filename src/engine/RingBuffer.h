// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — fila circular SPSC sem trava (um produtor, um consumidor).
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>

namespace brs {

// Fila circular de um produtor e um consumidor, cada um na sua thread.
// Não aloca depois de construída e não usa trava: pode ser usada no
// callback de áudio. Os índices crescem sem parar e são mascarados pela
// capacidade (potência de 2), o que permite usar a capacidade inteira.
template <typename T>
class RingBuffer {
    static_assert(std::is_trivially_copyable_v<T>, "RingBuffer exige tipo POD");

public:
    explicit RingBuffer(size_t minCapacity)
    {
        size_t cap = 1;
        while (cap < minCapacity)
            cap <<= 1;
        m_capacity = cap;
        m_mask = cap - 1;
        m_data = std::make_unique<T[]>(cap);
    }

    RingBuffer(const RingBuffer &) = delete;
    RingBuffer &operator=(const RingBuffer &) = delete;

    size_t capacity() const noexcept { return m_capacity; }

    // Quantos itens o consumidor pode ler agora.
    size_t readAvailable() const noexcept
    {
        const size_t w = m_write.load(std::memory_order_acquire);
        const size_t r = m_read.load(std::memory_order_relaxed);
        return w - r;
    }

    // Quantos itens o produtor pode escrever agora.
    size_t writeAvailable() const noexcept
    {
        const size_t w = m_write.load(std::memory_order_relaxed);
        const size_t r = m_read.load(std::memory_order_acquire);
        return m_capacity - (w - r);
    }

    // Produtor: escreve até n itens; devolve quantos escreveu.
    size_t write(const T *src, size_t n) noexcept
    {
        const size_t w = m_write.load(std::memory_order_relaxed);
        const size_t r = m_read.load(std::memory_order_acquire);
        const size_t room = m_capacity - (w - r);
        n = std::min(n, room);
        if (n == 0)
            return 0;
        const size_t start = w & m_mask;
        const size_t first = std::min(n, m_capacity - start);
        std::memcpy(m_data.get() + start, src, first * sizeof(T));
        if (n > first)
            std::memcpy(m_data.get(), src + first, (n - first) * sizeof(T));
        m_write.store(w + n, std::memory_order_release);
        return n;
    }

    // Produtor: escreve n zeros (silêncio); devolve quantos escreveu.
    size_t writeZeros(size_t n) noexcept
    {
        const size_t w = m_write.load(std::memory_order_relaxed);
        const size_t r = m_read.load(std::memory_order_acquire);
        n = std::min(n, m_capacity - (w - r));
        if (n == 0)
            return 0;
        const size_t start = w & m_mask;
        const size_t first = std::min(n, m_capacity - start);
        std::memset(static_cast<void *>(m_data.get() + start), 0, first * sizeof(T));
        if (n > first)
            std::memset(static_cast<void *>(m_data.get()), 0, (n - first) * sizeof(T));
        m_write.store(w + n, std::memory_order_release);
        return n;
    }

    // Consumidor: lê até n itens; devolve quantos leu.
    size_t read(T *dst, size_t n) noexcept
    {
        const size_t r = m_read.load(std::memory_order_relaxed);
        const size_t w = m_write.load(std::memory_order_acquire);
        n = std::min(n, w - r);
        if (n == 0)
            return 0;
        const size_t start = r & m_mask;
        const size_t first = std::min(n, m_capacity - start);
        std::memcpy(dst, m_data.get() + start, first * sizeof(T));
        if (n > first)
            std::memcpy(dst + first, m_data.get(), (n - first) * sizeof(T));
        m_read.store(r + n, std::memory_order_release);
        return n;
    }

    // Consumidor: descarta até n itens; devolve quantos descartou.
    size_t skip(size_t n) noexcept
    {
        const size_t r = m_read.load(std::memory_order_relaxed);
        const size_t w = m_write.load(std::memory_order_acquire);
        n = std::min(n, w - r);
        m_read.store(r + n, std::memory_order_release);
        return n;
    }

    // Consumidor: esvazia a fila.
    void drain() noexcept { skip(readAvailable()); }

private:
    size_t m_capacity = 0;
    size_t m_mask = 0;
    std::unique_ptr<T[]> m_data;
    alignas(64) std::atomic<size_t> m_write{0};
    alignas(64) std::atomic<size_t> m_read{0};
};

// Fila de mensagens POD sobre o RingBuffer (comandos e eventos).
template <typename T>
class SpscQueue {
public:
    explicit SpscQueue(size_t capacity) : m_ring(capacity) {}
    bool push(const T &item) noexcept { return m_ring.write(&item, 1) == 1; }
    bool pop(T &item) noexcept { return m_ring.read(&item, 1) == 1; }
    size_t size() const noexcept { return m_ring.readAvailable(); }
    bool empty() const noexcept { return size() == 0; }

private:
    RingBuffer<T> m_ring;
};

// Buffer triplo: o escritor publica um estado completo sem trava e o leitor
// sempre pega o mais recente publicado, sem nunca ler um estado pela metade.
template <typename T>
class TripleBuffer {
public:
    // Escritor: o buffer onde montar o próximo estado.
    T &writeBuffer() noexcept { return m_bufs[m_back]; }

    // Escritor: publica o que foi montado em writeBuffer().
    void publish() noexcept
    {
        const uint8_t prev = m_middle.exchange(uint8_t(m_back | kDirty), std::memory_order_acq_rel);
        m_back = prev & kIndex;
    }

    // Leitor: pega o estado mais recente, se houver um novo. Devolve true se mudou.
    bool update() noexcept
    {
        if ((m_middle.load(std::memory_order_relaxed) & kDirty) == 0)
            return false;
        const uint8_t prev = m_middle.exchange(m_front, std::memory_order_acq_rel);
        m_front = prev & kIndex;
        return true;
    }

    // Leitor: o estado atual (válido até o próximo update()).
    const T &readBuffer() const noexcept { return m_bufs[m_front]; }

private:
    static constexpr uint8_t kIndex = 0x3;
    static constexpr uint8_t kDirty = 0x4;
    T m_bufs[3]{};
    uint8_t m_back = 0;
    uint8_t m_front = 2;
    alignas(64) std::atomic<uint8_t> m_middle{1};
};

} // namespace brs
