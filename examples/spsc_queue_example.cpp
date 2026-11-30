// examples/spsc_queue_example.cpp
#include <cstdint>
#include <latch>
#include <memory>
#include <print>
#include <thread>

#include "lobster/core/clock.hpp"
#include "lobster/core/spsc_queue.hpp"

using lobster::core::Clock;
using lobster::core::SpscQueue;
using lobster::core::tick_end;
using lobster::core::tick_start;

constexpr std::uint64_t kItems = 20'000'000;

int main() {
    const Clock clock = Clock::calibrate();

    // 64K slots * 8 B = 512 KB plus padding: keep it off the stack.
    auto queue = std::make_unique<SpscQueue<std::uint64_t, (1 << 16)>>();

    std::latch go(1);
    bool order_ok = true;   // written only by the consumer, read after join()

    std::uint64_t empty_polls, full_spins = 0;

    std::thread consumer([&] {
        go.wait();
        std::uint64_t expected = 0, polls = 0;
        while (expected < kItems) {
            if (const auto* p = queue->front()) {
                if (*p != expected) { order_ok = false; return; }
                ++expected;
                queue->pop();
            } else {
                polls++;
            }
        }
        empty_polls = polls;
    });

    std::thread producer([&] {
        go.wait();
        std::uint64_t spins = 0;
        for (std::uint64_t i = 0; i < kItems; ++i)
            while (!queue->try_push(i)) {
                spins++;
            }   // spin while full
        full_spins = spins;
    });

    const auto t0 = tick_start();
    go.count_down();

    producer.join();
    consumer.join();
    const auto t1 = tick_end();

    if (!order_ok) { std::println("FAILED: out-of-order or lost item"); return 1; }

    const auto ns = static_cast<double>(clock.to_ns(t1 - t0));
    std::println("{} items | {:.1f} ms | {:.1f} ns/item | {:.1f} Mitems/s",
                 kItems, ns / 1e6, ns / kItems, kItems / ns * 1e3);

    std::println("empty polls: {} | full spins: {}", empty_polls, full_spins);
}
