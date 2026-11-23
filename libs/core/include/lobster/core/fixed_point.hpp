#pragma once

#include <concepts>
#include <cstdint>
#include <optional>

#include "types.hpp"

namespace lobster::core {

// Multiply price by 10^4 to avoid floating point
inline constexpr std::int64_t kPriceScale = 10'000;

[[nodiscard]] constexpr Price_t operator+(Price_t a, Price_t b) noexcept {
    return Price_t{a.value() + b.value()};
}

[[nodiscard]] constexpr Price_t operator-(Price_t a, Price_t b) noexcept {
    return Price_t{a.value() - b.value()};
}

[[nodiscard]] constexpr Price_t operator-(Price_t a) noexcept { return Price_t{-a.value()}; }

template <typename Tag, std::integral Rep>
[[nodiscard]] constexpr std::optional<StrongInt<Tag, Rep>> checked_add(
    StrongInt<Tag, Rep> a, StrongInt<Tag, Rep> b) noexcept {
    Rep res{};
    if (__builtin_add_overflow(a.value(), b.value(), &res)) return std::nullopt;
    return StrongInt<Tag, Rep>{res};
}

// @brief notional = price * qty
template <typename Tag, std::integral Rep>
[[nodiscard]] constexpr std::optional<StrongInt<Tag, Rep>> checked_sub(
    StrongInt<Tag, Rep> a, StrongInt<Tag, Rep> b) noexcept {
    Rep res{};
    if (__builtin_sub_overflow(a.value(), b.value(), &res)) return std::nullopt;
    return StrongInt<Tag, Rep>{res};
}

[[nodiscard]] constexpr std::optional<Notional_t> checked_notional(Price_t a, Qty_t b) noexcept {
    std::int64_t res{};
    if (__builtin_mul_overflow(a.value(), b.value(), &res)) return std::nullopt;
    return Notional_t{res};
}

[[nodiscard]] constexpr double to_dollars(Price_t p) noexcept {
    return static_cast<double>(p.value()) / static_cast<double>(kPriceScale);
}

}  // namespace lobster::core
