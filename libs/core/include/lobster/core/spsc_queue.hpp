#pragma once

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <type_traits>

#include "lobster/core/cache_line.hpp"

namespace lobster::core {

template <typename T, std::size_t N>
class SpscQueue {
public:
    static_assert(std::is_trivially_copyable_v<T>,
                  "SpscQueue is not usable with non-trivially-copyable type T.");
    static_assert(N >= 2 && std::has_single_bit(N), "N must be a power of two >= 2");

    bool try_push(const T& val) noexcept {
        auto& p          = producer_.value;
        std::size_t tail = p.tail.load(std::memory_order_relaxed);

        // the queue might look full, but not actually full due to stale cached tail. We need to
        // read the new state and check again
        if (tail - p.local_head == N) {
            p.local_head = consumer_.value.head.load(std::memory_order_acquire);
            if (tail - p.local_head == N) return false;
        }

        container_.value[tail & kMask] = val;
        p.tail.store(tail + 1, std::memory_order_release);

        return true;
    }

    [[nodiscard]] const T* front() noexcept {
        auto& c          = consumer_.value;
        std::size_t head = c.head.load(std::memory_order_relaxed);

        // Check empty
        if (head == c.local_tail) {
            c.local_tail = producer_.value.tail.load(std::memory_order_acquire);
            if (head == c.local_tail) return nullptr;
        }

        return &container_.value[head & kMask];
    }

    void pop() noexcept {
        auto& c = consumer_.value;
        c.head.store(c.head.load(std::memory_order_relaxed) + 1, std::memory_order_release);
    }

private:
    static constexpr std::size_t kMask = N - 1;

    struct ProducerState {
        std::atomic<std::size_t> tail{0};
        std::size_t local_head{0};  // stored locally for read-only operations
    };

    struct ConsumerState {
        std::atomic<std::size_t> head{0};
        std::size_t local_tail{0};
    };

    CachePadded<ProducerState> producer_;
    CachePadded<ConsumerState> consumer_;

    CachePadded<std::array<T, N>> container_;
};

}  // namespace lobster::core
