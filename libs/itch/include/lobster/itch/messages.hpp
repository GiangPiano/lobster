#pragma once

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

/// Size of the header shared by every ITCH message: tag, locate, tracking, timestamp.
inline constexpr std::size_t kHeaderSize = 11;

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
    [[nodiscard]] std::uint16_t stock_locate() const noexcept {
        return core::load_big_endian<std::uint16_t>(buf.data() + 1);
    }
    [[nodiscard]] std::uint16_t tracking_number() const noexcept {
        return core::load_big_endian<std::uint16_t>(buf.data() + 3);
    }
    [[nodiscard]] core::Timestamp_ns timestamp() const noexcept {
        return core::Timestamp_ns{core::load_big_endian<std::uint64_t, 6>(buf.data() + 5)};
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

/**
 * @brief Construct a typed view if and only if the frame has the right type tag and exact size.
 * @tparam Msg a message view type with static kTag and kSize
 * @return the view, or std::nullopt for a wrong tag or a truncated / oversized frame
 */
template <typename Msg>
[[nodiscard]] inline std::optional<Msg> view_as(std::span<const std::byte> frame) noexcept {
    if (frame.size() != Msg::kSize) return std::nullopt;
    if (static_cast<char>(frame[0]) != Msg::kTag) return std::nullopt;
    return Msg{frame};
}

// ---------------------------------------------------------------------------
// 4.1 System Event
// ---------------------------------------------------------------------------
struct SystemEventMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'S';
    static constexpr std::size_t kSize = 12;
    static constexpr std::size_t kEventCode = 11;
    static_assert(kEventCode + 1 == kSize);

    [[nodiscard]] char event_code() const noexcept { return ch(kEventCode); }
};

// ---------------------------------------------------------------------------
// 4.2.1 Stock Directory
// ---------------------------------------------------------------------------
struct StockDirectoryMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'R';
    static constexpr std::size_t kSize = 39;
    static constexpr std::size_t kStock = 11;
    static constexpr std::size_t kMarketCategory = 19;
    static constexpr std::size_t kFinancialStatus = 20;
    static constexpr std::size_t kRoundLotSize = 21;
    static_assert(kRoundLotSize + 4 <= kSize);

    [[nodiscard]] std::string_view stock() const noexcept { return stock_at(kStock); }
    [[nodiscard]] char market_category() const noexcept { return ch(kMarketCategory); }
    [[nodiscard]] char financial_status() const noexcept { return ch(kFinancialStatus); }
    [[nodiscard]] std::uint32_t round_lot_size() const noexcept {
        return be<std::uint32_t>(kRoundLotSize);
    }
};

// ---------------------------------------------------------------------------
// 4.2.2 Stock Trading Action
// ---------------------------------------------------------------------------
struct StockTradingActionMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'H';
    static constexpr std::size_t kSize = 25;
    static constexpr std::size_t kStock = 11;
    static constexpr std::size_t kTradingState = 19;
    static_assert(kTradingState < kSize);

    [[nodiscard]] std::string_view stock() const noexcept { return stock_at(kStock); }
    [[nodiscard]] char trading_state() const noexcept { return ch(kTradingState); }
};

// ---------------------------------------------------------------------------
// 4.3.1 Add Order - No MPID Attribution
// ---------------------------------------------------------------------------
struct AddOrderMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'A';
    static constexpr std::size_t kSize = 36;
    static constexpr std::size_t kOrderRef = 11;
    static constexpr std::size_t kSide = 19;
    static constexpr std::size_t kShares = 20;
    static constexpr std::size_t kStock = 24;
    static constexpr std::size_t kPrice = 32;
    static_assert(kPrice + 4 == kSize);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(kOrderRef); }
    [[nodiscard]] std::optional<core::Side> side() const noexcept { return parse_side(buf[kSide]); }
    [[nodiscard]] core::Quantity shares() const noexcept { return shares_at(kShares); }
    [[nodiscard]] std::string_view stock() const noexcept { return stock_at(kStock); }
    [[nodiscard]] core::Price price() const noexcept { return price_at(kPrice); }
};

// ---------------------------------------------------------------------------
// 4.3.2 Add Order with MPID Attribution
// Identical to 'A' for bytes [0, 36), plus a 4-byte attribution. Slices to AddOrderMessage,
// so the book can treat 'A' and 'F' through one add path.
// ---------------------------------------------------------------------------
struct AddOrderMpidMessage : AddOrderMessage {
    using AddOrderMessage::AddOrderMessage;
    static constexpr char kTag = 'F';
    static constexpr std::size_t kSize = 40;
    static constexpr std::size_t kAttribution = 36;
    static_assert(kAttribution + 4 == kSize);

    [[nodiscard]] std::string_view attribution() const noexcept {
        return {reinterpret_cast<const char*>(buf.data() + kAttribution), 4};
    }
};

// ---------------------------------------------------------------------------
// 4.4.1 Order Executed
// ---------------------------------------------------------------------------
struct OrderExecutedMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'E';
    static constexpr std::size_t kSize = 31;
    static constexpr std::size_t kOrderRef = 11;
    static constexpr std::size_t kExecutedShares = 19;
    static constexpr std::size_t kMatchNumber = 23;
    static_assert(kMatchNumber + 8 == kSize);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(kOrderRef); }
    [[nodiscard]] core::Quantity executed_shares() const noexcept {
        return shares_at(kExecutedShares);
    }
    [[nodiscard]] std::uint64_t match_number() const noexcept {
        return be<std::uint64_t>(kMatchNumber);
    }
};

