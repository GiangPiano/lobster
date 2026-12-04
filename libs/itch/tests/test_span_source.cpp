#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <utility>
#include <vector>

#include "lobster/core/types.hpp"
#include "lobster/itch/data_source.hpp"
#include "lobster/itch/span_source.hpp"

namespace lobster::itch {
namespace {

// ---------------------------------------------------------------------------
// Stream builder: [2-byte BE length][message]..., written independently of the code under test.
// A message is: tag, locate(2), tracking(2), timestamp(6), then zero padding up to total_len.
// ---------------------------------------------------------------------------
class Stream {
public:
    Stream& frame(char tag, std::uint16_t locate, std::uint64_t ts48, std::size_t total_len = 19) {
        u16(static_cast<std::uint16_t>(total_len));
        const std::size_t start = bytes_.size();
        bytes_.resize(start + total_len, std::byte{0});
        bytes_[start] = static_cast<std::byte>(tag);
        bytes_[start + 1] = static_cast<std::byte>(locate >> 8);
        bytes_[start + 2] = static_cast<std::byte>(locate & 0xFF);
        for (std::size_t i = 0; i < 6; ++i)
            bytes_[start + 5 + i] = static_cast<std::byte>((ts48 >> (8 * (5 - i))) & 0xFF);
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

// ---------------------------------------------------------------------------
// Concept conformance
// ---------------------------------------------------------------------------
struct VoidNext {
    void next_frame(std::span<const std::byte>&, core::TimestampNs&) noexcept {}
};
struct ThrowingNext {
    bool next_frame(std::span<const std::byte>&, core::TimestampNs&) { return false; }
};
static_assert(DataSource<SpanSource>);
static_assert(!DataSource<VoidNext>);
static_assert(!DataSource<ThrowingNext>);
static_assert(!DataSource<int>);

// ---------------------------------------------------------------------------
// Basic framing
// ---------------------------------------------------------------------------
TEST(SpanSource, EmptyInputEndsCleanly) {
    SpanSource src{std::span<const std::byte>{}};
    Out o;
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::END_OF_INPUT);
    EXPECT_TRUE(src.ok());
    EXPECT_EQ(src.frames(), 0U);
    EXPECT_EQ(src.skipped(), 0U);
}

TEST(SpanSource, FreshSourceReportsNoEndReasonAndIsOk) {
    Stream s;
    s.frame('A', 1, 1, 36);
    const SpanSource src{s.span()};
    EXPECT_EQ(src.end_reason(), EndReason::NONE);
    EXPECT_TRUE(src.ok());
}

TEST(SpanSource, SingleFrameStripsLengthPrefixAndAliasesBuffer) {
    Stream s;
    s.frame('A', 7, 0x0A0B0C0D0E0Full, 36);
    SpanSource src{s.span()};
    Out o;

    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.frame.size(), 36u);
    EXPECT_EQ(o.frame.data(), s.span().data() + PREFIX_SIZE) << "frame must be a view, not a copy";
    EXPECT_EQ(static_cast<char>(o.frame[0]), 'A');
    EXPECT_EQ(o.ts.value(), 0x0A0B0C0D0E0Full);

    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::END_OF_INPUT);
    EXPECT_EQ(src.frames(), 1u);
}

TEST(SpanSource, ManyFramesInOrderWithVariableLengths) {
    Stream s;
    s.frame('S', 0, 1, 12).frame('A', 1, 2, 36).frame('E', 1, 3, 31).frame('D', 1, 4, 19);
    SpanSource src{s.span()};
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
    EXPECT_EQ(src.frames(), 4u);
    EXPECT_TRUE(src.ok());
}

TEST(SpanSource, EarlierFramesStayValidAfterAdvancing) {
    // SpanSource hands out views into the caller's buffer, so earlier frames are not invalidated.
    // (The DataSource contract does not promise this for other sources.)
    Stream s;
    s.frame('A', 1, 10, 36).frame('D', 1, 20, 19);
    SpanSource src{s.span()};
    Out a, b;
    ASSERT_TRUE(src.next_frame(a.frame, a.ts));
    ASSERT_TRUE(src.next_frame(b.frame, b.ts));
    EXPECT_EQ(static_cast<char>(a.frame[0]), 'A');
    EXPECT_EQ(static_cast<char>(b.frame[0]), 'D');
}

TEST(SpanSource, SameBytesGiveIdenticalSequences) {
    Stream s;
    s.frame('A', 1, 5, 36).frame('X', 1, 6, 23).frame('D', 2, 7, 19);
    SpanSource a{s.span()}, b{s.span()};
    Out oa, ob;
    while (true) {
        const bool ra = a.next_frame(oa.frame, oa.ts);
        const bool rb = b.next_frame(ob.frame, ob.ts);
        ASSERT_EQ(ra, rb);
        if (!ra) break;
        EXPECT_EQ(oa.frame.data(), ob.frame.data());
        EXPECT_EQ(oa.frame.size(), ob.frame.size());
        EXPECT_EQ(oa.ts.value(), ob.ts.value());
    }
}

TEST(SpanSource, LargestFramePossibleIsAccepted) {
    // The prefix is 16 bits, so 65535 is the maximum declared length.
    Stream s;
    s.frame('A', 1, 42, 65535);
    SpanSource src{s.span()};
    Out o;
    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.frame.size(), 65535u);
    EXPECT_EQ(o.ts.value(), 42u);
}

