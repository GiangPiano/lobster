#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <lobster/core/types.hpp>
#include <type_traits>
#include <unordered_map>

using namespace lobster::core;

static_assert(!std::is_convertible_v<std::int64_t, Price>);
static_assert(!std::is_convertible_v<Price, std::int64_t>);
static_assert(!std::is_convertible_v<Price, Quantity>);
static_assert(!std::is_same_v<OrderId, Timestamp_ns>);
static_assert(sizeof(Price) == sizeof(std::int64_t));
static_assert((Price{1'502'500} + Price{100}).value() == 1'502'600);

TEST(FixedPoint, ItchEncoding) { EXPECT_DOUBLE_EQ(to_dollars(Price{1'502'500}), 150.25); }

TEST(FixedPoint, PriceArithmetic) {
    constexpr Price a{1'502'500};
    constexpr Price b{100};
    EXPECT_EQ((a - b).value(), 1'502'400);
    EXPECT_EQ((-a).value(), -1'502'500);
    EXPECT_LT(b, a);
}

TEST(FixedPoint, Notional) {
    const auto n = checked_notional(Price{1'502'500}, Quantity{100});
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n->value(), 150'250'000);
}

TEST(FixedPoint, NotionalNegativePrice) {
    const auto n = checked_notional(Price{-5}, Quantity{3});
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n->value(), -15);
}

TEST(FixedPoint, NotionalOverflow) {
    EXPECT_FALSE(checked_notional(Price{std::numeric_limits<std::int64_t>::max()}, Quantity{2}));
    EXPECT_TRUE(checked_notional(Price{std::numeric_limits<std::int64_t>::max()}, Quantity{1}));
    EXPECT_TRUE(checked_notional(Price{1}, Quantity{std::numeric_limits<std::uint32_t>::max()}));
}

TEST(FixedPoint, CheckedQuantityAddSub) {
    EXPECT_EQ(checked_add(Quantity{5}, Quantity{7})->value(), 12U);
    EXPECT_EQ(checked_sub(Quantity{7}, Quantity{7})->value(), 0U);
    EXPECT_FALSE(checked_sub(Quantity{6}, Quantity{7}));
    EXPECT_FALSE(checked_add(Quantity{std::numeric_limits<std::uint32_t>::max()}, Quantity{1}));
}

TEST(FixedPoint, OrderIdHashable) {
    std::unordered_map<OrderId, int> m;
    m[OrderId{42}] = 1;
    EXPECT_EQ(m.at(OrderId{42}), 1);
}
