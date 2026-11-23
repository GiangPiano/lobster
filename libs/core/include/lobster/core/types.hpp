#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>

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

}  // namespace lobster::core

template <typename Tag, typename Rep>
struct std::hash<lobster::core::StrongInt<Tag, Rep>> {
    [[nodiscard]] std::size_t operator()(
        const lobster::core::StrongInt<Tag, Rep>& v) const noexcept {
        return std::hash<Rep>{}(v.value());
    }
};