// ---------------------------------------------------------------------------
// Malformed input
// ---------------------------------------------------------------------------
TEST(SpanSource, TrailingSingleByteIsTruncatedLength) {
    Stream s;
    s.frame('A', 1, 1, 36).raw({0x00});
    SpanSource src{s.span()};
    Out o;
    ASSERT_TRUE(src.next_frame(o.frame, o.ts));  // the good frame is still delivered
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::TRUNCATED_LENGTH);
    EXPECT_FALSE(src.ok());
}

TEST(SpanSource, LengthPrefixLongerThanRemainingIsTruncatedBody) {
    Stream s;
    s.frame('A', 1, 1, 36).u16(36).raw({'A', 0, 1, 0, 0});  // promises 36, gives 5
    SpanSource src{s.span()};
    Out o;
    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::TRUNCATED_BODY);
    EXPECT_FALSE(src.ok());
    EXPECT_EQ(src.frames(), 1u);
}

TEST(SpanSource, PrefixOnlyWithNoBodyIsTruncatedBody) {
    Stream s;
    s.u16(36);
    SpanSource src{s.span()};
    Out o;
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::TRUNCATED_BODY);
}

TEST(SpanSource, OneByteShortOfDeclaredLengthIsTruncatedBody) {
    // Off-by-one boundary: 35 bytes present, 36 declared.
    Stream s;
    s.u16(36);
    for (int i = 0; i < 35; ++i) s.raw({0});
    SpanSource src{s.span()};
    Out o;
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::TRUNCATED_BODY);
}

TEST(SpanSource, ZeroLengthRecordIsCorruption) {
    Stream s;
    s.u16(0).frame('A', 1, 1, 36);
    SpanSource src{s.span()};
    Out o;
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::ZERO_LENGTH);
    EXPECT_EQ(src.frames(), 0u) << "must not resynchronise past a corrupt length";
}

TEST(SpanSource, FrameShorterThanItchHeaderIsRejected) {
    Stream s;
    s.u16(5).raw({'A', 0, 1, 0, 0});  // complete record, but no room for a timestamp
    SpanSource src{s.span()};
    Out o;
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::SHORT_FRAME);
}

TEST(SpanSource, OneByteBelowHeaderSizeIsRejectedAndExactHeaderSizeIsAccepted) {
    {
        Stream s;
        s.u16(static_cast<std::uint16_t>(HEADER_SIZE - 1));
        for (std::size_t i = 0; i < HEADER_SIZE - 1; ++i) s.raw({0});
        SpanSource src{s.span()};
        Out o;
        EXPECT_FALSE(src.next_frame(o.frame, o.ts));
        EXPECT_EQ(src.end_reason(), EndReason::SHORT_FRAME);
    }
    {
        Stream s;
        s.frame('S', 0, 99, HEADER_SIZE);
        SpanSource src{s.span()};
        Out o;
        ASSERT_TRUE(src.next_frame(o.frame, o.ts));
        EXPECT_EQ(o.frame.size(), HEADER_SIZE);
        EXPECT_EQ(o.ts.value(), 99u);
    }
}

TEST(SpanSource, StaysFinishedAfterAnError) {
    Stream s;
    s.u16(0).frame('A', 1, 1, 36);
    SpanSource src{s.span()};
    Out o;
    ASSERT_FALSE(src.next_frame(o.frame, o.ts));
    for (int i = 0; i < 3; ++i) {
        EXPECT_FALSE(src.next_frame(o.frame, o.ts));
        EXPECT_EQ(src.end_reason(), EndReason::ZERO_LENGTH);
    }
}

TEST(SpanSource, StaysFinishedAfterCleanEnd) {
    Stream s;
    s.frame('A', 1, 1, 36);
    SpanSource src{s.span()};
    Out o;
    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    for (int i = 0; i < 3; ++i) {
        EXPECT_FALSE(src.next_frame(o.frame, o.ts));
        EXPECT_EQ(src.end_reason(), EndReason::END_OF_INPUT);
    }
}

