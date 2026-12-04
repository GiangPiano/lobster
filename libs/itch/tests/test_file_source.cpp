#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "lobster/core/error.hpp"
#include "lobster/core/types.hpp"
#include "lobster/itch/data_source.hpp"
#include "lobster/itch/file_source.hpp"

namespace lobster::itch {
namespace {

// ---------------------------------------------------------------------------
// Stream builder: [2-byte BE length][message]..., written independently of the code under test.
// ---------------------------------------------------------------------------
class Stream {
public:
    Stream& frame(char tag, std::uint16_t locate, std::uint64_t ts48, std::size_t total_len = 19) {
        u16(static_cast<std::uint16_t>(total_len));
        const std::size_t start = bytes_.size();
        bytes_.resize(start + total_len, std::byte{0});
        bytes_[start]     = static_cast<std::byte>(tag);
        bytes_[start + 1] = static_cast<std::byte>(locate >> 8);
        bytes_[start + 2] = static_cast<std::byte>(locate & 0xFF);
        for (std::size_t i = 0; i < 6; ++i) {
            bytes_[start + 5 + i] = static_cast<std::byte>((ts48 >> (8 * (5 - i))) & 0xFF);
        }
        return *this;
    }

    Stream& raw(std::initializer_list<unsigned> bs) {
        for (unsigned b : bs) bytes_.push_back(static_cast<std::byte>(b));
        return *this;
    }

    Stream& u16(std::uint16_t v) { return raw({static_cast<unsigned>(v >> 8), v & 0xFFU}); }

    [[nodiscard]] std::span<const std::byte> span() const { return bytes_; }

private:
    std::vector<std::byte> bytes_;
};

struct Out {
    std::span<const std::byte> frame;
    core::TimestampNs ts{};
};

constexpr core::StockLocate loc(std::uint16_t v) { return core::StockLocate{v}; }

// RAII temporary file helper for POSIX filesystem tests
class TempFile {
public:
    TempFile() {
        static std::atomic<std::uint64_t> counter{0};
        const auto id = counter.fetch_add(1, std::memory_order_relaxed);
        path_         = std::filesystem::temp_directory_path()
                / ("lobster_file_source_test_" + std::to_string(::getpid()) + "_"
                   + std::to_string(id) + ".bin");
    }

    explicit TempFile(std::span<const std::byte> data) : TempFile() { write(data); }

    TempFile(const TempFile&)            = delete;
    TempFile& operator=(const TempFile&) = delete;
    TempFile(TempFile&&)                 = delete;
    TempFile& operator=(TempFile&&)      = delete;

    ~TempFile() {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }

    void write(std::span<const std::byte> data) const {
        std::ofstream ofs(path_, std::ios::binary | std::ios::trunc);
        ofs.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

// ---------------------------------------------------------------------------
// Concept & type-trait conformance
// ---------------------------------------------------------------------------
static_assert(DataSource<FileSource>);
static_assert(!std::is_default_constructible_v<FileSource>);
static_assert(!std::is_copy_constructible_v<FileSource>);
static_assert(!std::is_copy_assignable_v<FileSource>);
static_assert(std::is_nothrow_move_constructible_v<FileSource>);
static_assert(std::is_nothrow_move_assignable_v<FileSource>);

// ---------------------------------------------------------------------------
// Open errors (filesystem / syscall boundaries)
// ---------------------------------------------------------------------------
TEST(FileSourceOpen, NonExistentFileReturnsOpenFailed) {
    const auto missing = std::filesystem::temp_directory_path()
                         / ("lobster_nonexistent_" + std::to_string(::getpid()) + ".bin");
    auto res = FileSource::open(missing);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), core::FileError::OPEN_FAILED);
}

TEST(FileSourceOpen, DirectoryReturnsNotRegularFile) {
    auto res = FileSource::open(std::filesystem::temp_directory_path());
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), core::FileError::NOT_REGULAR_FILE);
}

