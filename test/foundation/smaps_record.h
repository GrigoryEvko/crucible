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

// The record that holds ADDRESS.  The test ends when the file does not read
// or fills the text.  Complexity: O(n) in the bytes of the file.
[[nodiscard]] inline ::foundation::core::Option<MappingRecord> record_of_mapping(::fixy::TestRunnerCtx const& test,
                                                                                 std::uint64_t address) noexcept {
    namespace core = ::foundation::core;
    CRUCIBLE_TEST_ASSERT(
        test, ::foundation::os::read_file(test.cap().io, test.cap().block, "/proc/self/smaps", smaps_text).is_ok());
    CRUCIBLE_TEST_ASSERT(test, smaps_text.size() < kSmapsBytes);
    core::TextView rest = smaps_text.view();
    bool is_in_record = false;
    MappingRecord record{};
    while (rest.size() != 0) {
        std::size_t const line_size = core::find(rest, '\n').value_or(rest.size());
        core::TextView const line = rest.prefix_up_to(line_size);
        rest = rest.suffix_after(line_size + 1);
        core::Option<MappingRange> range = record_range_of(line);
        if (range.is_some()) {
            if (is_in_record) break;
            is_in_record = range.is_some_and([address](MappingRange const& opened) noexcept {
                return opened.first <= address && address < opened.end;
            });
            record.range = std::move(range).value_or(MappingRange{});
            continue;
        }
        if (!is_in_record) continue;
        record.resident_bytes = bytes_of_line(line, core::TextView{"Rss:"}).value_or(record.resident_bytes);
        record.anonymous_huge_bytes =
            bytes_of_line(line, core::TextView{"AnonHugePages:"}).value_or(record.anonymous_huge_bytes);
        if (core::starts_with(line, core::TextView{"VmFlags:"})) record.advice = advice_of_flags(line);
    }
    if (!is_in_record) return core::none;
    return core::Option<MappingRecord>::some(record);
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
