#pragma once

#include <sys/fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>

#include "lobster/core/error.hpp"
#include "lobster/core/types.hpp"
#include "lobster/itch/data_source.hpp"
#include "lobster/itch/span_source.hpp"

namespace lobster::itch {

// Read a file into byte stream, then forward it to a {@code SpanSource}
// Separating implementation file to avoid heavy syscall includes
class FileSource {
public:
    static std::expected<FileSource, core::FileError> open(
        const std::filesystem::path& path,
        std::optional<core::StockLocate> filtering_stock_locate = std::nullopt) noexcept;

    [[nodiscard]] bool next_frame(std::span<const std::byte>& out, core::TimestampNs& ts) noexcept;

    FileSource()                             = delete;
    FileSource(const FileSource&)            = delete;
    FileSource& operator=(const FileSource&) = delete;
    FileSource(FileSource&&) noexcept;
    FileSource& operator=(FileSource&&) noexcept;
    ~FileSource() noexcept;

private:
    FileSource(std::byte* bytes,
               std::size_t size,
               std::optional<core::StockLocate> filtering_stock_locate) noexcept
        : bytes_{bytes}
        , size_{size}
        , source_{std::span<const std::byte>{bytes, size}, filtering_stock_locate} {};

    std::byte* bytes_;  // address of the file, returned by mmap
    std::size_t size_;
    SpanSource source_;
};

static_assert(DataSource<FileSource>);

}  // namespace lobster::itch
