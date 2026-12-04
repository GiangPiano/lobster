#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "lobster/core/big_endian.hpp"
#include "lobster/core/types.hpp"
#include "lobster/itch/data_source.hpp"
#include "lobster/itch/messages.hpp"

namespace lobster::itch {

class SpanSource {
public:
    explicit SpanSource(std::span<const std::byte> bytes,
                        std::optional<core::StockLocate> filtering_stock_locate = std::nullopt) noexcept
        : remaining_{bytes}
        , filtering_stock_locate_{filtering_stock_locate} {};

    [[nodiscard]] bool next_frame(std::span<const std::byte>& out, core::TimestampNs& ts) noexcept {
        while (!finished()) {
            const auto frame = pop_frame();
            const MessageView view{frame};

            if (is_filtered_out(view)) {
                ++frames_skipped_;
                continue;
            }

            ++frames_count_;
            ts = view.timestamp();
            out = frame;

            return true;
        }

        return false;
    };

    [[nodiscard]] std::uint64_t frames() const noexcept { return frames_count_; }
    [[nodiscard]] std::uint64_t skipped() const noexcept { return frames_skipped_; }
    [[nodiscard]] EndReason end_reason() const noexcept { return end_; }
    [[nodiscard]] bool ok() const noexcept {
        return end_ == EndReason::NONE || end_ == EndReason::END_OF_INPUT;
    }

private:
    // All messages are prefixed with a 2-byte integer indicating the length of that frame (message)
    [[nodiscard]] std::uint16_t get_frame_length() const noexcept {
        return core::load_big_endian<std::uint16_t>(remaining_.data());
    }

    [[nodiscard]] bool is_filtered_out(const MessageView& view) const noexcept {
        return filtering_stock_locate_ && view.message_type() != 'S' && view.stock_locate() != *filtering_stock_locate_;
    }

    [[nodiscard]] EndReason check_end() const noexcept {
        if (remaining_.empty())                          return EndReason::END_OF_INPUT;
        if (remaining_.size() < itch::PREFIX_SIZE)       return EndReason::TRUNCATED_LENGTH;
        const std::size_t len = get_frame_length();
        if (len == 0)                                    return EndReason::ZERO_LENGTH;
        if (remaining_.size() - itch::PREFIX_SIZE < len) return EndReason::TRUNCATED_BODY;
        if (len < itch::HEADER_SIZE)                     return EndReason::SHORT_FRAME;

        return EndReason::NONE;
    }

    // True once no more frames can be read. Latches the reason in end_ and drops the leftover bytes.
    [[nodiscard]] bool finished() noexcept {
        if (end_ == EndReason::NONE) end_ = check_end();
        if (end_ == EndReason::NONE) return false;
        remaining_ = {};
        return true;
    }

    // Slice off the next frame and advance. Only call after finished() returned false.
    [[nodiscard]] std::span<const std::byte> pop_frame() noexcept {
        const std::size_t len = get_frame_length();
        const auto frame = remaining_.subspan(itch::PREFIX_SIZE, len);
        remaining_ = remaining_.subspan(itch::PREFIX_SIZE + len);
        return frame;
    }

    std::span<const std::byte> remaining_;
    std::optional<core::StockLocate> filtering_stock_locate_;
    std::uint64_t frames_count_{0};
    std::uint64_t frames_skipped_{0};
    EndReason end_{EndReason::NONE};
};

static_assert(DataSource<SpanSource>); 
} // namespace lobster::itch
