#pragma once

#include <array>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

#include "lobster/itch/messages.hpp"

namespace lobster::itch {

namespace detail {

class BufferWriter {
public:
    explicit constexpr BufferWriter(std::span<char> buf) noexcept
        : begin_{buf.data()}, cur_{buf.data()}, end_{buf.data() + buf.size()} {}

    void put(char c) noexcept {
        if (cur_ < end_) *cur_++ = c;
    }

    void put(std::string_view sv) noexcept {
        const auto avail = static_cast<std::size_t>(end_ - cur_);
        const auto n     = sv.size() < avail ? sv.size() : avail;
        if (n > 0) {
            std::memcpy(cur_, sv.data(), n);
            cur_ += n;
        }
    }

    template <std::integral T>
    void put_int(T val) noexcept {
        const auto [ptr, ec] = std::to_chars(cur_, end_, val);
        if (ec == std::errc{}) {
            cur_ = ptr;
        }
    }

    [[nodiscard]] std::string_view view() const noexcept {
        return {begin_, static_cast<std::size_t>(cur_ - begin_)};
    }

private:
    char* begin_;
    char* cur_;
    char* end_;
};

inline void format_header(BufferWriter& w, const MessageView& m) noexcept {
    w.put('[');
    w.put(m.message_type());
    w.put("] locate=");
    w.put_int(m.stock_locate().value());
    w.put(" ts=");
    w.put_int(m.timestamp().value());
}

inline void format_fields(BufferWriter& w, const SystemEventMessage& m) noexcept {
    w.put(" event=");
    w.put(m.event_code());
}

inline void format_fields(BufferWriter& w, const StockDirectoryMessage& m) noexcept {
    w.put(" stock=");
    w.put(m.stock());
    w.put(" lot=");
    w.put_int(m.round_lot_size());
}

inline void format_fields(BufferWriter& w, const StockTradingActionMessage& m) noexcept {
    w.put(" stock=");
    w.put(m.stock());
    w.put(" state=");
    w.put(m.trading_state());
}

inline void format_fields(BufferWriter& w, const AddOrderMessage& m) noexcept {
    const char side = m.side() ? (*m.side() == core::Side::Buy ? 'B' : 'S') : '?';
    w.put(" id=");
    w.put_int(m.order_id().value());
    w.put(" side=");
    w.put(side);
    w.put(" shares=");
    w.put_int(m.shares().value());
    w.put(" stock=");
    w.put(m.stock());
    w.put(" price=");
    w.put_int(m.price().value());
}

inline void format_fields(BufferWriter& w, const AddOrderMpidMessage& m) noexcept {
    format_fields(w, static_cast<const AddOrderMessage&>(m));
    w.put(" mpid=");
    w.put(m.attribution());
}

inline void format_fields(BufferWriter& w, const OrderExecutedMessage& m) noexcept {
    w.put(" id=");
    w.put_int(m.order_id().value());
    w.put(" exec_shares=");
    w.put_int(m.executed_shares().value());
    w.put(" match=");
    w.put_int(m.match_number());
}

inline void format_fields(BufferWriter& w, const OrderExecutedWithPriceMessage& m) noexcept {
    w.put(" id=");
    w.put_int(m.order_id().value());
    w.put(" exec_shares=");
    w.put_int(m.executed_shares().value());
    w.put(" match=");
    w.put_int(m.match_number());
    w.put(" printable=");
    w.put(m.printable());
    w.put(" exec_price=");
    w.put_int(m.execution_price().value());
}

inline void format_fields(BufferWriter& w, const OrderCancelMessage& m) noexcept {
    w.put(" id=");
    w.put_int(m.order_id().value());
    w.put(" cancel_shares=");
    w.put_int(m.canceled_shares().value());
}

inline void format_fields(BufferWriter& w, const OrderDeleteMessage& m) noexcept {
    w.put(" id=");
    w.put_int(m.order_id().value());
}

inline void format_fields(BufferWriter& w, const OrderReplaceMessage& m) noexcept {
    w.put(" orig_id=");
    w.put_int(m.original_order_id().value());
    w.put(" new_id=");
    w.put_int(m.new_order_id().value());
    w.put(" shares=");
    w.put_int(m.new_shares().value());
    w.put(" price=");
    w.put_int(m.price().value());
}

inline void format_fields(BufferWriter& w, const TradeMessage& m) noexcept {
    const char side = m.side() ? (*m.side() == core::Side::Buy ? 'B' : 'S') : '?';
    w.put(" id=");
    w.put_int(m.order_id().value());
    w.put(" side=");
    w.put(side);
    w.put(" shares=");
    w.put_int(m.shares().value());
    w.put(" stock=");
    w.put(m.stock());
    w.put(" price=");
    w.put_int(m.price().value());
    w.put(" match=");
    w.put_int(m.match_number());
}

// Fallback for base MessageView or any message type without a dedicated overload
inline void format_fields(BufferWriter&, const MessageView&) noexcept {}

}  // namespace detail

template <typename T>
concept AnyItchMessage = std::derived_from<T, MessageView>;

// 1. Zero-allocation writer into caller-supplied buffer (strictly noexcept, -fno-exceptions safe)
template <AnyItchMessage Msg>
[[nodiscard]] inline std::string_view to_string_into(std::span<char> buf,
                                                     const Msg& msg) noexcept {
    detail::BufferWriter w{buf};
    detail::format_header(w, msg);
    detail::format_fields(w, msg);
    return w.view();
}

// 2. Generic raw-frame formatter (validates tag + wire length before formatting)
[[nodiscard]] inline std::string_view frame_to_string_into(
    std::span<char> buf, std::span<const std::byte> frame) noexcept {
    if (frame.size() < HEADER_SIZE) return "INVALID_SHORT_FRAME";

    auto fmt = [&]<typename Msg>() noexcept -> std::string_view {
        const auto m = view_as<Msg>(frame);
        if (!m) return "INVALID_FRAME_LENGTH";
        return to_string_into(buf, *m);
    };

    switch (static_cast<char>(frame[0])) {
        case SystemEventMessage::tag:            return fmt.template operator()<SystemEventMessage>();
        case StockDirectoryMessage::tag:         return fmt.template operator()<StockDirectoryMessage>();
        case StockTradingActionMessage::tag:     return fmt.template operator()<StockTradingActionMessage>();
        case AddOrderMessage::tag:               return fmt.template operator()<AddOrderMessage>();
        case AddOrderMpidMessage::tag:           return fmt.template operator()<AddOrderMpidMessage>();
        case OrderExecutedMessage::tag:          return fmt.template operator()<OrderExecutedMessage>();
        case OrderExecutedWithPriceMessage::tag: return fmt.template operator()<OrderExecutedWithPriceMessage>();
        case OrderCancelMessage::tag:            return fmt.template operator()<OrderCancelMessage>();
        case OrderDeleteMessage::tag:            return fmt.template operator()<OrderDeleteMessage>();
        case OrderReplaceMessage::tag:           return fmt.template operator()<OrderReplaceMessage>();
        case TradeMessage::tag:                  return fmt.template operator()<TradeMessage>();
        default:                                 return to_string_into(buf, MessageView{frame});
    }
}

// 3. Convenience std::string overloads (for tests / CLI output)
template <AnyItchMessage Msg>
[[nodiscard]] inline std::string to_string(const Msg& msg) {
    std::array<char, 256> tmp{};
    return std::string{to_string_into(tmp, msg)};
}

[[nodiscard]] inline std::string frame_to_string(std::span<const std::byte> frame) {
    std::array<char, 256> tmp{};
    return std::string{frame_to_string_into(tmp, frame)};
}

}  // namespace lobster::itch

