#pragma once

// The huge page advice of one mapping of the test process, from the VmFlags
// line of its record in /proc/self/smaps.  The flag "hg" is MADV_HUGEPAGE and
// the flag "nh" is MADV_NOHUGEPAGE.
//
//   advice_of_mapping(test, address)   the advice of the mapping that holds
//                                      the address, or no_record when no
//                                      record of the file holds it
//
// The kernel joins two neighbor mappings of the same flags into one record,
// so the record of a mapping can start before its first byte.  A store and a
// populate change no advice, so a test reads the advice after the call that
// gave it.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Text.h>
#include <foundation/os/File.h>

#include <cstddef>
#include <cstdint>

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

// The advice of the mapping that holds ADDRESS.  The test ends when the file
// does not read or fills the text.  Complexity: O(n) in the bytes of the
// file.
[[nodiscard]] inline MappingAdvice advice_of_mapping(::fixy::TestRunnerCtx const& test,
                                                     std::uint64_t address) noexcept {
    namespace core = ::foundation::core;
    CRUCIBLE_TEST_ASSERT(
        test, ::foundation::os::read_file(test.cap().io, test.cap().block, "/proc/self/smaps", smaps_text).is_ok());
    CRUCIBLE_TEST_ASSERT(test, smaps_text.size() < kSmapsBytes);
    core::TextView rest = smaps_text.view();
    bool is_in_record = false;
    while (rest.size() != 0) {
        std::size_t const line_size = core::find(rest, '\n').value_or(rest.size());
        core::TextView const line = rest.prefix_up_to(line_size);
        rest = rest.suffix_after(line_size + 1);
        core::Option<MappingRange> const range = record_range_of(line);
        if (range.is_some()) {
            is_in_record = range.is_some_and([address](MappingRange const& record) noexcept {
                return record.first <= address && address < record.end;
            });
            continue;
        }
        if (is_in_record && core::starts_with(line, core::TextView{"VmFlags:"})) return advice_of_flags(line);
    }
    return MappingAdvice::no_record;
}

}  // namespace crucible::test
