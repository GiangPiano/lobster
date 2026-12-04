#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "lobster/core/big_endian.hpp"
#include "lobster/core/types.hpp"

namespace lobster::itch {

/**
 * @brief Exact wire size of an ITCH 5.0 message (NASDAQ TotalView-ITCH 5.0, Section 4).
 * @param message_type the 1-byte ASCII message tag
 * @return size in bytes, or 0 for unknown message types
 * @note Used to cross-check the framing length prefix, not to find message boundaries.
 */
[[nodiscard]] constexpr std::size_t message_wire_size(char message_type) noexcept {
    switch (message_type) {
        case 'S': return 12;  // 4.1   System Event
        case 'R': return 39;  // 4.2.1 Stock Directory
        case 'H': return 25;  // 4.2.2 Stock Trading Action
        case 'Y': return 20;  // 4.2.3 Reg SHO Short Sale Price Test Restricted Indicator
        case 'L': return 26;  // 4.2.4 Market Participant Position
        case 'V': return 35;  // 4.2.5.1 MWCB Decline Level
        case 'W': return 12;  // 4.2.5.2 MWCB Status
        case 'K': return 28;  // 4.2.6 IPO Quoting Period Update
        case 'A': return 36;  // 4.3.1 Add Order - No MPID Attribution
        case 'F': return 40;  // 4.3.2 Add Order with MPID Attribution
        case 'E': return 31;  // 4.4.1 Order Executed
        case 'C': return 36;  // 4.4.2 Order Executed With Price
        case 'X': return 23;  // 4.4.3 Order Cancel
        case 'D': return 19;  // 4.4.4 Order Delete
        case 'U': return 35;  // 4.4.5 Order Replace
        case 'P': return 44;  // 4.5.1 Trade (Non-Cross)
        case 'Q': return 40;  // 4.5.2 Cross Trade
        case 'B': return 19;  // 4.5.3 Broken Trade / Order Execution
        case 'I': return 50;  // 4.6   Net Order Imbalance Indicator (NOII)
        case 'N': return 20;  // 4.7   Retail Price Improvement Indicator (RPII)
        default: return 0;
    }
}

// Size of the header shared by every ITCH message: tag, locate, tracking, timestamp.
inline constexpr std::size_t HEADER_SIZE = 11;
inline constexpr std::size_t PREFIX_SIZE = 2;

/**
 * @brief Validate a wire byte before constructing a Side.
 * @return Side::Buy for 'B', Side::Sell for 'S', std::nullopt otherwise
 */
[[nodiscard]] inline std::optional<core::Side> parse_side(std::byte raw) noexcept {
    const char c = static_cast<char>(raw);
    if (c == 'B') return core::Side::Buy;
    if (c == 'S') return core::Side::Sell;
    return std::nullopt;
}

/**
 * @brief Non-owning view over one ITCH frame, with the fields common to all messages.
 * @note Never construct directly from untrusted input: use view_as<Msg>(), which checks the
 *       frame size and type tag so the accessors below can index without bounds checks.
 * @warning The view is only valid as long as the underlying buffer / queue slot is.
 */
struct MessageView {
    std::span<const std::byte> buf;

    explicit constexpr MessageView(std::span<const std::byte> b) noexcept : buf{b} {}

    [[nodiscard]] char message_type() const noexcept { return static_cast<char>(buf[0]); }
    [[nodiscard]] core::StockLocate stock_locate() const noexcept {
        return core::StockLocate{core::load_big_endian<std::uint16_t>(buf.data() + 1)};
    }
    [[nodiscard]] std::uint16_t tracking_number() const noexcept {
        return core::load_big_endian<std::uint16_t>(buf.data() + 3);
    }
    [[nodiscard]] core::TimestampNs timestamp() const noexcept {
        return core::TimestampNs{core::load_big_endian<std::uint64_t>(buf.data() + 5, 6)};
    }

protected:
    template <typename T>
    [[nodiscard]] T be(std::size_t offset) const noexcept {
        return core::load_big_endian<T>(buf.data() + offset);
    }
    [[nodiscard]] char ch(std::size_t offset) const noexcept {
        return static_cast<char>(buf[offset]);
    }
    [[nodiscard]] core::OrderId order_ref_at(std::size_t offset) const noexcept {
        return core::OrderId{be<std::uint64_t>(offset)};
    }
    [[nodiscard]] core::Quantity shares_at(std::size_t offset) const noexcept {
        return core::Quantity{be<std::uint32_t>(offset)};
    }
    [[nodiscard]] core::Price price_at(std::size_t offset) const noexcept {
        return core::Price{static_cast<std::int64_t>(be<std::uint32_t>(offset))};
    }
    /// 8-character, right-space-padded ASCII field (e.g. "AAPL    ").
    [[nodiscard]] std::string_view stock_at(std::size_t offset) const noexcept {
        return {reinterpret_cast<const char*>(buf.data() + offset), 8};
    }
};

template <typename T>
concept ItchMessage = std::derived_from<T, MessageView> && requires {
    { T::tag } -> std::convertible_to<char>;
    { T::size } -> std::convertible_to<std::size_t>;
};

/**
 * @brief Construct a typed view if and only if the frame has the right type tag and exact size.
 * @tparam Msg a message view type with static tag and size
 * @return the view, or std::nullopt for a wrong tag or a truncated / oversized frame
 */
template <typename Msg>
[[nodiscard]] inline std::optional<Msg> view_as(std::span<const std::byte> frame) noexcept {
    if (frame.size() != Msg::size) return std::nullopt;
    if (static_cast<char>(frame[0]) != Msg::tag) return std::nullopt;
    return Msg{frame};
}

// ---------------------------------------------------------------------------
// 4.1 System Event
// ---------------------------------------------------------------------------
struct SystemEventMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'S';
    static constexpr std::size_t size = 12;
    static constexpr std::size_t event_code_offset = 11;
    static_assert(event_code_offset + 1 == size);

