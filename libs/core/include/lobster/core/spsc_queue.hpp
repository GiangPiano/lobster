#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>

#include "lobster/core/cache_line.hpp"

namespace lobster::core {

template <typename T, std::size_t N>
class SpscQueue {
public:
    static_assert(std::is_trivially_copyable_v<T>,
                  "SpscQueue is not usable with non-trivially-copyable type T.");

    bool try_push(const T& val) noexcept {
        auto& p          = producer_.value;
        std::size_t tail = p.tail.load(std::memory_order_acquire);

        // the queue might look full, but not actually full due to stale cached tail. We need to
        // read the new state and check again
        if (tail - p.local_head == N) {
            p.local_head = consumer_.value.head.load(std::memory_order_relaxed);
            if (tail - p.local_head == N) return false;
        }

        container_.value[tail & kMask] = val;
        p.tail.store(p.tail.load() + 1, std::memory_order_release);

        return true;
    }

    [[nodiscard]] const T* front() noexcept {
        auto& c          = consumer_.value;
        std::size_t head = c.head.load(std::memory_order_acquire);

        // Check empty
        if (head == c.local_tail) {
            c.local_tail = producer_.value.tail.load(std::memory_order_relaxed);
            if (head == c.local_tail) return nullptr;
        }

        return &container_.value[head & kMask];
    }

    void pop() noexcept {
        consumer_.value.head.store(consumer_.value.head.load(std::memory_order_relaxed) + 1,
                                   std::memory_order_release);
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
