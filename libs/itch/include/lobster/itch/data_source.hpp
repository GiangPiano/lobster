#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>

#include "lobster/core/types.hpp"
namespace lobster::itch {

template <typename S>
concept DataSource = requires(S s, std::span<const std::byte>& out, core::TimestampNs& ts) {
    { s.next_frame(out, ts) } noexcept -> std::same_as<bool>;
};

enum class EndReason : std::uint8_t {
    NONE,
    END_OF_INPUT,
    TRUNCATED_LENGTH,
    TRUNCATED_BODY,
    ZERO_LENGTH,
    SHORT_FRAME
};

class FileSource {
public:
    bool next(std::span<const std::byte>& frame, core::TimestampNs& ts) = delete;
};


class PcapSource {
public:
    bool next(std::span<const std::byte>& frame, core::TimestampNs& ts) = delete;
};
}  // namespace lobster::itch
