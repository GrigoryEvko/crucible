#pragma once

// The rings, the files and the buffers of the tests of fixy/concurrent/RingRequests.h: test_ring_requests
// and test_ring_requests_refused.  Each file holds a pattern of 12,288 bytes that follows a seed, so a
// buffer shows which file and which offset its bytes came from.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <fixy/os/Process.h>

#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "slot_rig.h"

namespace ring_rig {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace io = ::fixy::io;
using ::foundation::os::Errno;
using ::slot_rig::ParkAtOnce;

inline constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
inline constexpr std::uint32_t kBytes = 12288;

using Engine = ::fixy::atom::io::engine<io::engine::IoUring>;
using SingleIssuer = ::fixy::atom::io::ring_flag<io::ring_flag::SingleIssuer>;
using DeferTaskrun = ::fixy::atom::io::ring_flag<io::ring_flag::DeferTaskrun>;
template <std::uint32_t Entries>
using RingWith = io::RingOf<Engine, ::fixy::atom::io::sq_entries<Entries>, SingleIssuer, DeferTaskrun>;

using ReadWrite = ::fixy::atom::fs::mode<fs::open_mode::ReadWrite>;
using ReadWriteFile = fs::FileOf<ReadWrite>;
using Bytes = ::fixy::HeapArray<std::byte>;

// A ring of the entries, or the error of the setup.
template <std::uint32_t Entries>
[[nodiscard]] auto make_ring() noexcept {
    return io::mint_io_uring_ring<Engine, ::fixy::atom::io::sq_entries<Entries>, SingleIssuer, DeferTaskrun>(kTest);
}

// True when the kernel permits io_uring.  Otherwise it states that the cases do not run.
[[nodiscard]] inline bool has_rings() noexcept {
    return make_ring<8>().match(
        [](::fixy::Linear<RingWith<8>> ring) noexcept { return std::move(ring).consume().is_open(); },
        [](Errno error) noexcept {
            ::fixy::report(::fixy::Sink::Err, "[skipped] io_uring_setup is unavailable here (errno {})\n",
                           static_cast<std::uint16_t>(error));
            return false;
        });
}

[[nodiscard]] inline ReadWriteFile open_file(fs::TemporaryDirectory const& scratch,
                                             ::foundation::core::CText name) noexcept {
    return fs::mint_file_at<ReadWrite>(kTest, scratch.ref(), name).expect("the test opens its file").consume();
}

// The byte of a pattern at a place.
[[nodiscard]] constexpr std::byte byte_of(std::uint32_t seed, std::size_t place) noexcept {
    return static_cast<std::byte>((place * 31U + place / 256U + seed) & 0xFFU);
}

[[nodiscard]] inline Bytes zero_bytes() noexcept {
    return ::foundation::core::mint_heap_array(
        eff::testing::test().alloc, ::foundation::core::HeapCount<std::byte>::constant<kBytes>(), std::byte{0});
}

[[nodiscard]] inline Bytes pattern_bytes(std::uint32_t seed) noexcept {
    return ::foundation::core::mint_heap_array_with(
        eff::testing::test().alloc, ::foundation::core::HeapCount<std::byte>::constant<kBytes>(),
        [seed](std::size_t place) noexcept { return byte_of(seed, place); });
}

// The file with the pattern in it, which a plain write put there.
[[nodiscard]] inline ReadWriteFile pattern_file(fs::TemporaryDirectory const& scratch, ::foundation::core::CText name,
                                                std::uint32_t seed) noexcept {
    ReadWriteFile file = open_file(scratch, name);
    Bytes const pattern = pattern_bytes(seed);
    CRUCIBLE_TEST_ASSERT(kTest, fs::write_full(kTest, file.ref(), pattern.view()).is_ok());
    return file;
}

// True when the first count bytes are the pattern from a place of it, and each later byte is zero.
[[nodiscard]] inline bool holds_pattern(Bytes const& bytes, std::uint32_t seed, std::size_t from,
                                        std::size_t count) noexcept {
    std::size_t place = 0;
    for (std::byte const held : bytes.view()) {
        if (held != (place < count ? byte_of(seed, from + place) : std::byte{0})) return false;
        ++place;
    }
    return place == kBytes;
}

// True when the end is whole and gives this count.
[[nodiscard]] inline bool is_whole_end(io::TransferEnd const& end, std::size_t count) noexcept {
    return end.match([count](::fixy::ByteCount moved) noexcept { return moved.raw() == count; },
                     [](io::ShortTransfer const&) noexcept { return false; });
}

// True when the end is short after this count of bytes, with no error.
[[nodiscard]] inline bool is_short_end(io::TransferEnd const& end, std::size_t count) noexcept {
    return end.match(
        [](::fixy::ByteCount) noexcept { return false; },
        [count](io::ShortTransfer const& part) noexcept { return part.moved.raw() == count && part.error.is_none(); });
}

// The error of an end, or Errno{} for an end with none.
[[nodiscard]] inline Errno error_of(io::TransferEnd const& end) noexcept {
    return end.match([](::fixy::ByteCount) noexcept { return Errno{}; },
                     [](io::ShortTransfer const& part) noexcept {
                         return part.error.match([](Errno error) noexcept { return error; },
                                                 []() noexcept { return Errno{}; });
                     });
}

// The end and the buffer of one read of the scope, which waits for it at once.
template <class Requests>
[[nodiscard]] ::fixy::Record<io::TransferEnd, Bytes> read_now(Requests& requests, ReadWriteFile const& file,
                                                              fs::FileOffset offset, Bytes buffer) noexcept {
    return c::mint_completion<ParkAtOnce, io::TransferEnd>([&requests, &file, offset, own = std::move(buffer)](
                                                               auto& /*cell*/, auto source) mutable noexcept {
        auto request =
            requests.read(std::move(source), file.ref(), offset, std::move(own)).expect("the ring has a free entry");
        return requests.wait(kTest, std::move(request));
    });
}

template <class Requests>
[[nodiscard]] ::fixy::Record<io::TransferEnd, Bytes> write_now(Requests& requests, ReadWriteFile const& file,
                                                               fs::FileOffset offset, Bytes buffer) noexcept {
    return c::mint_completion<ParkAtOnce, io::TransferEnd>([&requests, &file, offset, own = std::move(buffer)](
                                                               auto& /*cell*/, auto source) mutable noexcept {
        auto request =
            requests.write(std::move(source), file.ref(), offset, std::move(own)).expect("the ring has a free entry");
        return requests.wait(kTest, std::move(request));
    });
}

// Queues Left more reads, each one from an offset of its own, and then waits for each one alone, the last one
// first.  True when each buffer has the bytes of its own offset of a file with the seed 23.
template <std::size_t Left, class Requests>
[[nodiscard]] bool read_each(Requests& requests, ReadWriteFile const& file) noexcept {
    if constexpr (Left == 0) {
        return true;
    } else {
        return c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
            constexpr std::size_t kFrom = 1000 * Left;
            auto request = requests.read(std::move(source), file.ref(), fs::FileOffset{kFrom}, zero_bytes())
                               .expect("the ring has an entry for each read");
            bool const is_rest_right = read_each<Left - 1>(requests, file);
            auto [end, bytes] = requests.wait(kTest, std::move(request));
            return is_rest_right && is_short_end(end, kBytes - kFrom)
                && holds_pattern(bytes, 23, kFrom, kBytes - kFrom);
        });
    }
}

// True when the ring refuses a read from the offset for the reason, and gives the buffer back.
template <class Requests>
[[nodiscard]] bool is_refused(Requests& requests, ReadWriteFile const& file, fs::FileOffset offset,
                              c::StartRefusal reason) noexcept {
    return c::mint_completion<ParkAtOnce, io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
        auto started = requests.read(std::move(source), file.ref(), offset, pattern_bytes(1));
        return std::move(started).match(
            [&requests](auto request) noexcept {
                static_cast<void>(requests.wait(kTest, std::move(request)));
                return false;
            },
            [reason](auto refused) noexcept {
                auto [why, own_source, buffer] = std::move(refused);
                static_cast<void>(std::move(own_source).start_none());
                return why == reason && holds_pattern(buffer, 1, 0, kBytes);
            });
    });
}

// Runs the body in a child, whose filters end with it.  True when the child ended with exit 0.
template <class Body>
[[nodiscard]] bool ends_well_in_a_child(Body const& body) noexcept {
    return ::fixy::process::wait(::fixy::process::spawn_child(kTest, body).expect("the test starts a child"))
        .expect("the test waits for its child")
        .is_exit_with(0);
}

}  // namespace ring_rig