// ---------------------------------------------------------------------------
// 4.4.2 Order Executed With Price
// ---------------------------------------------------------------------------
struct OrderExecutedWithPriceMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'C';
    static constexpr std::size_t kSize = 36;
    static constexpr std::size_t kOrderRef = 11;
    static constexpr std::size_t kExecutedShares = 19;
    static constexpr std::size_t kMatchNumber = 23;
    static constexpr std::size_t kPrintable = 31;
    static constexpr std::size_t kExecutionPrice = 32;
    static_assert(kExecutionPrice + 4 == kSize);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(kOrderRef); }
    [[nodiscard]] core::Quantity executed_shares() const noexcept {
        return shares_at(kExecutedShares);
    }
    [[nodiscard]] std::uint64_t match_number() const noexcept {
        return be<std::uint64_t>(kMatchNumber);
    }
    [[nodiscard]] char printable() const noexcept { return ch(kPrintable); }
    /// @note Price the trade printed at; the resting order stays at its own price level.
    [[nodiscard]] core::Price execution_price() const noexcept {
        return price_at(kExecutionPrice);
    }
};

// ---------------------------------------------------------------------------
// 4.4.3 Order Cancel
// ---------------------------------------------------------------------------
struct OrderCancelMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'X';
    static constexpr std::size_t kSize = 23;
    static constexpr std::size_t kOrderRef = 11;
    static constexpr std::size_t kCanceledShares = 19;
    static_assert(kCanceledShares + 4 == kSize);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(kOrderRef); }
    /// @note Shares REMOVED from the order, not its new size. Queue priority is preserved.
    [[nodiscard]] core::Quantity canceled_shares() const noexcept {
        return shares_at(kCanceledShares);
    }
};

// ---------------------------------------------------------------------------
// 4.4.4 Order Delete
// ---------------------------------------------------------------------------
struct OrderDeleteMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'D';
    static constexpr std::size_t kSize = 19;
    static constexpr std::size_t kOrderRef = 11;
    static_assert(kOrderRef + 8 == kSize);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(kOrderRef); }
};

// ---------------------------------------------------------------------------
// 4.4.5 Order Replace
// ---------------------------------------------------------------------------
struct OrderReplaceMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'U';
    static constexpr std::size_t kSize = 35;
    static constexpr std::size_t kOriginalOrderRef = 11;
    static constexpr std::size_t kNewOrderRef = 19;
    static constexpr std::size_t kShares = 27;
    static constexpr std::size_t kPrice = 31;
    static_assert(kPrice + 4 == kSize);

    [[nodiscard]] core::OrderId original_order_id() const noexcept {
        return order_ref_at(kOriginalOrderRef);
    }
    [[nodiscard]] core::OrderId new_order_id() const noexcept {
        return order_ref_at(kNewOrderRef);
    }
    /// @note New total size of the replacement order; it loses queue priority.
    [[nodiscard]] core::Quantity new_shares() const noexcept { return shares_at(kShares); }
    [[nodiscard]] core::Price price() const noexcept { return price_at(kPrice); }
};

// ---------------------------------------------------------------------------
// 4.5.1 Trade (Non-Cross)
// ---------------------------------------------------------------------------
struct TradeMessage : MessageView {
    using MessageView::MessageView;
    static constexpr char kTag = 'P';
    static constexpr std::size_t kSize = 44;
    static constexpr std::size_t kOrderRef = 11;
    static constexpr std::size_t kSide = 19;
    static constexpr std::size_t kShares = 20;
    static constexpr std::size_t kStock = 24;
    static constexpr std::size_t kPrice = 32;
    static constexpr std::size_t kMatchNumber = 36;
    static_assert(kMatchNumber + 8 == kSize);

    [[nodiscard]] core::OrderId order_id() const noexcept { return order_ref_at(kOrderRef); }
    [[nodiscard]] std::optional<core::Side> side() const noexcept { return parse_side(buf[kSide]); }
    [[nodiscard]] core::Quantity shares() const noexcept { return shares_at(kShares); }
    [[nodiscard]] std::string_view stock() const noexcept { return stock_at(kStock); }
    [[nodiscard]] core::Price price() const noexcept { return price_at(kPrice); }
    [[nodiscard]] std::uint64_t match_number() const noexcept {
        return be<std::uint64_t>(kMatchNumber);
    }
};

// ---------------------------------------------------------------------------
// Keep the table and the structs from drifting apart.
// ---------------------------------------------------------------------------
template <typename Msg>
inline constexpr bool kSizeMatchesTable = message_wire_size(Msg::kTag) == Msg::kSize;

static_assert(kSizeMatchesTable<SystemEventMessage>);
static_assert(kSizeMatchesTable<StockDirectoryMessage>);
static_assert(kSizeMatchesTable<StockTradingActionMessage>);
static_assert(kSizeMatchesTable<AddOrderMessage>);
static_assert(kSizeMatchesTable<AddOrderMpidMessage>);
static_assert(kSizeMatchesTable<OrderExecutedMessage>);
static_assert(kSizeMatchesTable<OrderExecutedWithPriceMessage>);
static_assert(kSizeMatchesTable<OrderCancelMessage>);
static_assert(kSizeMatchesTable<OrderDeleteMessage>);
static_assert(kSizeMatchesTable<OrderReplaceMessage>);
static_assert(kSizeMatchesTable<TradeMessage>);

}  // namespace lobster::marketdata
