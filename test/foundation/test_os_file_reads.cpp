// Tests of the scoped read of foundation/os/FileReads.h.
//
// The reads of /proc/self/auxv in rooms of 7 bytes give the bytes that
// read_file gives, and so do the reads into arrays.  The value of a body comes
// out of the door, and a body with no value gives the unit.  The open of a
// missing file gives enoent and calls no body.  The open file adds one entry
// to /proc/self/fd during the body, and the door closes it after the body, so
// many scoped reads leave the count of the open descriptors as it was.

#include <foundation/os/Directory.h>
#include <foundation/os/File.h>
#include <foundation/os/FileReads.h>

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The context of the test, whose tags the doors take.
constexpr ::foundation::effects::Test kTest = ::foundation::effects::testing::test();

// The bytes of a read of a whole file.
using FileBytes = core::FixedText<4096>;

// Reads the rest of the file of reads into bytes, in rooms of 7 bytes.  True
// when each read succeeded and the bytes fit.
[[nodiscard]] bool read_in_rooms(os::FileReads& reads, FileBytes& bytes) noexcept {
    core::FixedText<7> room{};
    while (true) {
        room.clear();
        std::size_t count = 0;
        bool has_failed = false;
        reads.read_after(room).match([&count](std::size_t taken) noexcept { count = taken; },
                                     [&has_failed](os::Errno) noexcept { has_failed = true; });
        if (has_failed) return false;
        if (count == 0) return true;
        if (count != room.size() || bytes.append(room.view()).is_err()) return false;
    }
}

// The count of the open descriptors of the process: the entries of
// /proc/self/fd.  The listing holds one descriptor of its own, so the count
// includes it each time.
[[nodiscard]] std::size_t count_open_descriptors() noexcept {
    std::size_t count = 0;
    bool const is_listed = os::for_each_entry(kTest.io, kTest.block, kTest.nondet, "/proc/self/fd",
                                              [&count](os::DirectoryEntry const&) noexcept {
                                                  ++count;
                                                  return os::Visit::proceed;
                                              })
                               .is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_listed);
    return count;
}

// The reads in rooms of 7 bytes give the bytes of read_file.  The vector
// holds pairs of words of 8 bytes, so each room cuts a word.  A read after a
// full room gives zero and leaves the room as it was.
void test_reads_a_file_in_rooms() {
    FileBytes whole{};
    CRUCIBLE_FATAL_INVARIANT(os::read_file(kTest.io, kTest.block, "/proc/self/auxv", whole).is_ok());
    FileBytes in_rooms{};
    auto read = [&in_rooms](os::FileReads& reads) noexcept { return read_in_rooms(reads, in_rooms); };
    core::Result<bool, os::Errno> const reads = os::with_file_reads(kTest.io, kTest.block, "/proc/self/auxv", read);
    CRUCIBLE_FATAL_INVARIANT(reads.is_ok_and([](bool is_whole) { return is_whole; }) && whole.size() > 0);
    CRUCIBLE_FATAL_INVARIANT(in_rooms.view() == whole.view());
    auto full_room = [](os::FileReads& file) noexcept {
        core::FixedText<2> room{};
        bool const is_filled = room.append(core::TextView{"ab"}).is_ok();
        return is_filled && file.read_after(room).is_ok_and([](std::size_t count) { return count == 0; })
            && room.view() == core::TextView{"ab"};
    };
    core::Result<bool, os::Errno> const full = os::with_file_reads(kTest.io, kTest.block, "/proc/self/auxv", full_room);
    CRUCIBLE_FATAL_INVARIANT(full.is_ok_and([](bool is_kept) { return is_kept; }));
}

// True when bytes are the characters of text.
[[nodiscard]] bool has_text(core::View<std::uint8_t const> bytes, core::TextView text) noexcept {
    FileBytes characters{};
    for (std::uint8_t const byte : bytes) {
        if (characters.append(core::bit_cast<char>(byte)).is_err()) return false;
    }
    return characters.view() == text;
}

