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
struct StockLocateTag {};

using Price        = StrongInt<PriceTag, std::int64_t>;
using Quantity     = StrongInt<QtyTag, std::uint32_t>;
using Notional     = StrongInt<NotionalTag, std::int64_t>;
using OrderId      = StrongInt<OrderIdTag, std::uint64_t>;
using TimestampNs = StrongInt<TimestampTag, std::uint64_t>;
using StockLocate  = StrongInt<StockLocateTag, std::uint16_t>;


enum class Side : std::uint8_t { Buy = 'B', Sell = 'S' };

// -----------------------------------------
// OPERATORS
// -----------------------------------------
// Multiply price by 10^4 to avoid floating point
inline constexpr std::int64_t price_scale = 10'000;

[[nodiscard]] constexpr Price operator+(Price a, Price b) noexcept {
    return Price{a.value() + b.value()};
}

[[nodiscard]] constexpr Price operator-(Price a, Price b) noexcept {
    return Price{a.value() - b.value()};
}

[[nodiscard]] constexpr Price operator-(Price a) noexcept { return Price{-a.value()}; }

template <typename Tag, std::integral Rep>
[[nodiscard]] constexpr std::optional<StrongInt<Tag, Rep>> checked_add(
    StrongInt<Tag, Rep> a, StrongInt<Tag, Rep> b) noexcept {
    Rep res{};
    if (__builtin_add_overflow(a.value(), b.value(), &res)) return std::nullopt;
    return StrongInt<Tag, Rep>{res};
}

template <typename Tag, std::integral Rep>
[[nodiscard]] constexpr std::optional<StrongInt<Tag, Rep>> checked_sub(
    StrongInt<Tag, Rep> a, StrongInt<Tag, Rep> b) noexcept {
    Rep res{};
    if (__builtin_sub_overflow(a.value(), b.value(), &res)) return std::nullopt;
    return StrongInt<Tag, Rep>{res};
}

// @brief notional = price * qty
[[nodiscard]] constexpr std::optional<Notional> checked_notional(Price a, Quantity b) noexcept {
    std::int64_t res{};
    if (__builtin_mul_overflow(a.value(), b.value(), &res)) return std::nullopt;
    return Notional{res};
}

[[nodiscard]] constexpr double to_dollars(Price p) noexcept {
    return static_cast<double>(p.value()) / static_cast<double>(price_scale);
}

}  // namespace lobster::core

template <typename Tag, typename Rep>
struct std::hash<lobster::core::StrongInt<Tag, Rep>> {
    [[nodiscard]] std::size_t operator()(
        const lobster::core::StrongInt<Tag, Rep>& v) const noexcept {
        return std::hash<Rep>{}(v.value());
    }
};