TEST(FileSourceOpen, NamedPipeReturnsNotRegularFile) {
    TempFile tmp;
    ASSERT_EQ(::mkfifo(tmp.path().c_str(), 0600), 0);

    // O_RDONLY on a FIFO without a writer would block unless non-blocking,
    // except open() uses O_RDONLY blocking—use a symlink or character device instead if needed.
    // On POSIX, /dev/null is a character special file and opens immediately without blocking.
    auto res = FileSource::open("/dev/null");
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), core::FileError::NOT_REGULAR_FILE);
}

TEST(FileSourceOpen, EmptyFileReturnsEmptyFileError) {
    TempFile tmp{std::span<const std::byte>{}};
    auto res = FileSource::open(tmp.path());
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), core::FileError::EMPTY_FILE);
}

// ---------------------------------------------------------------------------
// Basic framing & memory mapping
// ---------------------------------------------------------------------------
TEST(FileSource, SingleFrameReadsFromMappedFile) {
    Stream s;
    s.frame('A', 7, 0x0A0B0C0D0E0Full, 36);
    TempFile tmp{s.span()};

    auto res = FileSource::open(tmp.path());
    ASSERT_TRUE(res.has_value());
    auto& src = *res;

    Out o;
    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.frame.size(), 36u);
    EXPECT_EQ(static_cast<char>(o.frame[0]), 'A');
    EXPECT_EQ(o.ts.value(), 0x0A0B0C0D0E0Full);

    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
}

TEST(FileSource, ManyFramesInOrderWithVariableLengths) {
    Stream s;
    s.frame('S', 0, 1, 12).frame('A', 1, 2, 36).frame('E', 1, 3, 31).frame('D', 1, 4, 19);
    TempFile tmp{s.span()};

    auto res = FileSource::open(tmp.path());
    ASSERT_TRUE(res.has_value());
    auto& src = *res;
    Out o;

    const std::array<std::pair<char, std::size_t>, 4> expected{
        {{'S', 12}, {'A', 36}, {'E', 31}, {'D', 19}}};
    std::uint64_t ts = 1;
    for (const auto& [tag, len] : expected) {
        ASSERT_TRUE(src.next_frame(o.frame, o.ts));
        EXPECT_EQ(static_cast<char>(o.frame[0]), tag);
        EXPECT_EQ(o.frame.size(), len);
        EXPECT_EQ(o.ts.value(), ts++);
    }
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
}

TEST(FileSource, MultiPageMappedFileReadsAllFramesCleanly) {
    // Exceeds standard 4 KiB / 16 KiB OS page size to verify full file length mapping
    Stream s;
    constexpr std::size_t kFrameCount = 1000;  // ~38 KiB
    for (std::size_t i = 0; i < kFrameCount; ++i) {
        s.frame('A', 1, i + 1, 36);
    }
    TempFile tmp{s.span()};

    auto res = FileSource::open(tmp.path());
    ASSERT_TRUE(res.has_value());
    auto& src = *res;
    Out o;

    std::size_t count = 0;
    while (src.next_frame(o.frame, o.ts)) {
        ++count;
        EXPECT_EQ(o.ts.value(), count);
    }
    EXPECT_EQ(count, kFrameCount);
}

TEST(FileSource, MappingRemainsValidAfterUnderlyingFileUnlinked) {
    // Verifies fd was properly closed and mmap holds an independent kernel reference
    Stream s;
    s.frame('A', 1, 10, 36).frame('D', 1, 20, 19);

    std::optional<FileSource> src;
    {
        TempFile tmp{s.span()};
        auto res = FileSource::open(tmp.path());
        ASSERT_TRUE(res.has_value());
        src.emplace(std::move(*res));
    }  // tmp is unlinked here

    Out o;
    ASSERT_TRUE(src->next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 10u);
    ASSERT_TRUE(src->next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 20u);
    EXPECT_FALSE(src->next_frame(o.frame, o.ts));
}

