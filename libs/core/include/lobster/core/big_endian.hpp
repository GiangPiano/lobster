#pragma once

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstring>
namespace lobster::core {

// NASDAQ ITCH 5.0 / OUCH 4.2: All integer fields—`Stock Locate` (2B), `Timestamp` (6B), `Order
// Reference Number` (8B), `Shares` (4B), and `Price` (4B)—are big-endian.

template <std::unsigned_integral T>
[[nodiscard]] constexpr T load_big_endian(const std::byte* bytes, std::size_t length = sizeof(T)) noexcept {
    std::size_t offset = sizeof(T) - length;
    std::array<std::byte, sizeof(T)> buf{};
    std::memcpy(buf.data() + offset, bytes, length);

    const auto value = std::bit_cast<T>(buf);
    if constexpr (std::endian::native == std::endian::little) return std::byteswap(value);
    return value;
}

template <std::unsigned_integral T>
inline void store_big_endian(std::byte* out, T value) noexcept {
    if constexpr (std::endian::native == std::endian::little) value = std::byteswap(value);
    std::memcpy(out, &value, sizeof(T));
}

}  // namespace lobster::core
