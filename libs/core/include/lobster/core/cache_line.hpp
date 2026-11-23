#pragma once

#include <cstddef>
namespace lobster::core {

/*
 * CPU cores do not read or write individual bytes directly to/from RAM. Instead, hardware caches
 * load, store, and track ownership of memory in fixed-size blocks called cache lines:
 * - x86-64 (Intel/AMD) & standard Linux ARM: 64 bytes
 * - Apple Silicon: 128 bytes
 * */

#if defined(__APPLE__) && defined(__aarch64__)
inline constexpr std::size_t kCacheLine = 128;
#else
inline constexpr std::size_t kCacheLine = 64;
#endif


template <typename T>
struct alignas(kCacheLine) CachePadded {
    T value{};
};

}  // namespace lobster::core