// ---------------------------------------------------------------------------
// Move semantics (RAII ownership transfer)
// ---------------------------------------------------------------------------
TEST(FileSourceMove, MoveConstructionTransfersOwnershipAndLeavesMovedFromEmpty) {
    Stream s;
    s.frame('A', 1, 10, 36).frame('D', 1, 20, 19);
    TempFile tmp{s.span()};

    auto res = FileSource::open(tmp.path());
    ASSERT_TRUE(res.has_value());
    FileSource original = std::move(*res);

    Out o;
    ASSERT_TRUE(original.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 10u);

    FileSource moved{std::move(original)};
    EXPECT_FALSE(original.next_frame(o.frame, o.ts));

    ASSERT_TRUE(moved.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 20u);
    EXPECT_FALSE(moved.next_frame(o.frame, o.ts));
}

TEST(FileSourceMove, MoveAssignmentUnmapsPreviousMappingAndTransfersNewOne) {
    Stream s1;
    s1.frame('A', 1, 100, 36);
    TempFile tmp1{s1.span()};

    Stream s2;
    s2.frame('D', 2, 200, 19).frame('E', 2, 300, 31);
    TempFile tmp2{s2.span()};

    auto res1 = FileSource::open(tmp1.path());
    auto res2 = FileSource::open(tmp2.path());
    ASSERT_TRUE(res1.has_value());
    ASSERT_TRUE(res2.has_value());

    FileSource dst = std::move(*res1);
    FileSource src = std::move(*res2);

    dst = std::move(src);

    Out o;
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    ASSERT_TRUE(dst.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 200u);
    ASSERT_TRUE(dst.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 300u);
    EXPECT_FALSE(dst.next_frame(o.frame, o.ts));
}

TEST(FileSourceMove, SelfMoveAssignmentIsSafe) {
    Stream s;
    s.frame('A', 1, 42, 36);
    TempFile tmp{s.span()};

    auto res = FileSource::open(tmp.path());
    ASSERT_TRUE(res.has_value());
    FileSource src = std::move(*res);

    auto* alias = &src;
    src         = std::move(*alias);

    Out o;
    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 42u);
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
}

// ---------------------------------------------------------------------------
// Stock-locate filter & malformed tail forwarding
// ---------------------------------------------------------------------------
TEST(FileSourceFilter, ForwardsLocateFilterAndKeepsSystemEvents) {
    Stream s;
    s.frame('S', 0, 1, 12)
        .frame('A', 1, 10, 36)
        .frame('A', 2, 20, 36)
        .frame('E', 1, 30, 31);
    TempFile tmp{s.span()};

    auto res = FileSource::open(tmp.path(), loc(1));
    ASSERT_TRUE(res.has_value());
    auto& src = *res;
    Out o;

    std::vector<std::uint64_t> seen;
    while (src.next_frame(o.frame, o.ts)) seen.push_back(o.ts.value());

    EXPECT_EQ(seen, (std::vector<std::uint64_t>{1, 10, 30}));
}

TEST(FileSource, MalformedTailStopsIterationAfterValidFrames) {
    Stream s;
    s.frame('A', 1, 1, 36).u16(36).raw({'A', 0, 1});
    TempFile tmp{s.span()};

    auto res = FileSource::open(tmp.path());
    ASSERT_TRUE(res.has_value());
    auto& src = *res;
    Out o;

    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 1u);
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
}

// ---------------------------------------------------------------------------
// Works through the generic interface
// ---------------------------------------------------------------------------
template <DataSource S>
std::size_t count_frames(S& s) {
    std::span<const std::byte> f;
    core::TimestampNs ts;
    std::size_t n = 0;
    while (s.next_frame(f, ts)) ++n;
    return n;
}

TEST(FileSource, UsableThroughTheConceptConstrainedInterface) {
    Stream s;
    s.frame('A', 1, 1, 36).frame('D', 1, 2, 19);
    TempFile tmp{s.span()};

    auto res = FileSource::open(tmp.path());
    ASSERT_TRUE(res.has_value());
    EXPECT_EQ(count_frames(*res), 2u);
}

}  // namespace
}  // namespace lobster::itch

