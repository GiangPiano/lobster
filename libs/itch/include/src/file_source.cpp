#include <sys/fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <lobster/itch/file_source.hpp>
#include <optional>
#include <span>

#include "lobster/core/error.hpp"
#include "lobster/core/types.hpp"
namespace lobster::itch {

std::expected<FileSource, core::FileError> FileSource::open(
    const std::filesystem::path& path,
    std::optional<core::StockLocate> filtering_stock_locate) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return std::unexpected{core::FileError::OPEN_FAILED};
    }

    struct stat st{};
    if (::fstat(fd, &st) < 0) {
        ::close(fd);
        return std::unexpected{core::FileError::STAT_FAILED};
    }

    if (!S_ISREG(st.st_mode)) {
        ::close(fd);
        return std::unexpected{core::FileError::NOT_REGULAR_FILE};
    }

    const auto size = static_cast<std::size_t>(st.st_size);
    if (size == 0) {
        ::close(fd);
        return std::unexpected{core::FileError::EMPTY_FILE};
    }

    void* mapped = ::mmap(nullptr, size, PROT_READ, MAP_SHARED, fd, 0);
    ::close(fd);

    if (mapped == MAP_FAILED) {
        return std::unexpected{core::FileError::MMAP_FAILED};
    }

    return FileSource(static_cast<std::byte*>(mapped), size, filtering_stock_locate);
}


[[nodiscard]] bool FileSource::next_frame(std::span<const std::byte>& out,
                                          core::TimestampNs& ts) noexcept {
    return source_.next_frame(out, ts);
}

FileSource::FileSource(FileSource&& other) noexcept
    : bytes_{other.bytes_}
    , size_{other.size_}
    , source_{std::move(other.source_)} {
    other.bytes_ = nullptr;
    other.size_  = 0;
}

FileSource& FileSource::operator=(FileSource&& other) noexcept {
    if (this != &other) {
        if (bytes_ != nullptr) {
            ::munmap(bytes_, size_);
        }
        bytes_       = other.bytes_;
        size_        = other.size_;
        source_      = std::move(other.source_);
        other.bytes_ = nullptr;
        other.size_  = 0;
    }
    return *this;
}

FileSource::~FileSource() noexcept {
    if (bytes_ != nullptr) {
        ::munmap(bytes_, size_);
    }
}

}  // namespace lobster::itch
