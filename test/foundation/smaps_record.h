#pragma once

// The record of one mapping of the test process in /proc/self/smaps: its
// addresses, its resident bytes (Rss), its bytes of anonymous huge pages
// (AnonHugePages), and its huge page advice from the line VmFlags.  The flag
// "hg" is MADV_HUGEPAGE and the flag "nh" is MADV_NOHUGEPAGE.
//
//   record_of_mapping(test, address)   the record that holds the address, or
//                                      none when no record holds it
//   advice_of_mapping(test, address)   the advice of that record, or
//                                      no_record
//   bytes_with_advice(test, advice)    the bytes of each record with the advice,
//                                      mapped and held
//   resident_bytes_in(test, range)     the resident bytes of each record that
//                                      starts in the range
//   anonymous_bytes_held(test)         the anonymous bytes of the process,
//                                      resident and in the swap
//   for_each_mapping(test, body)       calls body with each record
//
// The kernel takes resident pages of a process away when the host has little free
// memory.  It drops a page of a file, and it moves an anonymous page to the swap.  So
// the resident bytes of a process can fall while a test adds pages.
// anonymous_bytes_held reads no page of a file and counts the pages in the swap too,
// so only the calls and the writes of the process change its answer.
//
// The kernel joins two neighbor mappings of the same flags into one record,
// so the record of a mapping can start before its first byte and end after
// its last byte.  A store and a populate change no advice, so a test reads the
// advice after the call that gave it.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Text.h>
#include <foundation/os/File.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

// The advice of a mapping.  A mapping that no advice changed has none.
enum class MappingAdvice : std::uint8_t {
    no_record,
    none,
    huge,
    no_huge
};

// The addresses of one record: its first byte and the byte after its last.
struct MappingRange {
    std::uint64_t first = 0;
    std::uint64_t end = 0;
};

// The fields of one record that the tests read.
struct MappingRecord {
    MappingRange range{};
    std::uint64_t resident_bytes = 0;
    std::uint64_t anonymous_bytes = 0;
    std::uint64_t swapped_bytes = 0;
    std::uint64_t anonymous_huge_bytes = 0;
    MappingAdvice advice = MappingAdvice::none;
};

// The text of /proc/self/smaps.  A record is about 1 KiB of text, so the
// capacity holds some thousand mappings.
inline constexpr std::size_t kSmapsBytes = std::size_t{4} << 20;
inline constinit ::foundation::core::FixedText<kSmapsBytes> smaps_text{};

// The advice of the flags of one VmFlags line.  Each flag is two letters
// after a space, so " nh" matches only the flag nh.
[[nodiscard]] constexpr MappingAdvice advice_of_flags(::foundation::core::TextView flags) noexcept {
    if (::foundation::core::find(flags, ::foundation::core::TextView{" nh"}).is_some()) return MappingAdvice::no_huge;
    if (::foundation::core::find(flags, ::foundation::core::TextView{" hg"}).is_some()) return MappingAdvice::huge;
    return MappingAdvice::none;
}

// The addresses of the record that the line opens: the hexadecimal texts
// before and after the first '-' of a line "first-end perms offset device
// inode path".  A line of a key, such as "VmFlags: rd mr", opens no record.
[[nodiscard]] constexpr ::foundation::core::Option<MappingRange>
record_range_of(::foundation::core::TextView line) noexcept {
    namespace core = ::foundation::core;
    return core::find(line, '-').and_then([line](std::size_t dash) noexcept {
        core::TextView const rest = line.suffix_after(dash + 1);
        core::TextView const end_text = rest.prefix_up_to(core::find(rest, ' ').value_or(rest.size()));
        return core::parse_hex<std::uint64_t>(line.prefix_up_to(dash))
            .ok()
            .and_then([end_text](std::uint64_t first) noexcept {
                return core::parse_hex<std::uint64_t>(end_text).ok().map(
                    [first](std::uint64_t end) noexcept { return MappingRange{.first = first, .end = end}; });
            });
    });
}

// The bytes of a line "KEY   count kB", or none for a line of another key.
[[nodiscard]] constexpr ::foundation::core::Option<std::uint64_t>
bytes_of_line(::foundation::core::TextView line, ::foundation::core::TextView key) noexcept {
    namespace core = ::foundation::core;
    if (!core::starts_with(line, key)) return core::none;
    core::TextView rest = line.suffix_after(key.size());
    std::size_t spaces = 0;
    for (char const character : rest) {
        if (character != ' ') break;
        ++spaces;
    }
    rest = rest.suffix_after(spaces);
    core::TextView const digits = rest.prefix_up_to(core::find(rest, ' ').value_or(rest.size()));
    return core::parse<std::uint64_t>(digits).ok().map(
        [](std::uint64_t kibibytes) noexcept { return kibibytes << 10; });
}

