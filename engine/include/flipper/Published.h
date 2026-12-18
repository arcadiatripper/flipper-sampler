// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
//
// A value handed from one writer thread to reader threads without locks (a sequence lock): the reader copies it
// and tries again while a write is in progress. For small trivially copyable values that change now and then
// (the sample's settings, the slice table).
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace flipper
{
template <typename T>
class Published
{
    static_assert (std::is_trivially_copyable_v<T>);
    static constexpr size_t words = (sizeof (T) + 7) / 8;
    std::atomic<uint32_t> seq { 0 };
    std::array<std::atomic<uint64_t>, words> data {};

public:
    void write (const T& v)  // one writer at a time
    {
        uint64_t tmp[words] {};
        std::memcpy (tmp, &v, sizeof (T));
        const auto s = seq.load (std::memory_order_relaxed);
        seq.store (s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);
        for (size_t i = 0; i < words; ++i)
            data[i].store (tmp[i], std::memory_order_relaxed);
        seq.store (s + 2, std::memory_order_release);
    }
    // (0.7.4) moves on with every write (by 2; odd while one is under way): the same even value as at a read means
    // nothing was written since
    uint32_t version() const { return seq.load (std::memory_order_acquire); }
    // wait-free read for the audio thread: returns false if a writer is mid-write (caller keeps previous value for a block)
    bool tryRead (T& out) const
    {
        const auto s1 = seq.load (std::memory_order_acquire);
        if (s1 & 1u)
            return false;
        uint64_t tmp[words];
        for (size_t i = 0; i < words; ++i)
            tmp[i] = data[i].load (std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_acquire);
        if (seq.load (std::memory_order_relaxed) != s1)
            return false;
        std::memcpy (&out, tmp, sizeof (T));
        return true;
    }
    T read() const
    {
        uint64_t tmp[words];
        for (;;)
        {
            const auto s1 = seq.load (std::memory_order_acquire);
            if (s1 & 1u)
                continue;
            for (size_t i = 0; i < words; ++i)
                tmp[i] = data[i].load (std::memory_order_relaxed);
            std::atomic_thread_fence (std::memory_order_acquire);
            if (seq.load (std::memory_order_relaxed) == s1)
                break;
        }
        T v;
        std::memcpy (&v, tmp, sizeof (T));
        return v;
    }
};
} // namespace flipper
