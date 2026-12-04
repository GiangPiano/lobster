#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "lobster/core/types.hpp"
#include "lobster/itch/messages.hpp"

namespace lobster::itch {
namespace {

// ---------------------------------------------------------------------------
// Frame builder. Deliberately independent of lobster::core::store_big_endian so these tests
// validate the views even if that helper is broken.
// ---------------------------------------------------------------------------
template <std::size_t N>
class Frame {
public:
    Frame(char tag, std::uint16_t locate, std::uint16_t tracking, std::uint64_t ts48) {
        bytes_[0] = static_cast<std::byte>(tag);
        put(1, locate);
        put(3, tracking);
        put_be(5, ts48, 6);
    }

    template <typename T>
    Frame& put(std::size_t off, T value) {
        put_be(off, static_cast<std::uint64_t>(value), sizeof(T));
        return *this;
    }

    Frame& chr(std::size_t off, char c) {
        bytes_.at(off) = static_cast<std::byte>(c);
        return *this;
    }

    Frame& str(std::size_t off, std::string_view s) {
        for (std::size_t i = 0; i < s.size(); ++i) chr(off + i, s[i]);
        return *this;
    }

    [[nodiscard]] std::span<const std::byte> span() const { return bytes_; }

private:
    void put_be(std::size_t off, std::uint64_t v, std::size_t nbytes) {
        for (std::size_t i = 0; i < nbytes; ++i)
            bytes_.at(off + i) = static_cast<std::byte>((v >> (8 * (nbytes - 1 - i))) & 0xFF);
    }

    std::array<std::byte, N> bytes_{};
};

// Distinct, asymmetric values so a wrong offset or wrong endianness cannot pass by accident.
constexpr std::uint16_t locate = 0x0102;
constexpr std::uint16_t tracking = 0x0304;
constexpr std::uint64_t ts = 0x0A0B0C0D0E0FULL;  // 6 distinct bytes
constexpr std::uint64_t ref = 0x1112131415161718ULL;
constexpr std::uint64_t ref2 = 0x2122232425262728ULL;
constexpr std::uint32_t shares = 0x00010203U;
constexpr std::uint32_t price = 0x00ABCDEFU;
constexpr std::uint64_t match = 0x3132333435363738ULL;

// ---------------------------------------------------------------------------
// Wire-size table
// ---------------------------------------------------------------------------
TEST(ItchMessages, WireSizeTable) {
    EXPECT_EQ(message_wire_size('S'), 12U);
    EXPECT_EQ(message_wire_size('R'), 39U);
    EXPECT_EQ(message_wire_size('H'), 25U);
    EXPECT_EQ(message_wire_size('A'), 36U);
    EXPECT_EQ(message_wire_size('F'), 40U);
    EXPECT_EQ(message_wire_size('E'), 31U);
    EXPECT_EQ(message_wire_size('C'), 36U);
    EXPECT_EQ(message_wire_size('X'), 23U);
    EXPECT_EQ(message_wire_size('D'), 19U);
    EXPECT_EQ(message_wire_size('U'), 35U);
    EXPECT_EQ(message_wire_size('P'), 44U);
}

TEST(ItchMessages, WireSizeUnknownTypeIsZero) {
    EXPECT_EQ(message_wire_size('Z'), 0U);
    EXPECT_EQ(message_wire_size('\0'), 0U);
    EXPECT_EQ(message_wire_size('a'), 0U);  // tags are case-sensitive
}

// ---------------------------------------------------------------------------
// Common header
// ---------------------------------------------------------------------------
TEST(ItchHeader, FieldsDecodeFromDistinctBytes) {
    const Frame<19> f('D', locate, tracking, ts);
    const auto m = view_as<OrderDeleteMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->message_type(), 'D');
    EXPECT_EQ(m->stock_locate().value(), locate);
    EXPECT_EQ(m->tracking_number(), tracking);
    EXPECT_EQ(m->timestamp().value(), ts);
}

TEST(ItchHeader, Timestamp48BitEdgeValues) {
    for (const std::uint64_t edge_ts :
         {std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{256}, std::uint64_t{0xFFFFFFFFFFFF},
          std::uint64_t{0x800000000000}, std::uint64_t{0x0000FFFFFFFF}}) {
        const Frame<19> f('D', 0, 0, edge_ts);
        const auto m = view_as<OrderDeleteMessage>(f.span());
        ASSERT_TRUE(m.has_value());
        EXPECT_EQ(m->timestamp().value(), edge_ts) << "ts=" << edge_ts;
    }
}

TEST(ItchHeader, TimestampDoesNotBleedIntoNeighbours) {
    // Max timestamp, zero locate/tracking/order ref: any over-read of the 6-byte field would show.
    const Frame<19> f('D', 0, 0, 0xFFFFFFFFFFFFULL);
    const auto m = view_as<OrderDeleteMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->stock_locate().value(), 0U);
    EXPECT_EQ(m->tracking_number(), 0U);
    EXPECT_EQ(m->order_id().value(), 0U);
}

