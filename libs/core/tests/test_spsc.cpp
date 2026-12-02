#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>
#include <type_traits>

#include <lobster/core/spsc_queue.hpp>

namespace lobster::core {
namespace {

// 64-byte payload: every word is derived from seq, so a stale or half-visible slot is detectable.
struct Payload {
    std::uint64_t seq;
    std::array<std::uint64_t, 7> fill;
};
static_assert(std::is_trivially_copyable_v<Payload>);

Payload make_payload(std::uint64_t seq) {
    Payload p{};
    p.seq = seq;
    p.fill.fill(~seq);
    return p;
}

bool is_intact(const Payload& p, std::uint64_t expected_seq) {
    if (p.seq != expected_seq) return false;
    return std::ranges::all_of(p.fill, [&expected_seq](const auto w) { return w == ~expected_seq; });
}

constexpr std::uint64_t kStressCount = 5'000'000;

// ---------------------------------------------------------------------------
// Single-threaded semantics
// ---------------------------------------------------------------------------

TEST(SpscQueueTest, EmptyQueueHasNoFront) {
    SpscQueue<int, 8> q;
    EXPECT_EQ(q.front(), nullptr);
}

TEST(SpscQueueTest, PushThenFrontThenPop) {
    SpscQueue<int, 8> q;
    ASSERT_TRUE(q.try_push(42));

    const int* f = q.front();
    ASSERT_NE(f, nullptr);
    EXPECT_EQ(*f, 42);

    q.pop();
    EXPECT_EQ(q.front(), nullptr);
}

TEST(SpscQueueTest, FrontDoesNotConsume) {
    SpscQueue<int, 8> q;
    ASSERT_TRUE(q.try_push(7));

    const int* a = q.front();
    const int* b = q.front();
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a, b);
    EXPECT_EQ(*a, 7);
}

TEST(SpscQueueTest, HoldsExactlyNElements) {
    constexpr std::size_t N = 8;
    SpscQueue<std::uint64_t, N> q;

    for (std::uint64_t i = 0; i < N; ++i) ASSERT_TRUE(q.try_push(i)) << "push " << i;
    EXPECT_FALSE(q.try_push(999)) << "queue should be full at N, not N-1";

    // Draining must preserve FIFO order.
    for (std::uint64_t i = 0; i < N; ++i) {
        const auto* f = q.front();
        ASSERT_NE(f, nullptr);
        EXPECT_EQ(*f, i);
        q.pop();
    }
    EXPECT_EQ(q.front(), nullptr);
}

TEST(SpscQueueTest, PushSucceedsAfterPopFromFull) {
    // Exercises the "looks full -> refresh cached head -> not actually full" path.
    constexpr std::size_t N = 4;
    SpscQueue<std::uint64_t, N> q;

    for (std::uint64_t i = 0; i < N; ++i) ASSERT_TRUE(q.try_push(i));
    ASSERT_FALSE(q.try_push(100));

    ASSERT_NE(q.front(), nullptr);
    q.pop();

    EXPECT_TRUE(q.try_push(100));
    EXPECT_FALSE(q.try_push(101));
}

TEST(SpscQueueTest, EmptyAfterDrainThenRefill) {
    // Exercises the "looks empty -> refresh cached tail" path.
    SpscQueue<std::uint64_t, 4> q;

    ASSERT_TRUE(q.try_push(1));
    ASSERT_NE(q.front(), nullptr);
    q.pop();
    EXPECT_EQ(q.front(), nullptr);

    ASSERT_TRUE(q.try_push(2));
    const auto* f = q.front();
    ASSERT_NE(f, nullptr);
    EXPECT_EQ(*f, 2U);
}

TEST(SpscQueueTest, FifoOrderAcrossManyWraparounds) {
    // Capacity 4, partial fills of 3 -> indices wrap the array many times.
    constexpr std::size_t N = 4;
    SpscQueue<std::uint64_t, N> q;

    std::uint64_t next_push = 0;
    std::uint64_t next_pop = 0;
    for (int round = 0; round < 10'000; ++round) {
        for (int i = 0; i < 3; ++i) ASSERT_TRUE(q.try_push(next_push++));
        for (int i = 0; i < 3; ++i) {
            const auto* f = q.front();
            ASSERT_NE(f, nullptr);
            ASSERT_EQ(*f, next_pop++);
            q.pop();
        }
    }
    EXPECT_EQ(q.front(), nullptr);
}

TEST(SpscQueueTest, PayloadSurvivesRoundTrip) {
    SpscQueue<Payload, 8> q;
    ASSERT_TRUE(q.try_push(make_payload(123)));

    const Payload* f = q.front();
    ASSERT_NE(f, nullptr);
    EXPECT_TRUE(is_intact(*f, 123));
}

// ---------------------------------------------------------------------------
// Two-thread stress (this is the one TSan cares about)
// ---------------------------------------------------------------------------

template <std::size_t N>
void run_stress(std::uint64_t count) {
    // Heap-allocated once at startup: the queue object is large.
    auto q = std::make_unique<SpscQueue<Payload, N>>();
    std::atomic<bool> abort{false};

    std::thread producer([&] {
        for (std::uint64_t i = 0; i < count; ++i) {
            const Payload p = make_payload(i);
            while (!q->try_push(p)) {
                if (abort.load(std::memory_order_relaxed)) return;
                std::this_thread::yield();
            }
        }
    });

    std::uint64_t expected = 0;
    while (expected < count) {
        const Payload* p = q->front();
        if (p == nullptr) {
            std::this_thread::yield();
            continue;
        }
        if (!is_intact(*p, expected)) {
            ADD_FAILURE() << "corrupt or out-of-order element at index " << expected
                          << " (got seq " << p->seq << ")";
            abort.store(true, std::memory_order_relaxed);
            break;
        }
        q->pop();
        ++expected;
    }

    producer.join();
    if (!abort.load()) EXPECT_EQ(expected, count);
}

TEST(SpscQueueStressTest, SmallCapacityMaximumContention) { run_stress<2>(kStressCount); }

TEST(SpscQueueStressTest, MediumCapacity) { run_stress<64>(kStressCount); }

TEST(SpscQueueStressTest, LargeCapacity) { run_stress<4096>(kStressCount); }

TEST(SpscQueueTest, HelpersAreSelfConsistent) {
    const Payload p = make_payload(123);
    EXPECT_TRUE(is_intact(p, 123));
    EXPECT_EQ(p.seq, 123U);
    for (std::size_t i = 0; i < p.fill.size(); ++i)
        EXPECT_EQ(p.fill.at(i), ~std::uint64_t{123}) << "fill[" << i << "]";
}

}  // namespace
}  // namespace lobster::core
