#pragma once

#include <cstdint>
#include <string_view>

namespace lobster::core {

enum class FileError : std::uint8_t {
    OPEN_FAILED,
    STAT_FAILED,
    NOT_REGULAR_FILE,
    MMAP_FAILED,
    EMPTY_FILE,
};

[[nodiscard]] constexpr std::string_view to_string(FileError e) noexcept {
    switch (e) {
        case FileError::OPEN_FAILED:      return "open failed";
        case FileError::STAT_FAILED:      return "fstat failed";
        case FileError::NOT_REGULAR_FILE: return "not a regular file";
        case FileError::MMAP_FAILED:      return "mmap failed";
        case FileError::EMPTY_FILE:       return "file is empty";
    }
    return "unknown file error";
}

}  // namespace lobster::core