// ---------------------------------------------------------------------------
// view_as rejection paths
// ---------------------------------------------------------------------------
TEST(ItchViewAs, RejectsEmptyFrame) {
    EXPECT_FALSE(view_as<OrderDeleteMessage>(std::span<const std::byte>{}).has_value());
}

TEST(ItchViewAs, RejectsTruncatedFrame) {
    const Frame<36> f('A', locate, tracking, ts);
    EXPECT_FALSE(view_as<AddOrderMessage>(f.span().first(35)).has_value());
    EXPECT_FALSE(view_as<AddOrderMessage>(f.span().first(1)).has_value());
}

TEST(ItchViewAs, RejectsOversizedFrame) {
    const Frame<37> f('A', locate, tracking, ts);
    EXPECT_FALSE(view_as<AddOrderMessage>(f.span()).has_value());
}

TEST(ItchViewAs, RejectsWrongTag) {
    const Frame<19> f('D', locate, tracking, ts);
    EXPECT_FALSE(view_as<OrderCancelMessage>(f.span()).has_value());   // X is 23 bytes anyway
    const Frame<23> g('D', locate, tracking, ts);                   // right size, wrong tag
    EXPECT_FALSE(view_as<OrderCancelMessage>(g.span()).has_value());
}

TEST(ItchViewAs, AddOrderAndMpidVariantsAreDistinct) {
    const Frame<36> a('A', locate, tracking, ts);
    const Frame<40> f('F', locate, tracking, ts);
    EXPECT_TRUE(view_as<AddOrderMessage>(a.span()).has_value());
    EXPECT_FALSE(view_as<AddOrderMpidMessage>(a.span()).has_value());
    EXPECT_TRUE(view_as<AddOrderMpidMessage>(f.span()).has_value());
    EXPECT_FALSE(view_as<AddOrderMessage>(f.span()).has_value());
}

// ---------------------------------------------------------------------------
// parse_side
// ---------------------------------------------------------------------------
TEST(ItchSide, ParsesBuySellAndRejectsGarbage) {
    EXPECT_EQ(parse_side(static_cast<std::byte>('B')), core::Side::Buy);
    EXPECT_EQ(parse_side(static_cast<std::byte>('S')), core::Side::Sell);
    EXPECT_FALSE(parse_side(static_cast<std::byte>('Z')).has_value());
    EXPECT_FALSE(parse_side(static_cast<std::byte>(0)).has_value());
    EXPECT_FALSE(parse_side(static_cast<std::byte>('b')).has_value());
}

// ---------------------------------------------------------------------------
// One golden test per message type
// ---------------------------------------------------------------------------
TEST(ItchGolden, SystemEvent) {
    Frame<12> f('S', locate, tracking, ts);
    f.chr(11, 'O');
    const auto m = view_as<SystemEventMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->event_code(), 'O');
}

TEST(ItchGolden, StockDirectory) {
    Frame<39> f('R', locate, tracking, ts);
    f.str(11, "AAPL    ").chr(19, 'Q').chr(20, 'N').put<std::uint32_t>(21, 100);
    const auto m = view_as<StockDirectoryMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->stock(), "AAPL    ");
    EXPECT_EQ(m->market_category(), 'Q');
    EXPECT_EQ(m->financial_status(), 'N');
    EXPECT_EQ(m->round_lot_size(), 100U);
}

TEST(ItchGolden, StockTradingAction) {
    Frame<25> f('H', locate, tracking, ts);
    f.str(11, "MSFT    ").chr(19, 'T');
    const auto m = view_as<StockTradingActionMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->stock(), "MSFT    ");
    EXPECT_EQ(m->trading_state(), 'T');
}

TEST(ItchGolden, AddOrder) {
    Frame<36> f('A', locate, tracking, ts);
    f.put(11, ref).chr(19, 'B').put(20, shares).str(24, "AAPL    ").put(32, price);
    const auto m = view_as<AddOrderMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->order_id().value(), ref);
    ASSERT_TRUE(m->side().has_value());
    EXPECT_EQ(*m->side(), core::Side::Buy);
    EXPECT_EQ(m->shares().value(), shares);
    EXPECT_EQ(m->stock(), "AAPL    ");
    EXPECT_EQ(m->price().value(), static_cast<std::int64_t>(price));
}

TEST(ItchGolden, AddOrderSellSide) {
    Frame<36> f('A', locate, tracking, ts);
    f.chr(19, 'S');
    const auto m = view_as<AddOrderMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    ASSERT_TRUE(m->side().has_value());
    EXPECT_EQ(*m->side(), core::Side::Sell);
}

