#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

namespace lobster::core {

// @brief Strong scalar types: prices, quantities, order ids, timestamps.
// Read more about phantom types: https://dhilst.github.io/2025/06/05/CPP-phantom-types/
template <typename Tag, std::integral Rep>
class StrongInt {
public:
    constexpr StrongInt() noexcept = default;
    explicit constexpr StrongInt(Rep v) noexcept : v_{v} {}

    [[nodiscard]] constexpr Rep value() const noexcept { return v_; }

    friend constexpr auto operator<=>(const StrongInt& a, const StrongInt& b) noexcept = default;

private:
    Rep v_{};
};

struct PriceTag {};
struct QtyTag {};
struct NotionalTag {};
struct OrderIdTag {};
struct TimestampTag {};

using Price_t      = StrongInt<PriceTag, std::int64_t>;
using Qty_t        = StrongInt<QtyTag, std::uint32_t>;
using Notional_t   = StrongInt<NotionalTag, std::int64_t>;
using OrderId      = StrongInt<OrderIdTag, std::uint64_t>;
using Timestamp_ns = StrongInt<TimestampTag, std::uint64_t>;


enum class Side : std::uint8_t { Buy = 'B', Sell = 'S' };

// -----------------------------------------
// OPERATORS
// -----------------------------------------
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

template <typename Tag, typename Rep>
struct std::hash<lobster::core::StrongInt<Tag, Rep>> {
    [[nodiscard]] std::size_t operator()(
        const lobster::core::StrongInt<Tag, Rep>& v) const noexcept {
        return std::hash<Rep>{}(v.value());
    }
};