TEST(SpanSource, FailedCallLeavesOutputsUntouched) {
    Stream s;
    s.frame('A', 1, 123, 36);
    SpanSource src{s.span()};
    Out o;
    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    const auto prev_frame = o.frame;
    const auto prev_ts = o.ts;

    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.frame.data(), prev_frame.data());
    EXPECT_EQ(o.frame.size(), prev_frame.size());
    EXPECT_EQ(o.ts.value(), prev_ts.value());
}

// ---------------------------------------------------------------------------
// Stock-locate filter
// ---------------------------------------------------------------------------
TEST(SpanSourceFilter, KeepsOnlyMatchingLocateAndCountsSkips) {
    Stream s;
    s.frame('A', 1, 10, 36)
        .frame('A', 2, 20, 36)
        .frame('E', 1, 30, 31)
        .frame('D', 3, 40, 19)
        .frame('D', 1, 50, 19);
    SpanSource src{s.span(), loc(1)};
    Out o;

    std::vector<std::uint64_t> seen;
    while (src.next_frame(o.frame, o.ts)) seen.push_back(o.ts.value());

    EXPECT_EQ(seen, (std::vector<std::uint64_t>{10, 30, 50}));
    EXPECT_EQ(src.frames(), 3u);
    EXPECT_EQ(src.skipped(), 2u);
    EXPECT_TRUE(src.ok());
}

TEST(SpanSourceFilter, SystemEventsAreAlwaysKept) {
    Stream s;
    s.frame('S', 0, 1, 12).frame('A', 9, 2, 36).frame('S', 0, 3, 12);
    SpanSource src{s.span(), loc(1)};
    Out o;

    std::vector<char> tags;
    while (src.next_frame(o.frame, o.ts)) tags.push_back(static_cast<char>(o.frame[0]));

    EXPECT_EQ(tags, (std::vector<char>{'S', 'S'}));
    EXPECT_EQ(src.skipped(), 1u);
}

TEST(SpanSourceFilter, OnlySystemEventTagIsExempt) {
    // Other tags with locate 0 must still be filtered out.
    Stream s;
    s.frame('R', 0, 1, 39).frame('A', 0, 2, 36);
    SpanSource src{s.span(), loc(1)};
    Out o;
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.skipped(), 2u);
    EXPECT_TRUE(src.ok());
}

TEST(SpanSourceFilter, NoFilterKeepsEverything) {
    Stream s;
    s.frame('A', 1, 1, 36).frame('A', 2, 2, 36).frame('A', 65535, 3, 36);
    SpanSource src{s.span()};
    Out o;
    std::size_t n = 0;
    while (src.next_frame(o.frame, o.ts)) ++n;
    EXPECT_EQ(n, 3u);
    EXPECT_EQ(src.skipped(), 0u);
}

TEST(SpanSourceFilter, LocateZeroIsAValidFilterNotAnAbsentOne) {
    // optional<StockLocate>{0} must filter, not behave like "no filter".
    Stream s;
    s.frame('A', 0, 1, 36).frame('A', 1, 2, 36);
    SpanSource src{s.span(), loc(0)};
    Out o;
    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 1u);
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.skipped(), 1u);
}

TEST(SpanSourceFilter, HighLocateValuesCompareCorrectly) {
    // Catches sign or byte-order mistakes in the 16-bit locate.
    Stream s;
    s.frame('A', 0x00FF, 1, 36).frame('A', 0xFF00, 2, 36).frame('A', 0xFFFF, 3, 36);
    SpanSource src{s.span(), loc(0xFF00)};
    Out o;
    ASSERT_TRUE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(o.ts.value(), 2u);
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.skipped(), 2u);
}

TEST(SpanSourceFilter, FilterThatMatchesNothingEndsCleanly) {
    Stream s;
    s.frame('A', 2, 1, 36).frame('A', 3, 2, 36);
    SpanSource src{s.span(), loc(1)};
    Out o;
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::END_OF_INPUT);
    EXPECT_TRUE(src.ok());
    EXPECT_EQ(src.frames(), 0u);
    EXPECT_EQ(src.skipped(), 2u);
}

TEST(SpanSourceFilter, MalformedTailAfterSkippedFramesIsStillReported) {
    Stream s;
    s.frame('A', 2, 1, 36).u16(36).raw({'A'});
    SpanSource src{s.span(), loc(1)};
    Out o;
    EXPECT_FALSE(src.next_frame(o.frame, o.ts));
    EXPECT_EQ(src.end_reason(), EndReason::TRUNCATED_BODY);
    EXPECT_FALSE(src.ok());
    EXPECT_EQ(src.skipped(), 1u);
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

TEST(SpanSource, UsableThroughTheConceptConstrainedInterface) {
    Stream s;
    s.frame('A', 1, 1, 36).frame('D', 1, 2, 19);
    SpanSource src{s.span()};
    EXPECT_EQ(count_frames(src), 2u);
}

}  // namespace
}  // namespace lobster::itch