TEST(ItchGolden, AddOrderInvalidSideYieldsNullopt) {
    Frame<36> f('A', locate, tracking, ts);
    f.chr(19, 'Z');
    const auto m = view_as<AddOrderMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_FALSE(m->side().has_value());
}

TEST(ItchGolden, AddOrderPriceIsUnsignedOnTheWire) {
    // 0xFFFFFFFF must widen to 4294967295, not -1.
    Frame<36> f('A', locate, tracking, ts);
    f.put<std::uint32_t>(32, 0xFFFFFFFFU);
    const auto m = view_as<AddOrderMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->price().value(), std::int64_t{4294967295});
}

TEST(ItchGolden, AddOrderMpid) {
    Frame<40> f('F', locate, tracking, ts);
    f.put(11, ref).chr(19, 'S').put(20, shares).str(24, "AAPL    ").put(32, price).str(
        36, "GSCO");
    const auto m = view_as<AddOrderMpidMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->order_id().value(), ref);
    EXPECT_EQ(*m->side(), core::Side::Sell);
    EXPECT_EQ(m->shares().value(), shares);
    EXPECT_EQ(m->price().value(), static_cast<std::int64_t>(price));
    EXPECT_EQ(m->attribution(), "GSCO");

    // Slices to the base view, so the book can share one add path for 'A' and 'F'.
    const AddOrderMessage base = *m;
    EXPECT_EQ(base.order_id().value(), ref);
    EXPECT_EQ(base.shares().value(), shares);
}

TEST(ItchGolden, OrderExecuted) {
    Frame<31> f('E', locate, tracking, ts);
    f.put(11, ref).put(19, shares).put(23, match);
    const auto m = view_as<OrderExecutedMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->order_id().value(), ref);
    EXPECT_EQ(m->executed_shares().value(), shares);
    EXPECT_EQ(m->match_number(), match);
}

TEST(ItchGolden, OrderExecutedWithPrice) {
    Frame<36> f('C', locate, tracking, ts);
    f.put(11, ref).put(19, shares).put(23, match).chr(31, 'Y').put(32, price);
    const auto m = view_as<OrderExecutedWithPriceMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->order_id().value(), ref);
    EXPECT_EQ(m->executed_shares().value(), shares);
    EXPECT_EQ(m->match_number(), match);
    EXPECT_EQ(m->printable(), 'Y');
    EXPECT_EQ(m->execution_price().value(), static_cast<std::int64_t>(price));
}

TEST(ItchGolden, OrderCancel) {
    Frame<23> f('X', locate, tracking, ts);
    f.put(11, ref).put(19, shares);
    const auto m = view_as<OrderCancelMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->order_id().value(), ref);
    EXPECT_EQ(m->canceled_shares().value(), shares);
}

TEST(ItchGolden, OrderDelete) {
    Frame<19> f('D', locate, tracking, ts);
    f.put(11, ref);
    const auto m = view_as<OrderDeleteMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->order_id().value(), ref);
}

TEST(ItchGolden, OrderReplace) {
    Frame<35> f('U', locate, tracking, ts);
    f.put(11, ref).put(19, ref2).put(27, shares).put(31, price);
    const auto m = view_as<OrderReplaceMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->original_order_id().value(), ref);
    EXPECT_EQ(m->new_order_id().value(), ref2);
    EXPECT_NE(m->original_order_id().value(), m->new_order_id().value());
    EXPECT_EQ(m->new_shares().value(), shares);
    EXPECT_EQ(m->price().value(), static_cast<std::int64_t>(price));
}

TEST(ItchGolden, Trade) {
    Frame<44> f('P', locate, tracking, ts);
    f.put(11, ref)
        .chr(19, 'B')
        .put(20, shares)
        .str(24, "AAPL    ")
        .put(32, price)
        .put(36, match);
    const auto m = view_as<TradeMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->order_id().value(), ref);
    EXPECT_EQ(*m->side(), core::Side::Buy);
    EXPECT_EQ(m->shares().value(), shares);
    EXPECT_EQ(m->stock(), "AAPL    ");
    EXPECT_EQ(m->price().value(), static_cast<std::int64_t>(price));
    EXPECT_EQ(m->match_number(), match);
}

// ---------------------------------------------------------------------------
// Views must not copy: they alias the caller's buffer.
// ---------------------------------------------------------------------------
TEST(ItchViews, AliasTheUnderlyingBuffer) {
    Frame<19> f('D', locate, tracking, ts);
    f.put(11, ref);
    const auto m = view_as<OrderDeleteMessage>(f.span());
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->buf.data(), f.span().data());
    EXPECT_EQ(m->buf.size(), 19U);
}

}  // namespace
}  // namespace lobster::marketdata