// Calls body with each record of the file, in the order of the addresses.  The
// line VmFlags ends a record.  The test ends when the file does not read or
// fills the text.  Complexity: O(n) in the bytes of the file.
template <class Body>
void for_each_mapping(::fixy::TestRunnerCtx const& test, Body const& body) noexcept {
    namespace core = ::foundation::core;
    CRUCIBLE_TEST_ASSERT(
        test, ::foundation::os::read_file(test.cap().io, test.cap().block, "/proc/self/smaps", smaps_text).is_ok());
    CRUCIBLE_TEST_ASSERT(test, smaps_text.size() < kSmapsBytes);
    core::TextView rest = smaps_text.view();
    MappingRecord record{};
    while (rest.size() != 0) {
        std::size_t const line_size = core::find(rest, '\n').value_or(rest.size());
        core::TextView const line = rest.prefix_up_to(line_size);
        rest = rest.suffix_after(line_size + 1);
        core::Option<MappingRange> range = record_range_of(line);
        if (range.is_some()) {
            record = MappingRecord{.range = std::move(range).value_or(MappingRange{})};
            continue;
        }
        record.resident_bytes = bytes_of_line(line, core::TextView{"Rss:"}).value_or(record.resident_bytes);
        record.anonymous_bytes = bytes_of_line(line, core::TextView{"Anonymous:"}).value_or(record.anonymous_bytes);
        record.swapped_bytes = bytes_of_line(line, core::TextView{"Swap:"}).value_or(record.swapped_bytes);
        record.anonymous_huge_bytes =
            bytes_of_line(line, core::TextView{"AnonHugePages:"}).value_or(record.anonymous_huge_bytes);
        if (!core::starts_with(line, core::TextView{"VmFlags:"})) continue;
        record.advice = advice_of_flags(line);
        body(record);
    }
}

// The record that holds ADDRESS.  Complexity: O(n) in the bytes of the file.
[[nodiscard]] inline ::foundation::core::Option<MappingRecord> record_of_mapping(::fixy::TestRunnerCtx const& test,
                                                                                 std::uint64_t address) noexcept {
    ::foundation::core::Option<MappingRecord> found{};
    for_each_mapping(test, [&found, address](MappingRecord const& record) noexcept {
        if (record.range.first <= address && address < record.range.end) found = ::foundation::core::some(record);
    });
    return found;
}

// The anonymous bytes that the kernel holds for the process, resident and in the swap.
// The text of the file takes pages of the process at its first read, so a test reads the
// count one time before the first one that it keeps.  Complexity: O(n) in the bytes of
// the file.
[[nodiscard]] inline std::uint64_t anonymous_bytes_held(::fixy::TestRunnerCtx const& test) noexcept {
    std::uint64_t bytes = 0;
    for_each_mapping(test, [&bytes](MappingRecord const& record) noexcept {
        bytes += record.anonymous_bytes + record.swapped_bytes;
    });
    return bytes;
}

// The bytes of each mapping of the process with the advice, and the ones that the
// kernel holds for them, resident or in the swap.
struct AdvisedBytes {
    std::uint64_t mapped = 0;
    std::uint64_t held = 0;
};

// Complexity: O(n) in the bytes of the file.
[[nodiscard]] inline AdvisedBytes bytes_with_advice(::fixy::TestRunnerCtx const& test, MappingAdvice advice) noexcept {
    AdvisedBytes bytes{};
    for_each_mapping(test, [&bytes, advice](MappingRecord const& record) noexcept {
        if (record.advice != advice) return;
        bytes.mapped += record.range.end - record.range.first;
        bytes.held += record.resident_bytes + record.swapped_bytes;
    });
    return bytes;
}

// The resident bytes of each record that starts in the range.  Complexity: O(n) in the
// bytes of the file.
[[nodiscard]] inline std::uint64_t resident_bytes_in(::fixy::TestRunnerCtx const& test,
                                                     MappingRange const& wanted) noexcept {
    std::uint64_t bytes = 0;
    for_each_mapping(test, [&bytes, &wanted](MappingRecord const& record) noexcept {
        if (wanted.first <= record.range.first && record.range.first < wanted.end) bytes += record.resident_bytes;
    });
    return bytes;
}

// The advice of the record that holds ADDRESS.  Complexity: O(n) in the
// bytes of the file.
[[nodiscard]] inline MappingAdvice advice_of_mapping(::fixy::TestRunnerCtx const& test,
                                                     std::uint64_t address) noexcept {
    return record_of_mapping(test, address)
        .map([](MappingRecord record) noexcept { return record.advice; })
        .value_or(MappingAdvice::no_record);
}

}  // namespace crucible::test
