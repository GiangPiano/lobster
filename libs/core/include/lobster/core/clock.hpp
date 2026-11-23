#pragma once

#include <chrono>
#include <cstdint>
#if defined(__x86_64__)
#include <x86intrin.h>
#endif

namespace lobster::core {

// __extension__ suppresses -Wpedantic
__extension__ using u128 = __int128;

// read current CPU counter
[[nodiscard]] inline std::uint64_t read_ticks() {
#if defined(__x86_64__)
    return __rdtsc();
#elif defined(__aarch64__)
    std::uint64_t ticks{};
    asm volatile("mrs %0, cntvct_el0" : "=r"(ticks));
    return ticks;
#else
    return static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

// read current CPU counter, serialized -> prevent leakage from the previous code
[[nodiscard]] inline std::uint64_t tick_start() {
#if defined(__x86_64__)
    _mm_lfence();
    return __rdtsc();
#elif defined(__aarch64__)
    std::uint64_t ticks{};
    asm volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(ticks)::"memory");
    return ticks;
#else
    return static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

// read current CPU counter, serialized -> prevent leakage from the previous code
[[nodiscard]] inline std::uint64_t tick_end() {
#if defined(__x86_64__)
    unsigned tmp;
    const std::uint64_t ticks = __rdtscp(&tmp);
    _mm_lfence();
    return ticks;
#elif defined(__aarch64__)
    std::uint64_t ticks{};
    asm volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(ticks)::"memory");
    return ticks;
#else
    return static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

/* @brief Convert CPU cycle count to nanoseconds
 *      ns = ns_per_tick * delta_tick / kTimeScale
 *
 * ns_per_tick factor is calibrated on startup
 *      ns_per_tick = delta_time * kTimeScale / delta_tick
 * ticks is specified by callers (default = 20)
 */
class Clock {
public:
    [[nodiscard]] static Clock calibrate(
        std::chrono::nanoseconds window = std::chrono::milliseconds{20}) {
        const auto time_start = std::chrono::steady_clock::now();
        const auto tick_start = read_ticks();

        auto time_end = time_start;
        while (time_end - time_start < window)
            time_end = std::chrono::steady_clock::now();  // blocks for duration window
        const auto tick_end = read_ticks();

        const auto delta_time = static_cast<u128>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(time_end - time_start).count());
        const auto delta_tick = tick_end - tick_start;

        Clock clock;
        clock.ns_per_tick = static_cast<std::uint64_t>(delta_time * kTimeScale / delta_tick);
        return clock;
    }

    [[nodiscard]] std::uint64_t to_ns(std::uint64_t ticks) const noexcept {
        return static_cast<std::uint64_t>(static_cast<u128>(ticks) * ns_per_tick / kTimeScale);
    }

private:
    static constexpr u128 kTimeScale{u128{1} << 32};
    Clock() = default;
    std::uint64_t ns_per_tick{0};
};

}  // namespace lobster::core
