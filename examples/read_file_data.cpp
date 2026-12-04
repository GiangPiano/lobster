#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <print>
#include <span>

#include "lobster/core/clock.hpp"
#include "lobster/core/error.hpp"
#include "lobster/core/types.hpp"
#include "lobster/itch/file_source.hpp"
#include "lobster/itch/messages.hpp"
#include "lobster/itch/messages_formatter.hpp"

int main(int argc, char* argv[]) {
    const lobster::core::Clock clock = lobster::core::Clock::calibrate();

    const std::filesystem::path path = (argc > 1) ? argv[1] : "data/raw/20191230.BX_ITCH_50";

    auto t0     = lobster::core::tick_start();
    auto source = lobster::itch::FileSource::open(path);
    auto t1     = lobster::core::tick_end();
    if (!source) {
        const auto msg = lobster::core::to_string(source.error());
        std::println(stderr,
                     "Failed to open {}: {:.{}}",
                     path.c_str(),
                     msg.data(),
                     static_cast<int>(msg.size()));
        return 1;
    }

    std::println("File read to mmap in {}ms", clock.to_ns(t1 - t0) / 1'000'000);

    std::span<const std::byte> frame;
    lobster::core::TimestampNs ts{};
    std::uint64_t total_frames = 0;
    std::uint64_t checksum     = 0;

    t0 = lobster::core::tick_start();
    std::array<char, 256> line_buf{};

    bool running = true;
    while (running) {
        auto frame_t0 = lobster::core::tick_start();

        if (!source->next_frame(frame, ts)) break;

        const lobster::itch::MessageView view{frame};
        const auto text = lobster::itch::frame_to_string_into(line_buf, frame);
        ++total_frames;

        auto frame_t1 = lobster::core::tick_end();

        std::println("[Read frame {} in {}ns]: {}", total_frames, clock.to_ns(frame_t1 - frame_t0), text);

        checksum ^= ts.value() ^ static_cast<std::uint64_t>(view.message_type());

    }
    t1 = lobster::core::tick_end();

    std::println("Total frames read: {} in {}ms | checksum: {}",
                 static_cast<unsigned long long>(total_frames),
                 clock.to_ns(t1 - t0) / 1'000'000,
                 checksum);
    return 0;
}
        // if (total_frames <= 5) {
        //     std::println("frame={} type={} locate={} ts={} len={}",
        //                 static_cast<unsigned long long>(total_frames),
        //                 view.message_type(),
        //                 static_cast<unsigned>(view.stock_locate().value()),
        //                 static_cast<unsigned long long>(ts.value()),
        //                 frame.size());
        // }
