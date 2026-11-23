#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <lobster/core/fixed_point.hpp>
#include <type_traits>
#include <unordered_map>

#include "lobster/core/types.hpp"

using namespace lobster::core;

static_assert(!std::is_convertible_v<std::int64_t, Price_t>);
static_assert(!std::is_convertible_v<Price_t, std::int64_t>);
static_assert(!std::is_convertible_v<Price_t, Qty_t>);
static_assert(!std::is_same_v<OrderId, Timestamp_ns>);
static_assert(sizeof(Price_t) == sizeof(std::int64_t));
static_assert((Price_t{1'502'500} + Price_t{100}).value() == 1'502'600);

TEST(FixedPoint, ItchEncoding) { EXPECT_DOUBLE_EQ(to_dollars(Price_t{1'502'500}), 150.25); }

TEST(FixedPoint, PriceArithmetic) {
    constexpr Price_t a{1'502'500}, b{100};
    EXPECT_EQ((a - b).value(), 1'502'400);
    EXPECT_EQ((-a).value(), -1'502'500);
    EXPECT_LT(b, a);
}

TEST(FixedPoint, Notional) {
    const auto n = checked_notional(Price_t{1'502'500}, Qty_t{100});
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n->value(), 150'250'000);
}

TEST(FixedPoint, NotionalNegativePrice) {
    const auto n = checked_notional(Price_t{-5}, Qty_t{3});
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n->value(), -15);
}

TEST(FixedPoint, NotionalOverflow) {
    EXPECT_FALSE(checked_notional(Price_t{std::numeric_limits<std::int64_t>::max()}, Qty_t{2}));
    EXPECT_TRUE(checked_notional(Price_t{std::numeric_limits<std::int64_t>::max()}, Qty_t{1}));
    EXPECT_TRUE(checked_notional(Price_t{1}, Qty_t{std::numeric_limits<std::uint32_t>::max()}));
}

TEST(FixedPoint, CheckedQtyAddSub) {
    EXPECT_EQ(checked_add(Qty_t{5}, Qty_t{7})->value(), 12U);
    EXPECT_EQ(checked_sub(Qty_t{7}, Qty_t{7})->value(), 0U);
    EXPECT_FALSE(checked_sub(Qty_t{6}, Qty_t{7}));
    EXPECT_FALSE(checked_add(Qty_t{std::numeric_limits<std::uint32_t>::max()}, Qty_t{1}));
}

TEST(FixedPoint, OrderIdHashable) {
    std::unordered_map<OrderId, int> m;
    m[OrderId{42}] = 1;
    EXPECT_EQ(m.at(OrderId{42}), 1);
}
