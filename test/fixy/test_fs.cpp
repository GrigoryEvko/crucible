// The file surface, run against a real directory.
//
// The negative-compile fixtures of fixy/os/Fs.h say what the gates refuse
// and nothing about what the mints do.  This file runs the mints.
//
// Everything runs in a scratch directory of the base (scratch_dir.h), whose
// owner removes it on the way out.  What the kernel can refuse — an
// unwritable /tmp — is skipped rather than failed.

#include <fixy/Core.h>
#include <foundation/core/Array.h>
#include <fixy/os/Path.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>

#include "../scratch_dir.h"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/KernelFloor.h>

namespace eff = foundation::effects;
namespace fs = fixy::fs;
namespace src = fixy::tags::source;

namespace {

using IoBlockCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;

// The root door takes an AbsolutePath, and the only way to one from a text
// is through the sanitizer: tag the text External, then launder it.
[[nodiscard]] fixy::AbsolutePath absolute(fixy::TextView text) {
    return fixy::sanitize_absolute_path(fixy::mint_tagged<src::External>(text))
        .expect("each test path passes the sanitizer of an absolute path");
}

using crucible::test::make_scratch_path;
using crucible::test::ScratchPath;

// The file of a mint, or an empty handle and the error number of the open.
// The match gives the linear handle to its consumer on each path.
template <class File>
struct Opened final {
    File file;
    int error_number = 0;
};

template <class File>
[[nodiscard]] Opened<File> opened_of(fixy::Result<fixy::Linear<File>, foundation::os::Errno> minted) {
    return std::move(minted).match(
        [](fixy::Linear<File> opened) -> Opened<File> { return Opened<File>{std::move(opened).consume(), 0}; },
        [](foundation::os::Errno error) -> Opened<File> { return Opened<File>{File{}, std::to_underlying(error)}; });
}

using ReadOnlyFile = fs::FileOf<fs::read_only>;
using WriteCreate = fixy::atom::fs::mode<fs::open_mode::WriteCreate>;
using WriteTruncate = fixy::atom::fs::mode<fs::open_mode::WriteTruncate>;

// The error number of a result, or zero when it holds a value.
template <typename T>
[[nodiscard]] int errno_of(fixy::Result<T, foundation::os::Errno> const& result) {
    return std::to_underlying(result.err().value_or(foundation::os::Errno{}));
}

inline constexpr std::size_t kPayloadBytes = 4096;

void fill_pattern(std::uint8_t* out, std::uint8_t salt) {
    for (std::size_t index = 0; index < kPayloadBytes; ++index) {
        out[index] = static_cast<std::uint8_t>((index * 7u + salt) & 0xFFu);
    }
}

// Reads the file name under the scratch directory back through a second
// descriptor of the file door, opened for a read, so the write and the read
// meet at the byte level.
[[nodiscard]] bool file_holds(fs::TemporaryDirectory const& scratch, fixy::CText name,
                              const std::uint8_t (&expected)[kPayloadBytes]) {
    IoBlockCtx const ctx{eff::testing::test()};
    Opened<ReadOnlyFile> in = opened_of(fs::mint_file_at<fs::read_only>(ctx, scratch.ref(), name));
    if (in.error_number != 0) return false;
    auto [read_count, readback] = fixy::build_fixed_array<std::byte, kPayloadBytes>(
        [&ctx, &in](auto run) noexcept { return fs::read_full(ctx, in.file.ref(), std::move(run)); });
    if (std::move(read_count).value_or(0) != kPayloadBytes) {
        return false;
    }
    return fixy::equal(readback.view(), foundation::core::bytes(expected));
}

// A minted file takes the bytes of a write, and a second descriptor reads
// them back.  The durable file of test_os_durable_file syncs and commits.
[[nodiscard]] int mint_file_writes_the_bytes(fs::TemporaryDirectory const& scratch) {
    IoBlockCtx ctx{eff::testing::test()};
    std::uint8_t pattern[kPayloadBytes]{};
    fill_pattern(pattern, 1);

    Opened<fs::FileOf<WriteCreate>> opened = opened_of(fs::mint_file_at<WriteCreate>(ctx, scratch.ref(), "plain"));
    if (opened.error_number != 0) {
        std::fprintf(stderr, "mint_file_at WriteCreate failed (errno %d)\n", opened.error_number);
        return 1;
    }
    if (!opened.file.is_open()) {
        std::fprintf(stderr, "a successful mint handed back a closed descriptor\n");
        return 1;
    }
    if (auto written = fs::write_full(ctx, opened.file.ref(), foundation::core::bytes(pattern)); written.is_err()) {
        fixy::report(fixy::Sink::Err, "writing through the minted descriptor failed (errno {})\n", errno_of(written));
        return 1;
    }
    // The empty handle closes the descriptor.
    opened.file = fs::FileOf<WriteCreate>{};
    if (!file_holds(scratch, "plain", pattern)) {
        fixy::report(fixy::Sink::Err, "the file does not hold the bytes that were written\n");
        return 1;
    }
    return 0;
}

// The directory descriptor is its own type, opened through the one
// door, and fsync on it is the call that flushes an entry.
[[nodiscard]] int dirfd_opens_and_flushes_the_entry(fs::TemporaryDirectory const& scratch) {
    IoBlockCtx ctx{eff::testing::test()};

    auto opened_dir = ::crucible::test::open_planned_root<fs::directory_rights>(ctx, absolute(scratch.path().view()));
    if (opened_dir.is_err()) {
        fixy::report(fixy::Sink::Err, "the open of the scratch directory as a planned root failed (errno {})\n",
                     errno_of(opened_dir));
        return 1;
    }
    fs::DirectoryHandle const dir = std::move(opened_dir).expect("the scratch directory opened");
    if (!dir.is_open()) {
        fixy::report(fixy::Sink::Err, "a successful open of a planned root handed back a closed handle\n");
        return 1;
    }
    if (auto flushed = fs::sync<fs::sync_op::FsyncParentDir>(ctx, dir.ref()); flushed.is_err()) {
        fixy::report(fixy::Sink::Err, "fsync on the directory descriptor failed (errno {})\n", errno_of(flushed));
        return 1;
    }

    // A regular file is refused by O_DIRECTORY, so the door only opens
    // onto what the type claims.
    ScratchPath const plain = make_scratch_path(scratch, "plain");
    auto not_a_dir = ::crucible::test::open_planned_root<fs::read_root_rights>(ctx, absolute(plain.c_text().view()));
    if (not_a_dir.is_ok()) {
        fixy::report(fixy::Sink::Err, "the open of a planned root opened a regular file as a directory\n");
        return 1;
    }
    if (errno_of(not_a_dir) != ENOTDIR) {
        fixy::report(fixy::Sink::Err, "the open of a planned root on a file failed with errno {} rather than ENOTDIR\n",
                     errno_of(not_a_dir));
        return 1;
    }
    return 0;
}

// write_full puts every byte of the span, file_size reports them, and
// read_full returns them.  A span longer than the file stops at the end
// of the file, and an empty handle is refused with EBADF.
[[nodiscard]] int full_reads_and_writes_round_trip(fs::TemporaryDirectory const& scratch) {
    IoBlockCtx ctx{eff::testing::test()};
    std::uint8_t pattern[kPayloadBytes]{};
    fill_pattern(pattern, 4);
    Opened<fs::FileOf<WriteTruncate>> writer = opened_of(fs::mint_file_at<WriteTruncate>(ctx, scratch.ref(), "full"));
    if (writer.error_number != 0) {
        std::fprintf(stderr, "mint_file_at WriteTruncate failed (errno %d)\n", writer.error_number);
        return 1;
    }
    if (auto written = fs::write_full(ctx, writer.file.ref(), foundation::core::bytes(pattern)); written.is_err()) {
        std::fprintf(stderr, "write_full failed (errno %d)\n", errno_of(written));
        return 1;
    }
    if (fs::file_size(ctx, writer.file.ref()).value_or(fs::FileOffset{-1}).raw()
        != static_cast<std::int64_t>(kPayloadBytes)) {
        std::fprintf(stderr, "file_size did not report the bytes that write_full put\n");
        return 1;
    }
    writer.file = fs::FileOf<WriteTruncate>{};

    Opened<ReadOnlyFile> const reader = opened_of(fs::mint_file_at<fs::read_only>(ctx, scratch.ref(), "full"));
    if (reader.error_number != 0) {
        std::fprintf(stderr, "mint_file_at ReadOnly failed (errno %d)\n", reader.error_number);
        return 1;
    }
    auto readback = fixy::mint_keyed(fixy::fixed_array_owner<std::byte, kPayloadBytes * 2>);
    if (readback
            .with_mut(
                [&ctx, &reader](auto run) noexcept { return fs::read_full(ctx, reader.file.ref(), std::move(run)); })
            .value_or(0)
        != kPayloadBytes) {
        std::fprintf(stderr, "read_full did not stop at the end of the file\n");
        return 1;
    }
    if (!readback.with_view([&pattern](auto read) noexcept {
            return fixy::equal(read.window(0, kPayloadBytes).expect("the readback holds two payloads"),
                               foundation::core::bytes(pattern));
        })) {
        std::fprintf(stderr, "read_full returned bytes that write_full did not put\n");
        return 1;
    }

    const fs::TemporaryFile empty{};
    const auto refused = readback.with_mut(
        [&ctx, &empty](auto run) noexcept { return fs::read_full(ctx, empty.ref(), std::move(run)); });
    if (refused.is_ok() || errno_of(refused) != EBADF) {
        std::fprintf(stderr, "read_full on an empty handle was not refused with EBADF\n");
        return 1;
    }
    const auto refused_write = fs::write_full(ctx, empty.ref(), foundation::core::bytes(pattern));
    if (refused_write.is_ok() || errno_of(refused_write) != EBADF) {
        std::fprintf(stderr, "write_full on an empty handle was not refused with EBADF\n");
        return 1;
    }
    const auto refused_size = fs::file_size(ctx, empty.ref());
    if (refused_size.is_ok() || errno_of(refused_size) != EBADF) {
        std::fprintf(stderr, "file_size on an empty handle was not refused with EBADF\n");
        return 1;
    }
    return 0;
}

// read_full_at reads a part of a file at its offset and leaves the offset of
// the descriptor where it was.  A read past the end gives the bytes before
// the end.  set_file_size cuts a file through the handle of an append open,
// the next append writes at the new end, and a larger size adds zero bytes.
// A negative offset or size gives EINVAL, and an empty handle gives EBADF.
[[nodiscard]] int reads_at_an_offset_and_sets_the_size(fs::TemporaryDirectory const& scratch) {
    namespace core = foundation::core;
    using WriteAppend = fixy::atom::fs::mode<fs::open_mode::WriteAppend>;
    IoBlockCtx ctx{eff::testing::test()};
    auto opened_root = ::crucible::test::open_planned_root<fs::directory_rights>(ctx, absolute(scratch.path().view()));
    if (opened_root.is_err()) {
        fixy::report(fixy::Sink::Err, "the open of the scratch directory as a planned root failed (errno {})\n",
                     errno_of(opened_root));
        return 1;
    }
    fs::DirectoryHandle const root_handle = std::move(opened_root).expect("the scratch directory opened");
    fs::DirectoryRef<fs::directory_rights> const root = root_handle.ref();
    {
        Opened<fs::FileOf<WriteTruncate>> writer = opened_of(fs::mint_file_at<WriteTruncate>(ctx, root, "positioned"));
        if (writer.error_number != 0 || fs::write_full(ctx, writer.file.ref(), core::TextView{"0123456789"}).is_err()) {
            fixy::report(fixy::Sink::Err, "the test does not write the file of the positioned reads\n");
            return 1;
        }
    }
    Opened<ReadOnlyFile> const reader = opened_of(fs::mint_file_at<fs::read_only>(ctx, root, "positioned"));
    if (reader.error_number != 0) {
        fixy::report(fixy::Sink::Err, "mint_file_at ReadOnly of the positioned file failed (errno {})\n",
                     reader.error_number);
        return 1;
    }
    // True when the first bytes of read are the characters of expected.
    const auto holds_text = [](core::View<std::byte const> read, core::TextView expected) {
        bool is_same = expected.size() <= read.size();
        std::size_t index = 0;
        for (const char character : expected) {
            is_same = is_same && read.get(index).is_some_and([character](auto const& byte) noexcept {
                return *byte == static_cast<std::byte>(character);
            });
            ++index;
        }
        return is_same;
    };
    auto part = fixy::mint_keyed(fixy::fixed_array_owner<std::byte, 4>);
    const auto part_holds = [&part, &holds_text](core::TextView expected, std::size_t count) {
        return count == expected.size()
            && part.with_view([&holds_text, expected](auto read) noexcept { return holds_text(read, expected); });
    };
    const auto middle = part.with_mut([&ctx, &reader](auto run) noexcept {
        return fs::read_full_at(ctx, reader.file.ref(), std::move(run), fs::FileOffset{3});
    });
    if (middle.err().is_some() || !part_holds(core::TextView{"3456"}, 4)
        || part.with_mut([&ctx, &reader](auto run) noexcept {
                   return fs::read_full_at(ctx, reader.file.ref(), std::move(run), fs::FileOffset{3});
               }).value_or(0)
               != 4) {
        fixy::report(fixy::Sink::Err, "read_full_at at offset 3 did not give the bytes 3456\n");
        return 1;
    }
    part.with_mut([](auto run) noexcept { core::fill(std::move(run), std::byte{0}); });
    if (part.with_mut([&ctx, &reader](auto run) noexcept {
                return fs::read_full_at(ctx, reader.file.ref(), std::move(run), fs::FileOffset{8});
            }).value_or(0)
            != 2
        || !part_holds(core::TextView{"89"}, 2)) {
        fixy::report(fixy::Sink::Err, "read_full_at at offset 8 did not stop at the end of the file\n");
        return 1;
    }
    if (part.with_mut([&ctx, &reader](auto run) noexcept {
                return fs::read_full_at(ctx, reader.file.ref(), std::move(run), fs::FileOffset{20});
            })
            .value_or(1)
        != 0) {
        fixy::report(fixy::Sink::Err, "read_full_at past the end of the file gave bytes\n");
        return 1;
    }
    if (errno_of(part.with_mut([&ctx, &reader](auto run) noexcept {
            return fs::read_full_at(ctx, reader.file.ref(), std::move(run), fs::FileOffset{-1});
        }))
        != EINVAL) {
        fixy::report(fixy::Sink::Err, "read_full_at at a negative offset did not give EINVAL\n");
        return 1;
    }
    // The reads at an offset left the offset of the descriptor at zero.
    if (part.with_mut([&ctx, &reader](auto run) noexcept {
                return fs::read_full(ctx, reader.file.ref(), std::move(run));
            }).value_or(0)
            != 4
        || !part_holds(core::TextView{"0123"}, 4)) {
        fixy::report(fixy::Sink::Err, "read_full_at moved the offset of the descriptor\n");
        return 1;
    }

    Opened<fs::FileOf<WriteAppend>> appender = opened_of(fs::mint_file_at<WriteAppend>(ctx, root, "positioned"));
    if (appender.error_number != 0) {
        fixy::report(fixy::Sink::Err, "mint_file_at WriteAppend failed (errno {})\n", appender.error_number);
        return 1;
    }
    if (fs::set_file_size(ctx, appender.file.ref(), fs::FileOffset{5}).is_err()
        || fs::file_size(ctx, appender.file.ref()).value_or(fs::FileOffset{-1}).raw() != 5
        || fs::write_full(ctx, appender.file.ref(), core::TextView{"ab"}).is_err()) {
        fixy::report(fixy::Sink::Err, "set_file_size did not cut the file of the append open to 5 bytes\n");
        return 1;
    }
    auto whole = fixy::mint_keyed(fixy::fixed_array_owner<std::byte, 16>);
    if (whole.with_mut([&ctx, &reader](auto run) noexcept {
                 return fs::read_full_at(ctx, reader.file.ref(), std::move(run), fs::FileOffset{0});
             }).value_or(0)
            != 7
        || !whole.with_view(
            [&holds_text](auto read) noexcept { return holds_text(read, core::TextView{"01234ab"}); })) {
        fixy::report(fixy::Sink::Err, "the append after the cut did not write at the new end\n");
        return 1;
    }
    if (fs::set_file_size(ctx, appender.file.ref(), fs::FileOffset{9}).is_err()
        || whole.with_mut([&ctx, &reader](auto run) noexcept {
                    return fs::read_full_at(ctx, reader.file.ref(), std::move(run), fs::FileOffset{0});
                }).value_or(0)
               != 9
        || whole.read(7).expect("the buffer holds nine bytes") != std::byte{0}
        || whole.read(8).expect("the buffer holds nine bytes") != std::byte{0}) {
        fixy::report(fixy::Sink::Err, "set_file_size to a larger size did not add zero bytes\n");
        return 1;
    }
    if (errno_of(fs::set_file_size(ctx, appender.file.ref(), fs::FileOffset{-1})) != EINVAL) {
        fixy::report(fixy::Sink::Err, "set_file_size to a negative size did not give EINVAL\n");
        return 1;
    }

    const fs::TemporaryFile empty{};
    if (errno_of(part.with_mut([&ctx, &empty](auto run) noexcept {
            return fs::read_full_at(ctx, empty.ref(), std::move(run), fs::FileOffset{0});
        })) != EBADF
        || errno_of(fs::set_file_size(ctx, empty.ref(), fs::FileOffset{0})) != EBADF) {
        fixy::report(fixy::Sink::Err, "a door at an offset on an empty handle was not refused with EBADF\n");
        return 1;
    }
    return 0;
}

// An exclusive open makes a new file.  A second exclusive open of the same
// name gives EEXIST and leaves the bytes of the first file, so two writers
// never share one file.  After the remove of the name, an exclusive open
// makes a new file again.
[[nodiscard]] int exclusive_open_makes_a_new_file(fs::TemporaryDirectory const& scratch) {
    namespace core = foundation::core;
    using WriteExclusive = fixy::atom::fs::mode<fs::open_mode::WriteExclusive>;
    IoBlockCtx ctx{eff::testing::test()};
    auto opened_root = ::crucible::test::open_planned_root<fs::directory_rights>(ctx, absolute(scratch.path().view()));
    if (opened_root.is_err()) {
        fixy::report(fixy::Sink::Err, "the open of the scratch directory as a planned root failed (errno {})\n",
                     errno_of(opened_root));
        return 1;
    }
    fs::DirectoryHandle const root_handle = std::move(opened_root).expect("the scratch directory opened");
    fs::DirectoryRef<fs::directory_rights> const root = root_handle.ref();
    Opened<fs::FileOf<WriteExclusive>> first = opened_of(fs::mint_file_at<WriteExclusive>(ctx, root, "exclusive"));
    if (first.error_number != 0 || fs::write_full(ctx, first.file.ref(), core::TextView{"abc"}).is_err()) {
        fixy::report(fixy::Sink::Err, "the first exclusive open did not make and write a file (errno {})\n",
                     first.error_number);
        return 1;
    }
    Opened<fs::FileOf<WriteExclusive>> second = opened_of(fs::mint_file_at<WriteExclusive>(ctx, root, "exclusive"));
    if (second.error_number != EEXIST || second.file.is_open()) {
        fixy::report(fixy::Sink::Err, "a second exclusive open of one name gave errno {} and not EEXIST\n",
                     second.error_number);
        return 1;
    }
    Opened<ReadOnlyFile> const reader = opened_of(fs::mint_file_at<fs::read_only>(ctx, root, "exclusive"));
    if (reader.error_number != 0 || fs::file_size(ctx, reader.file.ref()).value_or(fs::FileOffset{-1}).raw() != 3) {
        fixy::report(fixy::Sink::Err, "the refused exclusive open changed the file of the first open\n");
        return 1;
    }
    if (fs::unlink_at(ctx, root, "exclusive").is_err()
        || opened_of(fs::mint_file_at<WriteExclusive>(ctx, root, "exclusive")).error_number != 0) {
        fixy::report(fixy::Sink::Err, "an exclusive open after the remove of the name did not make a file\n");
        return 1;
    }
    return 0;
}

// The loops of the full transfers end when a step moves zero bytes.  Each
// step below moves the count of its plan for its call, and gives enospc after
// kStepLimit calls.  So a loop that does not stop on a zero ends with enospc
// and not with the result of the case.  A full write that the kernel takes
// none of ends with eio, and a full read that gets zero bytes ends at the end
// of the file.
[[nodiscard]] int full_transfers_end_on_a_zero_step() {
    namespace core = foundation::core;
    using foundation::os::Errno;
    using Step = core::Result<std::uint64_t, Errno>;
    constexpr std::size_t kStepLimit = 64;
    constexpr std::size_t kBytes = 5;

    // The step of a plan: first_count on the first call, later_count on each
    // other call, eintr on the call that interrupted_call names, and enospc
    // after the limit.  calls counts the calls.
    std::size_t calls = 0;
    auto const planned_step = [&calls](std::uint64_t first_count, std::uint64_t later_count,
                                       std::size_t interrupted_call) {
        return [&calls, first_count, later_count, interrupted_call](std::size_t, std::size_t) -> Step {
            calls += 1;
            if (calls > kStepLimit) return core::err(Errno::enospc);
            if (calls == interrupted_call) return core::err(Errno::eintr);
            return calls == 1 ? first_count : later_count;
        };
    };

    auto const none_taken = fs::detail::write_full_steps_(kBytes, planned_step(0, 0, 0));
    if (none_taken.err().value_or(Errno{}) != Errno::eio || calls != 1) {
        fixy::report(fixy::Sink::Err, "a full write that the kernel took none of ended with errno {} after {} steps\n",
                     errno_of(none_taken), calls);
        return 1;
    }
    calls = 0;
    auto const part_taken = fs::detail::write_full_steps_(kBytes, planned_step(3, 0, 0));
    if (part_taken.err().value_or(Errno{}) != Errno::eio || calls != 2) {
        fixy::report(fixy::Sink::Err, "a full write with a short first take ended with errno {} after {} steps\n",
                     errno_of(part_taken), calls);
        return 1;
    }
    calls = 0;
    auto const interrupted = fs::detail::write_full_steps_(kBytes, planned_step(0, kBytes, 1));
    if (interrupted.is_err() || calls != 2) {
        fixy::report(fixy::Sink::Err, "a full write after a signal ended with errno {} after {} steps\n",
                     errno_of(interrupted), calls);
        return 1;
    }
    calls = 0;
    auto empty_file = fs::detail::read_full_steps_(kBytes, planned_step(0, 0, 0));
    if (std::move(empty_file).value_or(kBytes) != 0 || calls != 1) {
        fixy::report(fixy::Sink::Err, "a full read of an empty file did not end at its first step\n");
        return 1;
    }
    calls = 0;
    auto short_file = fs::detail::read_full_steps_(kBytes, planned_step(3, 0, 0));
    if (std::move(short_file).value_or(0) != 3 || calls != 2) {
        fixy::report(fixy::Sink::Err, "a full read of a file of three bytes did not end at its end\n");
        return 1;
    }
    return 0;
}

// The open beneath a directory tries again after eagain, which a rename that
// races the lookup of a ".." part gives, and it stops after kBeneathTries
// steps that gave it.  A signal adds a step and no try.  Each other error
// ends the open at once.
[[nodiscard]] int open_beneath_ends_at_the_bound_of_its_tries() {
    namespace core = foundation::core;
    using foundation::os::Errno;
    using Step = core::Result<std::uint64_t, Errno>;
    constexpr std::size_t kTries = fs::detail::kBeneathTries;

    // The step of a plan: eintr on the call that interrupted_call names,
    // eagain on the first raced other calls, and descriptor 7 after them.
    // calls counts the calls.
    std::size_t calls = 0;
    auto const planned_step = [&calls](std::size_t raced, std::size_t interrupted_call) {
        return [&calls, raced, interrupted_call, given = std::size_t{0}]() mutable -> Step {
            calls += 1;
            if (calls == interrupted_call) return core::err(Errno::eintr);
            if (given < raced) {
                given += 1;
                return core::err(Errno::eagain);
            }
            return std::uint64_t{7};
        };
    };

    auto const opened_late = fs::detail::open_beneath_steps_(planned_step(kTries - 1, 0));
    if (opened_late.is_err() || calls != kTries) {
        fixy::report(fixy::Sink::Err, "an open after {} eagain steps ended with errno {} after {} steps\n", kTries - 1,
                     errno_of(opened_late), calls);
        return 1;
    }
    calls = 0;
    auto const raced_out = fs::detail::open_beneath_steps_(planned_step(kTries, 0));
    if (raced_out.err().value_or(Errno{}) != Errno::eagain || calls != kTries) {
        fixy::report(fixy::Sink::Err, "an open after {} eagain steps ended with errno {} after {} steps\n", kTries,
                     errno_of(raced_out), calls);
        return 1;
    }
    calls = 0;
    auto const interrupted = fs::detail::open_beneath_steps_(planned_step(kTries - 1, 1));
    if (interrupted.is_err() || calls != kTries + 1) {
        fixy::report(fixy::Sink::Err, "an open after a signal and {} eagain steps ended with errno {} after {} steps\n",
                     kTries - 1, errno_of(interrupted), calls);
        return 1;
    }
    calls = 0;
    auto const refused = fs::detail::open_beneath_steps_([&calls]() -> Step {
        calls += 1;
        return core::err(Errno::exdev);
    });
    if (refused.err().value_or(Errno{}) != Errno::exdev || calls != 1) {
        fixy::report(fixy::Sink::Err, "an open that the kernel refused ended with errno {} after {} steps\n",
                     errno_of(refused), calls);
        return 1;
    }
    return 0;
}

// The loop of the open doors starts a call again after eintr, with no bound,
// and gives the first value or the first other error.  The call below gives
// eintr two times and then the descriptor 7, or an error.
[[nodiscard]] int restarted_call_ends_at_the_first_other_word() {
    namespace os = foundation::os;
    constexpr long kInterrupted = -static_cast<long>(std::to_underlying(os::Errno::eintr));
    std::size_t calls = 0;
    auto const opened = os::result_of_restarted([&calls] {
        calls += 1;
        return calls <= 2 ? kInterrupted : 7L;
    });
    if (!opened.is_ok_and([](std::uint64_t descriptor) noexcept { return descriptor == 7; }) || calls != 3) {
        fixy::report(fixy::Sink::Err, "a call after two eintr words ended with errno {} after {} calls\n",
                     errno_of(opened), calls);
        return 1;
    }
    calls = 0;
    auto const refused = os::result_of_restarted([&calls] {
        calls += 1;
        return calls == 1 ? kInterrupted : -static_cast<long>(std::to_underlying(os::Errno::enxio));
    });
    if (refused.err().value_or(os::Errno{}) != os::Errno::enxio || calls != 2) {
        fixy::report(fixy::Sink::Err, "a call that the kernel refused ended with errno {} after {} calls\n",
                     errno_of(refused), calls);
        return 1;
    }
    return 0;
}

// The calls under a directory: a new directory, its open, a file under it
// that a View and a TextView fill, a sync of the directory, a whole read, a
// check of an entry and a remove.  The report of
// a failure goes through the Report family.
[[nodiscard]] int calls_under_a_directory(fs::TemporaryDirectory const& scratch) {
    namespace core = foundation::core;
    IoBlockCtx ctx{eff::testing::test()};
    eff::Alloc const alloc = eff::testing::test().alloc;

    auto opened_root = ::crucible::test::open_planned_root<fs::directory_rights>(ctx, absolute(scratch.path().view()));
    if (opened_root.is_err()) {
        fixy::report(fixy::Sink::Err, "the open of the scratch directory as a planned root failed (errno {})\n",
                     errno_of(opened_root));
        return 1;
    }
    fs::DirectoryHandle const root_handle = std::move(opened_root).expect("the scratch directory opened");
    fs::DirectoryRef<fs::directory_rights> const root = root_handle.ref();
    if (auto made = fs::make_directory_at(ctx, root, "objects"); made.is_err()) {
        fixy::report(fixy::Sink::Err, "make_directory_at failed (errno {})\n", errno_of(made));
        return 1;
    }
    if (auto again = fs::make_directory_at(ctx, root, "objects"); errno_of(again) != EEXIST) {
        fixy::report(fixy::Sink::Err, "a second make_directory_at did not give EEXIST\n");
        return 1;
    }
    auto opened_objects = fs::open_directory_at(ctx, root, "objects");
    if (opened_objects.is_err()) {
        fixy::report(fixy::Sink::Err, "open_directory_at failed (errno {})\n", errno_of(opened_objects));
        return 1;
    }
    fs::DirectoryHandle const objects_handle = std::move(opened_objects).expect("the objects directory opened");
    fs::DirectoryRef<fs::directory_rights> const objects = objects_handle.ref();

    Opened<fs::FileOf<WriteTruncate>> writer = opened_of(fs::mint_file_at<WriteTruncate>(ctx, objects, "ab"));
    if (writer.error_number != 0) {
        fixy::report(fixy::Sink::Err, "mint_file_at WriteTruncate failed (errno {})\n", writer.error_number);
        return 1;
    }
    core::FixedArray<std::byte, 3> bytes{};
    bytes.fill(std::byte{'x'});
    if (fs::write_full(ctx, writer.file.ref(), bytes.view()).is_err()
        || fs::write_full(ctx, writer.file.ref(), core::TextView{"yz"}).is_err()) {
        fixy::report(fixy::Sink::Err, "a write_full of a View or of a TextView failed\n");
        return 1;
    }
    writer.file = fs::FileOf<WriteTruncate>{};
    if (fs::sync<fs::sync_op::FsyncParentDir>(ctx, objects).is_err()) {
        fixy::report(fixy::Sink::Err, "the fsync of the directory failed\n");
        return 1;
    }
    if (fs::has_entry_at(ctx, objects, "ab.tmp").value_or(true)
        || !fs::has_entry_at(ctx, objects, "ab").value_or(false)) {
        fixy::report(fixy::Sink::Err, "has_entry_at did not see the file\n");
        return 1;
    }

    core::GrowText text = core::mint_grow_text(64);
    if (fs::read_whole_at(ctx, alloc, objects, "ab", text).value_or(0) != 5
        || !text.with_view([](core::TextView read) noexcept { return read == core::TextView{"xxxyz"}; })) {
        fixy::report(fixy::Sink::Err, "read_whole_at did not give the five bytes of the file\n");
        return 1;
    }
    core::GrowText small = core::mint_grow_text(4);
    if (errno_of(fs::read_whole_at(ctx, alloc, objects, "ab", small)) != EFBIG) {
        fixy::report(fixy::Sink::Err, "read_whole_at into a text that is too small did not give EFBIG\n");
        return 1;
    }
    if (fs::unlink_at(ctx, objects, "ab").is_err() || fs::has_entry_at(ctx, objects, "ab").value_or(true)) {
        fixy::report(fixy::Sink::Err, "unlink_at did not remove the file\n");
        return 1;
    }

    // A path with a directory part: each door opens the part beneath root,
    // and acts on the final name in it.  The mint and the unlink name two
    // directory parts, and a ".." part that stays inside root is permitted.
    if (fs::make_directory_at(ctx, root, "objects/inner/").is_err()
        || !fs::has_entry_at(ctx, root, "objects/inner").value_or(false)) {
        fixy::report(fixy::Sink::Err, "make_directory_at of objects/inner/ did not make the directory\n");
        return 1;
    }
    Opened<fs::FileOf<WriteCreate>> nested = opened_of(fs::mint_file_at<WriteCreate>(ctx, root, "objects/inner/moved"));
    if (nested.error_number != 0) {
        fixy::report(fixy::Sink::Err, "mint_file_at of objects/inner/moved failed (errno {})\n", nested.error_number);
        return 1;
    }
    nested.file = fs::FileOf<WriteCreate>{};
    if (!fs::has_entry_at(ctx, objects, "inner/moved").value_or(false)
        || fs::unlink_at(ctx, root, "objects/inner/../inner/moved").is_err()
        || fs::has_entry_at(ctx, objects, "inner/moved").value_or(true)) {
        fixy::report(fixy::Sink::Err, "a mint or an unlink under a directory part did not act on its entry\n");
        return 1;
    }
    return 0;
}

// /proc/self is a symbolic link on each Linux host.  An open under a
// directory does not follow a symbolic link at the last part of its path.
// A kernel with OPENAT2_REGULAR refuses the link with EFTYPE in the open, and
// an older kernel gives ELOOP.  The link is an entry of its directory.
[[nodiscard]] int open_under_a_directory_refuses_a_symbolic_link() {
    bool const is_refused_in_the_open =
        foundation::os::judge_flag(foundation::os::KernelFlag::open_regular_only, foundation::os::running_kernel())
        == foundation::os::FlagVerdict::admitted;
    int const link_error = is_refused_in_the_open ? std::to_underlying(foundation::os::Errno::eftype) : ELOOP;
    IoBlockCtx ctx{eff::testing::test()};
    auto opened_proc = ::crucible::test::open_planned_root<fs::read_root_rights>(ctx, absolute("/proc"));
    if (opened_proc.is_err()) {
        fixy::report(fixy::Sink::Err, "the open of /proc as a planned root failed (errno {})\n", errno_of(opened_proc));
        return 1;
    }
    fs::ReadRootHandle const proc_handle = std::move(opened_proc).expect("/proc opened");
    fs::DirectoryRef<fs::read_root_rights> const proc = proc_handle.ref();
    if (opened_of(fs::mint_file_at<fs::read_only>(ctx, proc, "self")).error_number != link_error) {
        fixy::report(fixy::Sink::Err, "mint_file_at followed the symbolic link /proc/self\n");
        return 1;
    }
    if (!fs::has_entry_at(ctx, proc, "self").value_or(false)) {
        fixy::report(fixy::Sink::Err, "has_entry_at did not see the symbolic link /proc/self\n");
        return 1;
    }
    return 0;
}

// The bytes of the file that read_past_the_room_gives_enomem reads, and the
// room of the address space of its child: the text of the read grows past the
// room long before the end of the file.
constexpr std::int64_t kLargeFileBytes = std::int64_t{64} << 20;
constexpr std::size_t kReadRoomBytes = std::size_t{8} << 20;

// A whole read of a file that the host cannot hold gives enomem, and the
// process goes on.  The file has kLargeFileBytes zero bytes, and holds no
// block of the disk: set_file_size gives the size with no write.  The read
// runs in a child under an address-space limit of kReadRoomBytes more than its
// size (limit_address_space of fixy/os/Process.h), so the growth of the text
// fails long before the end of the file, with no touch of the memory of the
// host.  The child exits with the code 0 when the read gives enomem.  The text
// has no maximum of its own, as a reader of a file with no stated size has.
[[nodiscard]] int read_past_the_room_gives_enomem(fs::TemporaryDirectory const& scratch) {
    namespace core = foundation::core;
    namespace fp = fixy::process;
    IoBlockCtx ctx{eff::testing::test()};
    fixy::TestRunnerCtx const test{eff::testing::test()};
    eff::Alloc const alloc = eff::testing::test().alloc;

    auto opened_root = ::crucible::test::open_planned_root<fs::directory_rights>(ctx, absolute(scratch.path().view()));
    if (opened_root.is_err()) {
        fixy::report(fixy::Sink::Err, "the open of the scratch directory as a planned root failed (errno {})\n",
                     errno_of(opened_root));
        return 1;
    }
    fs::DirectoryHandle const root_handle = std::move(opened_root).expect("the scratch directory opened");
    fs::DirectoryRef<fs::directory_rights> const root = root_handle.ref();
    {
        Opened<fs::FileOf<WriteCreate>> large = opened_of(fs::mint_file_at<WriteCreate>(ctx, root, "large"));
        if (large.error_number != 0
            || fs::set_file_size(ctx, large.file.ref(), fs::FileOffset{kLargeFileBytes}).is_err()) {
            fixy::report(fixy::Sink::Err, "the file of {} bytes was not made (errno {})\n", kLargeFileBytes,
                         large.error_number);
            return 1;
        }
    }

    auto const read_in_room = [&ctx, &test, alloc, root](fp::ForkedChild const& forked) noexcept {
        if (fp::limit_address_space(test, forked, core::ByteCount{kReadRoomBytes}).is_err()) {
            fp::exit_now(test, 2);
        }
        core::GrowText text = core::mint_grow_text(fixy::max_of<std::size_t>);
        auto const read = fs::read_whole_at(ctx, alloc, root, "large", text);
        fp::exit_now(test, read.err().value_or(foundation::os::Errno{}) == foundation::os::Errno::enomem ? 0 : 1);
    };
    fp::Child child = fp::spawn_child(test, read_in_room).expect("the test starts a child");
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (!report.is_exit_with(0)) {
        fixy::report(fixy::Sink::Err, "a read past the room of the address space did not give ENOMEM:\n{}\n",
                     report.output());
        return 1;
    }
    if (fs::unlink_at(ctx, root, "large").is_err()) {
        fixy::report(fixy::Sink::Err, "unlink_at did not remove the large file\n");
        return 1;
    }
    return 0;
}

// The entry check of a path under a root directory follows a symbolic link in
// a middle part that stays under the root, such as "self" of /proc.  It sees
// an entry that exists, sees no entry for a name that no directory holds, and
// gives the error of the kernel for a path that does not resolve.
[[nodiscard]] int has_entry_reads_a_path_under_a_root() {
    IoBlockCtx ctx{eff::testing::test()};
    fs::ReadRootHandle const proc_handle =
        ::crucible::test::open_planned_root<fs::read_root_rights>(ctx, absolute("/proc")).expect("/proc opened");
    fs::DirectoryRef<fs::read_root_rights> const proc = proc_handle.ref();
    if (!fs::has_entry_at(ctx, proc, "self/status").value_or(false)) {
        fixy::report(fixy::Sink::Err, "has_entry_at did not see /proc/self/status\n");
        return 1;
    }
    if (fs::has_entry_at(ctx, proc, "self/no-such-entry").value_or(true)) {
        fixy::report(fixy::Sink::Err, "has_entry_at saw an entry that does not exist\n");
        return 1;
    }
    if (fs::has_entry_at(ctx, proc, "self/status/below-a-file").err().value_or(foundation::os::Errno{})
        != foundation::os::Errno::enotdir) {
        fixy::report(fixy::Sink::Err, "has_entry_at under a file did not give ENOTDIR\n");
        return 1;
    }
    return 0;
}

// The mint of a set opens each planned root at its absolute path.  The
// sanitizer of an absolute path refuses a relative text and a ".." part, so no
// path that it gives reads the current directory or climbs out of its root.
[[nodiscard]] int root_door_takes_only_an_absolute_path() {
    IoBlockCtx ctx{eff::testing::test()};
    if (::crucible::test::open_planned_root<fs::read_root_rights>(ctx, fixy::absolute_path("/proc")).is_err()) {
        fixy::report(fixy::Sink::Err, "the open of /proc as a planned root failed\n");
        return 1;
    }
    // /proc/self is an ordinary symbolic link, and the open of a root follows
    // it, also at the last part of its path, so the root is the directory of
    // the process.
    if (errno_of(::crucible::test::open_planned_root<fs::read_root_rights>(ctx, fixy::absolute_path("/proc/self")))
        != 0) {
        fixy::report(fixy::Sink::Err, "the open of a planned root did not follow the link /proc/self\n");
        return 1;
    }
    auto const refusal_of = [](fixy::TextView text) noexcept {
        return fixy::sanitize_absolute_path(fixy::mint_tagged<src::External>(text))
            .match([](fixy::AbsolutePath) noexcept { return fixy::PathTraversalError::Empty; },
                   [](fixy::PathTraversalError error) noexcept { return error; });
    };
    if (refusal_of("proc/self") != fixy::PathTraversalError::CandidateNotAbsolute
        || refusal_of("/proc/../etc") != fixy::PathTraversalError::DotDotComponent
        || refusal_of("") != fixy::PathTraversalError::Empty) {
        fixy::report(fixy::Sink::Err, "sanitize_absolute_path gave a wrong refusal\n");
        return 1;
    }
    bool const is_kept = fixy::sanitize_absolute_path(fixy::mint_tagged<src::External>(fixy::TextView{"/proc/self"}))
                             .is_ok_and([](fixy::AbsolutePath const& path) noexcept {
                                 return path.value().c_text().view() == fixy::TextView{"/proc/self"};
                             });
    if (!is_kept) {
        fixy::report(fixy::Sink::Err, "sanitize_absolute_path did not keep the characters\n");
        return 1;
    }
    return 0;
}

// A root of a reader looks up a path beneath it and lists its entries, with
// the rights lookup and list alone.  A restrict of its borrow gives fewer
// rights, and the lookup still works through it.
[[nodiscard]] int read_root_looks_up_and_lists(fixy::TestRunnerCtx const& test) {
    fs::ReadRootHandle const proc =
        ::crucible::test::open_planned_root<fs::read_root_rights>(test, fixy::absolute_path("/proc"))
            .expect("/proc opens");
    if (!fs::has_entry_at(test, proc.ref(), "self/status").value_or(false)) {
        fixy::report(fixy::Sink::Err, "a root of a reader did not see /proc/self/status\n");
        return 1;
    }
    std::size_t listed = 0;
    bool const is_listed =
        fs::for_each_entry(test, proc.ref(), [&listed](foundation::os::DirectoryEntry const&) noexcept {
            ++listed;
            return foundation::os::Visit::proceed;
        }).is_ok();
    if (!is_listed || listed == 0) {
        fixy::report(fixy::Sink::Err, "a root of a reader did not list /proc\n");
        return 1;
    }
    fs::DirectoryRef<fixy::os::RightSet::lookup> const lookup = proc.ref().restrict<fixy::os::RightSet::lookup>();
    if (!fs::has_entry_at(test, lookup, "self/status").value_or(false)) {
        fixy::report(fixy::Sink::Err, "the restricted borrow of a root did not see /proc/self/status\n");
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    fixy::TestRunnerCtx const test{eff::testing::test()};
    fixy::Result<fs::TemporaryDirectory, foundation::os::Errno> made = crucible::test::make_scratch_directory(test);
    if (made.is_err()) {
        fixy::report(fixy::Sink::Err, "[skipped] cannot make a scratch directory under /tmp (errno {})\n",
                     errno_of(made));
        return 0;
    }
    fs::TemporaryDirectory const scratch = std::move(made).expect("the scratch directory is made");
    if (const int rc = mint_file_writes_the_bytes(scratch); rc != 0) return rc;
    if (const int rc = dirfd_opens_and_flushes_the_entry(scratch); rc != 0) return rc;
    if (const int rc = full_reads_and_writes_round_trip(scratch); rc != 0) return rc;
    if (const int rc = reads_at_an_offset_and_sets_the_size(scratch); rc != 0) return rc;
    if (const int rc = exclusive_open_makes_a_new_file(scratch); rc != 0) return rc;
    if (const int rc = full_transfers_end_on_a_zero_step(); rc != 0) return rc;
    if (const int rc = open_beneath_ends_at_the_bound_of_its_tries(); rc != 0) return rc;
    if (const int rc = restarted_call_ends_at_the_first_other_word(); rc != 0) return rc;
    if (const int rc = calls_under_a_directory(scratch); rc != 0) return rc;
    if (const int rc = read_past_the_room_gives_enomem(scratch); rc != 0) return rc;
    if (const int rc = open_under_a_directory_refuses_a_symbolic_link(); rc != 0) return rc;
    if (const int rc = has_entry_reads_a_path_under_a_root(); rc != 0) return rc;
    if (const int rc = root_door_takes_only_an_absolute_path(); rc != 0) return rc;
    if (const int rc = read_root_looks_up_and_lists(test); rc != 0) return rc;
    return 0;
}