    [[nodiscard]] char event_code() const noexcept { return ch(event_code_offset); }
};

// ---------------------------------------------------------------------------
// 4.2.1 Stock Directory
// ---------------------------------------------------------------------------
struct StockDirectoryMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'R';
    static constexpr std::size_t size = 39;
    static constexpr std::size_t stock_offset = 11;
    static constexpr std::size_t market_category_offset = 19;
    static constexpr std::size_t financial_status_offset = 20;
    static constexpr std::size_t round_lot_size_offset = 21;
    static_assert(round_lot_size_offset + 4 <= size);

    [[nodiscard]] std::string_view stock() const noexcept { return stock_at(stock_offset); }
    [[nodiscard]] char market_category() const noexcept { return ch(market_category_offset); }
    [[nodiscard]] char financial_status() const noexcept { return ch(financial_status_offset); }
    [[nodiscard]] std::uint32_t round_lot_size() const noexcept {
        return be<std::uint32_t>(round_lot_size_offset);
    }
};

// ---------------------------------------------------------------------------
// 4.2.2 Stock Trading Action
// ---------------------------------------------------------------------------
struct StockTradingActionMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'H';
    static constexpr std::size_t size = 25;
    static constexpr std::size_t stock_offset = 11;
    static constexpr std::size_t trading_state_offset = 19;
    static_assert(trading_state_offset < size);

    [[nodiscard]] std::string_view stock() const noexcept { return stock_at(stock_offset); }
    [[nodiscard]] char trading_state() const noexcept { return ch(trading_state_offset); }
};

// ---------------------------------------------------------------------------
// 4.3.1 Add Order - No MPID Attribution
// ---------------------------------------------------------------------------
struct AddOrderMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'A';
    static constexpr std::size_t size = 36;
    static constexpr std::size_t order_ref_offset = 11;
    static constexpr std::size_t side_offset = 19;
    static constexpr std::size_t shares_offset = 20;
    static constexpr std::size_t stock_offset = 24;
    static constexpr std::size_t price_offset = 32;
    static_assert(price_offset + 4 == size);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(order_ref_offset); }
    [[nodiscard]] std::optional<core::Side> side() const noexcept { return parse_side(buf[side_offset]); }
    [[nodiscard]] core::Quantity shares() const noexcept { return shares_at(shares_offset); }
    [[nodiscard]] std::string_view stock() const noexcept { return stock_at(stock_offset); }
    [[nodiscard]] core::Price price() const noexcept { return price_at(price_offset); }
};

// ---------------------------------------------------------------------------
// 4.3.2 Add Order with MPID Attribution
// Identical to 'A' for bytes [0, 36), plus a 4-byte attribution. Slices to AddOrderMessage,
// so the book can treat 'A' and 'F' through one add path.
// ---------------------------------------------------------------------------
struct AddOrderMpidMessage : AddOrderMessage {
    using AddOrderMessage::AddOrderMessage;
    static constexpr char tag = 'F';
    static constexpr std::size_t size = 40;
    static constexpr std::size_t attribution_offset = 36;
    static_assert(attribution_offset + 4 == size);

    [[nodiscard]] std::string_view attribution() const noexcept {
        return {reinterpret_cast<const char*>(buf.data() + attribution_offset), 4};
    }
};

// ---------------------------------------------------------------------------
// 4.4.1 Order Executed
// ---------------------------------------------------------------------------
struct OrderExecutedMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'E';
    static constexpr std::size_t size = 31;
    static constexpr std::size_t order_ref_offset = 11;
    static constexpr std::size_t executed_shares_offset = 19;
    static constexpr std::size_t match_number_offset = 23;
    static_assert(match_number_offset + 8 == size);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(order_ref_offset); }
    [[nodiscard]] core::Quantity executed_shares() const noexcept {
        return shares_at(executed_shares_offset);
    }
    [[nodiscard]] std::uint64_t match_number() const noexcept {
        return be<std::uint64_t>(match_number_offset);
    }
};

