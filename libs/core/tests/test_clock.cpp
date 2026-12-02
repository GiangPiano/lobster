#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <lobster/core/clock.hpp>
#include <lobster/core/types.hpp>
#include <print>
#include <ratio>

TEST(Clock, SumFiveClockTest) {
    lobster::core::Clock clock = lobster::core::Clock::calibrate();
    auto start                 = lobster::core::tick_start();
    int sum                    = 0;
    for (int i = 0; i < 5; i++) sum++;
    auto end = lobster::core::tick_end();
    std::println("{}, time taken {} ns", sum, clock.to_ns(end - start));
}


TEST(Clock, MeasuresBusyLoop) {
    const auto clock = lobster::core::Clock::calibrate();

    const auto s0 = std::chrono::steady_clock::now();
    const auto t0 = lobster::core::tick_start();

    std::uint64_t sum = 0;
    for (std::uint64_t i = 0; i < 1'000'000; ++i) {
        sum += i;
        asm volatile("" : "+r"(sum));  // compiler barrier: stops loop folding
    }

    const auto t1    = lobster::core::tick_end();
    const auto s1    = std::chrono::steady_clock::now();
    const auto ns    = static_cast<double>(clock.to_ns(t1 - t0));
    const double ref = std::chrono::duration<double, std::nano>(s1 - s0).count();
    std::println("sum={}, {} ns (steady_clock: {} ns)", sum, ns, ref);

    EXPECT_EQ(sum, 499'999'500'000ULL);  // the work really ran
    EXPECT_GT(ns, 0.0);
    EXPECT_NEAR(ns / ref, 1.0, 0.10);  // agrees with steady_clock within 10 %
}