// The array of the next bytes holds the bytes of read_file, and a second array
// goes on after the first one.  An array of more bytes than the file has left
// gives enodata, and an array of no bytes is empty.
void test_reads_bytes_into_an_array() {
    FileBytes whole{};
    CRUCIBLE_FATAL_INVARIANT(os::read_file(kTest.io, kTest.block, "/proc/self/auxv", whole).is_ok());
    CRUCIBLE_FATAL_INVARIANT(whole.size() > 16);
    std::size_t const rest = whole.size() - 7;
    auto read = [&whole, rest](os::FileReads& reads) noexcept {
        auto const first = reads.read_bytes(kTest.alloc, core::ByteCount{7}).expect("the file has seven bytes");
        auto const second = reads.read_bytes(kTest.alloc, core::ByteCount{rest}).expect("the rest of the file");
        auto const none = reads.read_bytes(kTest.alloc, core::ByteCount{0}).expect("an array of no bytes");
        core::TextView const text = whole.view();
        return has_text(first.view(), text.window(0, 7).expect("the first seven bytes"))
            && has_text(second.view(), text.window(7, rest).expect("the bytes after them")) && none.size() == 0;
    };
    CRUCIBLE_FATAL_INVARIANT(
        os::with_file_reads(kTest.io, kTest.block, "/proc/self/auxv", read).is_ok_and([](bool is_whole) {
            return is_whole;
        }));
    auto read_past_the_end = [&whole](os::FileReads& reads) noexcept {
        return reads.read_bytes(kTest.alloc, core::ByteCount{whole.size() + 1}).is_err_and([](os::Errno error) {
            return error == os::Errno::enodata;
        });
    };
    CRUCIBLE_FATAL_INVARIANT(
        os::with_file_reads(kTest.io, kTest.block, "/proc/self/auxv", read_past_the_end).is_ok_and([](bool is_refused) {
            return is_refused;
        }));
}

// The value of the body comes out of the door, and a body with no value
// gives the unit.
void test_gives_the_value_of_the_body() {
    auto answer = [](os::FileReads&) noexcept { return 42; };
    core::Result<int, os::Errno> const value = os::with_file_reads(kTest.io, kTest.block, "/proc/self/auxv", answer);
    CRUCIBLE_FATAL_INVARIANT(value.is_ok_and([](int given) { return given == 42; }));
    auto ignore = [](os::FileReads&) noexcept {};
    bool const has_unit = os::with_file_reads(kTest.io, kTest.block, "/proc/self/auxv", ignore).is_ok();
    CRUCIBLE_FATAL_INVARIANT(has_unit);
}

// The open of a missing file gives enoent, and the door calls no body.
void test_gives_the_error_of_the_open() {
    bool is_called = false;
    auto mark = [&is_called](os::FileReads&) noexcept { is_called = true; };
    core::Result<core::Unit, os::Errno> const opened =
        os::with_file_reads(kTest.io, kTest.block, "/proc/self/no-such-file", mark);
    CRUCIBLE_FATAL_INVARIANT(opened.is_err_and([](os::Errno error) { return error == os::Errno::enoent; }));
    CRUCIBLE_FATAL_INVARIANT(!is_called);
}

// The open file adds one open descriptor during the body, and the door
// closes it after the body.  The host admits many more open descriptors than
// the loop opens, so the test counts them in place of a limit.
void test_closes_the_file_after_the_body() {
    std::size_t const before = count_open_descriptors();
    std::size_t during = 0;
    auto count = [&during](os::FileReads&) noexcept { during = count_open_descriptors(); };
    bool const is_read = os::with_file_reads(kTest.io, kTest.block, "/proc/self/auxv", count).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_read && during == before + 1);
    auto ignore = [](os::FileReads&) noexcept {};
    for (int round = 0; round < 1000; ++round) {
        bool const is_open = os::with_file_reads(kTest.io, kTest.block, "/proc/self/auxv", ignore).is_ok();
        CRUCIBLE_FATAL_INVARIANT(is_open);
    }
    CRUCIBLE_FATAL_INVARIANT(count_open_descriptors() == before);
}

}  // namespace

int main() {
    test_reads_a_file_in_rooms();
    test_reads_bytes_into_an_array();
    test_gives_the_value_of_the_body();
    test_gives_the_error_of_the_open();
    test_closes_the_file_after_the_body();
    return 0;
}