// ---------------------------------------------------------------------------
// 4.4.2 Order Executed With Price
// ---------------------------------------------------------------------------
struct OrderExecutedWithPriceMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'C';
    static constexpr std::size_t size = 36;
    static constexpr std::size_t order_ref_offset = 11;
    static constexpr std::size_t executed_shares_offset = 19;
    static constexpr std::size_t match_number_offset = 23;
    static constexpr std::size_t printable_offset = 31;
    static constexpr std::size_t execution_price_offset = 32;
    static_assert(execution_price_offset + 4 == size);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(order_ref_offset); }
    [[nodiscard]] core::Quantity executed_shares() const noexcept {
        return shares_at(executed_shares_offset);
    }
    [[nodiscard]] std::uint64_t match_number() const noexcept {
        return be<std::uint64_t>(match_number_offset);
    }
    [[nodiscard]] char printable() const noexcept { return ch(printable_offset); }
    /// @note Price the trade printed at; the resting order stays at its own price level.
    [[nodiscard]] core::Price execution_price() const noexcept {
        return price_at(execution_price_offset);
    }
};

// ---------------------------------------------------------------------------
// 4.4.3 Order Cancel
// ---------------------------------------------------------------------------
struct OrderCancelMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'X';
    static constexpr std::size_t size = 23;
    static constexpr std::size_t order_ref_offset = 11;
    static constexpr std::size_t canceled_shares_offset = 19;
    static_assert(canceled_shares_offset + 4 == size);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(order_ref_offset); }
    /// @note Shares REMOVED from the order, not its new size. Queue priority is preserved.
    [[nodiscard]] core::Quantity canceled_shares() const noexcept {
        return shares_at(canceled_shares_offset);
    }
};

// ---------------------------------------------------------------------------
// 4.4.4 Order Delete
// ---------------------------------------------------------------------------
struct OrderDeleteMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'D';
    static constexpr std::size_t size = 19;
    static constexpr std::size_t order_ref_offset = 11;
    static_assert(order_ref_offset + 8 == size);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(order_ref_offset); }
};

// ---------------------------------------------------------------------------
// 4.4.5 Order Replace
// ---------------------------------------------------------------------------
struct OrderReplaceMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'U';
    static constexpr std::size_t size = 35;
    static constexpr std::size_t original_order_ref_offset = 11;
    static constexpr std::size_t new_order_ref_offset = 19;
    static constexpr std::size_t shares_offset = 27;
    static constexpr std::size_t price_offset = 31;
    static_assert(price_offset + 4 == size);

    [[nodiscard]] core::OrderId original_order_id() const noexcept {
        return order_ref_at(original_order_ref_offset);
    }
    [[nodiscard]] core::OrderId new_order_id() const noexcept {
        return order_ref_at(new_order_ref_offset);
    }
    /// @note New total size of the replacement order; it loses queue priority.
    [[nodiscard]] core::Quantity new_shares() const noexcept { return shares_at(shares_offset); }
    [[nodiscard]] core::Price price() const noexcept { return price_at(price_offset); }
};

// ---------------------------------------------------------------------------
// 4.5.1 Trade (Non-Cross)
// ---------------------------------------------------------------------------
struct TradeMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char tag = 'P';
    static constexpr std::size_t size = 44;
    static constexpr std::size_t order_ref_offset = 11;
    static constexpr std::size_t side_offset = 19;
    static constexpr std::size_t shares_offset = 20;
    static constexpr std::size_t stock_offset = 24;
    static constexpr std::size_t price_offset = 32;
    static constexpr std::size_t match_number_offset = 36;
    static_assert(match_number_offset + 8 == size);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(order_ref_offset); }
    [[nodiscard]] std::optional<core::Side> side() const noexcept { return parse_side(buf[side_offset]); }
    [[nodiscard]] core::Quantity shares() const noexcept { return shares_at(shares_offset); }
    [[nodiscard]] std::string_view stock() const noexcept { return stock_at(stock_offset); }
    [[nodiscard]] core::Price price() const noexcept { return price_at(price_offset); }
    [[nodiscard]] std::uint64_t match_number() const noexcept {
        return be<std::uint64_t>(match_number_offset);
    }
};

// ---------------------------------------------------------------------------
// Keep the table and the structs from drifting apart.
// ---------------------------------------------------------------------------
template <typename Msg>
inline constexpr bool size_matches_table = message_wire_size(Msg::tag) == Msg::size;


static_assert(ItchMessage<SystemEventMessage>);
static_assert(ItchMessage<StockDirectoryMessage>);
static_assert(ItchMessage<StockTradingActionMessage>);
static_assert(ItchMessage<AddOrderMessage>);
static_assert(ItchMessage<AddOrderMpidMessage>);
static_assert(ItchMessage<OrderExecutedMessage>);
static_assert(ItchMessage<OrderExecutedWithPriceMessage>);
static_assert(ItchMessage<OrderCancelMessage>);
static_assert(ItchMessage<OrderDeleteMessage>);
static_assert(ItchMessage<OrderReplaceMessage>);
static_assert(ItchMessage<TradeMessage>);

}  // namespace lobster::marketdata
