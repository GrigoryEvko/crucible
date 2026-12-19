// Tests of the doors of a directory listing of foundation/os/Directory.h.
//
// The walk of the records: crafted bytes in the layout of getdents64 give
// each entry with its name, its type and its inode number, skip "." and "..",
// and each record that breaks the layout ends the walk with the check that
// failed.  The streaming door lists /proc/self with the types of its entries,
// stops when the visitor asks, gives the open step for a missing directory
// and for a file, and holds one descriptor during its visits and none after
// them, counted in /proc/self/fd.  The sorted door gives the
// entries in the byte order of their names, stops at its bound with the
// capacity step, and gives the open step.  The name of an entry is a part of
// a path with no check.

#include <foundation/os/Directory.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>

#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/List.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The context of the test, whose tags the doors take.
constexpr ::foundation::effects::Test kTest = ::foundation::effects::testing::test();

// The type bytes of getdents64 (DT_UNKNOWN, DT_DIR, DT_REG and DT_LNK), and
// a byte that names no type.
constexpr std::uint8_t kUnknownByte = 0;
constexpr std::uint8_t kDirectoryByte = 4;
constexpr std::uint8_t kRegularByte = 8;
constexpr std::uint8_t kLinkByte = 10;
constexpr std::uint8_t kNoTypeByte = 3;

// The bytes of the records of a test.
constexpr std::size_t kCraftedBytes = 2048;
using Records = core::FixedArray<char, kCraftedBytes>;

// The offset of the name in a record, and the length of a record of a name
// of size bytes: the fields, the name, its zero, and the padding to 8 bytes.
constexpr std::size_t kNameOffset = 19;
[[nodiscard]] constexpr std::size_t record_length(std::size_t size) noexcept {
    return (kNameOffset + size + 1 + 7) / 8 * 8;
}

// Writes the character at the offset at of records.
void put_character(Records& records, std::size_t at, char character) noexcept {
    records.set(core::Index<kCraftedBytes>::check(at).expect("a byte of the crafted records"), character);
}

// Writes byte at the offset at of records, with its bits.
void put_byte(Records& records, std::size_t at, std::uint8_t byte) noexcept {
    put_character(records, at, core::bit_cast<char>(byte));
}

// Writes a record at the offset at: the inode number, the length, the type
// byte, and the name with a zero after it.  The numbers go in the order of a
// little-endian host, each byte the low bits of its shift.  It gives the
// offset after the record.
std::size_t put_record(Records& records, std::size_t at, std::uint64_t inode, std::size_t length, std::uint8_t type,
                       core::TextView name) noexcept {
    for (std::size_t index = 0; index < 8; ++index) {
        put_byte(records, at + index, core::wrapping_narrow<std::uint8_t>(inode >> (8 * index)));
    }
    put_byte(records, at + 16, core::wrapping_narrow<std::uint8_t>(length));
    put_byte(records, at + 17, core::wrapping_narrow<std::uint8_t>(length >> 8));
    put_byte(records, at + 18, type);
    std::size_t index = 0;
    for (char const character : name) {
        put_character(records, at + kNameOffset + index, character);
        ++index;
    }
    put_byte(records, at + kNameOffset + index, 0);
    return at + length;
}

// The first count bytes of records.
[[nodiscard]] core::View<char const> first_bytes(Records const& records CRUCIBLE_LIFETIMEBOUND,
                                                 std::size_t count) noexcept {
    return records.view().window(0, count).expect("the records hold count bytes");
}
void first_bytes(Records const&&, std::size_t) = delete("the View borrows the records, and a temporary ends with "
                                                        "the full expression");

// One entry that a visitor of a test kept.  A FixedList holds its elements in
// a union, so the entry holds no Option: has_type tells if type holds the
// type of the entry.
struct KeptEntry {
    core::FixedText<os::kMaxEntryNameBytes> name{};
    bool has_type = false;
    os::FileType type = os::FileType::regular;
    std::uint64_t inode = 0;
};
using KeptEntries = core::FixedList<KeptEntry, 16>;

// A visitor that keeps each entry, at most 16.
[[nodiscard]] auto keep_into(KeptEntries& kept) noexcept {
    return [&kept](os::DirectoryEntry const& entry) noexcept {
        KeptEntry copy{.inode = entry.inode().raw()};
        entry.type().match(
            [&copy](os::FileType type) noexcept {
                copy.has_type = true;
                copy.type = type;
            },
            []() noexcept {});
        bool const is_copied = copy.name.append(entry.name().view()).is_ok();
        CRUCIBLE_FATAL_INVARIANT(is_copied);
        bool const is_kept = kept.append(copy).is_ok();
        return is_kept ? os::Visit::proceed : os::Visit::stop;
    };
}

// The walk gives each entry of the records in their order, with its name,
// its type and its inode number, and it gives no "." and no "..".  A type
// byte of DT_UNKNOWN gives no type.
void test_walks_each_record() {
    Records records{};
    std::size_t at = 0;
    at = put_record(records, at, 2, record_length(1), kDirectoryByte, ".");
    at = put_record(records, at, 1, record_length(2), kDirectoryByte, "..");
    at = put_record(records, at, 7, record_length(6), kRegularByte, "status");
    at = put_record(records, at, 9, record_length(3), kLinkByte, "exe");
    at = put_record(records, at, 11, record_length(4), kUnknownByte, "mist");
    KeptEntries kept{};
    bool const is_read_all =
        os::walk_directory_records(first_bytes(records, at), keep_into(kept)).is_ok_and([](os::RecordWalkEnd end) {
            return end == os::RecordWalkEnd::read_all;
        });
    CRUCIBLE_FATAL_INVARIANT(is_read_all);
    CRUCIBLE_FATAL_INVARIANT(kept.size() == 3);
    KeptEntry const& status = *kept.view().get(0).expect("the first entry");
    KeptEntry const& exe = *kept.view().get(1).expect("the second entry");
    KeptEntry const& mist = *kept.view().get(2).expect("the third entry");
    CRUCIBLE_FATAL_INVARIANT(status.name.view() == core::TextView{"status"} && status.inode == 7);
    CRUCIBLE_FATAL_INVARIANT(status.has_type && status.type == os::FileType::regular);
    CRUCIBLE_FATAL_INVARIANT(exe.name.view() == core::TextView{"exe"} && exe.inode == 9);
    CRUCIBLE_FATAL_INVARIANT(exe.has_type && exe.type == os::FileType::symbolic_link);
    CRUCIBLE_FATAL_INVARIANT(mist.name.view() == core::TextView{"mist"} && mist.inode == 11 && !mist.has_type);
}

// A visitor that answers stop ends the walk.
void test_stops_a_walk() {
    Records records{};
    std::size_t at = 0;
    at = put_record(records, at, 3, record_length(3), kRegularByte, "one");
    at = put_record(records, at, 4, record_length(3), kRegularByte, "two");
    int visits = 0;
    bool const is_stopped =
        os::walk_directory_records(first_bytes(records, at), [&visits](os::DirectoryEntry const&) noexcept {
            ++visits;
            return os::Visit::stop;
        }).is_ok_and([](os::RecordWalkEnd end) { return end == os::RecordWalkEnd::stopped; });
    CRUCIBLE_FATAL_INVARIANT(is_stopped && visits == 1);
}

// The check that the walk of count bytes of records gives.
[[nodiscard]] core::Option<os::RecordBreak> break_of(Records const& records, std::size_t count) noexcept {
    return os::walk_directory_records(first_bytes(records, count),
                                      [](os::DirectoryEntry const&) noexcept { return os::Visit::proceed; })
        .err();
}

// True when the walk of count bytes of records ends with the check expected.
[[nodiscard]] bool breaks_with(Records const& records, std::size_t count, os::RecordBreak expected) noexcept {
    return break_of(records, count).is_some_and([expected](os::RecordBreak got) { return got == expected; });
}

// Each record that breaks the layout of getdents64 ends the walk with the
// check that failed, and the walk gives no entry of it.
void test_refuses_each_broken_record() {
    {
        // Bytes after the last record with no room for the fields.
        Records records{};
        std::size_t const at = put_record(records, 0, 5, record_length(3), kRegularByte, "one");
        CRUCIBLE_FATAL_INVARIANT(breaks_with(records, at + kNameOffset, os::RecordBreak::short_record));
    }
    {
        // A length that leaves no room for the name.
        Records records{};
        std::size_t const at = put_record(records, 0, 5, kNameOffset, kRegularByte, "");
        CRUCIBLE_FATAL_INVARIANT(breaks_with(records, record_length(0), os::RecordBreak::bad_length));
        static_cast<void>(at);
    }
    {
        // A length past the end of the bytes.
        Records records{};
        static_cast<void>(put_record(records, 0, 5, record_length(3) + 64, kRegularByte, "one"));
        CRUCIBLE_FATAL_INVARIANT(breaks_with(records, record_length(3), os::RecordBreak::bad_length));
    }
    {
        // A name with no zero inside its record.
        Records records{};
        std::size_t const length = kNameOffset + 5;
        static_cast<void>(put_record(records, 0, 5, length, kRegularByte, "names"));
        CRUCIBLE_FATAL_INVARIANT(breaks_with(records, length, os::RecordBreak::no_zero));
    }
    {
        // A name of one byte past the longest name.
        Records records{};
        core::FixedText<os::kMaxEntryNameBytes + 1> long_name{};
        for (std::size_t index = 0; index <= os::kMaxEntryNameBytes; ++index) {
            bool const is_put = long_name.append('n').is_ok();
            CRUCIBLE_FATAL_INVARIANT(is_put);
        }
        std::size_t const at =
            put_record(records, 0, 5, record_length(long_name.size()), kRegularByte, long_name.view());
        CRUCIBLE_FATAL_INVARIANT(breaks_with(records, at, os::RecordBreak::long_name));
    }
    {
        // A name that holds a "/".
        Records records{};
        std::size_t const at = put_record(records, 0, 5, record_length(5), kRegularByte, "up/no");
        CRUCIBLE_FATAL_INVARIANT(breaks_with(records, at, os::RecordBreak::slash_in_name));
    }
    {
        // A type byte that names no type.
        Records records{};
        std::size_t const at = put_record(records, 0, 5, record_length(3), kNoTypeByte, "odd");
        CRUCIBLE_FATAL_INVARIANT(breaks_with(records, at, os::RecordBreak::unknown_type));
    }
}

// A name of the longest size is an entry, and its join into a path of the
// capacity of the bound needs no check.
void test_takes_the_longest_name() {
    Records records{};
    core::FixedText<os::kMaxEntryNameBytes> longest{};
    for (std::size_t index = 0; index < os::kMaxEntryNameBytes; ++index) {
        bool const is_put = longest.append('l').is_ok();
        CRUCIBLE_FATAL_INVARIANT(is_put);
    }
    std::size_t const at = put_record(records, 0, 5, record_length(longest.size()), kRegularByte, longest.view());
    std::size_t joined = 0;
    bool const is_read_all =
        os::walk_directory_records(first_bytes(records, at), [&joined](os::DirectoryEntry const& entry) noexcept {
            os::AbsolutePathText<1 + 4 + os::kMaxEntryNameBytes> const path =
                os::join_absolute_path<1 + 4 + os::kMaxEntryNameBytes>(core::TextLiteral{"tmp/"}, entry.name());
            joined = path.size();
            return os::Visit::proceed;
        }).is_ok_and([](os::RecordWalkEnd end) { return end == os::RecordWalkEnd::read_all; });
    CRUCIBLE_FATAL_INVARIANT(is_read_all && joined == 1 + 4 + os::kMaxEntryNameBytes);
}

// The listing of /proc/self gives the name of each entry with its type and
// its inode number: status is a regular file, fd a directory and exe a
// symbolic link.  It gives neither "." nor "..".
void test_lists_a_directory() {
    int entries = 0;
    bool has_status = false;
    bool has_fd = false;
    bool has_exe = false;
    bool has_dot_entry = false;
    bool has_zero_inode = false;
    auto is_of = [](os::DirectoryEntry const& entry, os::FileType wanted) noexcept {
        return entry.type().is_some_and([wanted](os::FileType type) { return type == wanted; });
    };
    bool const is_listed =
        os::for_each_entry(
            kTest.io, kTest.block, kTest.nondet, "/proc/self",
            [&](os::DirectoryEntry const& entry) noexcept {
                core::TextView const name = entry.name().view();
                ++entries;
                has_status = has_status || (name == core::TextView{"status"} && is_of(entry, os::FileType::regular));
                has_fd = has_fd || (name == core::TextView{"fd"} && is_of(entry, os::FileType::directory));
                has_exe = has_exe || (name == core::TextView{"exe"} && is_of(entry, os::FileType::symbolic_link));
                has_dot_entry = has_dot_entry || name == core::TextView{"."} || name == core::TextView{".."};
                has_zero_inode = has_zero_inode || entry.inode().raw() == 0;
                return os::Visit::proceed;
            })
            .is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_listed);
    CRUCIBLE_FATAL_INVARIANT(entries > 10);
    CRUCIBLE_FATAL_INVARIANT(has_status && has_fd && has_exe);
    CRUCIBLE_FATAL_INVARIANT(!has_dot_entry && !has_zero_inode);
}

// A visitor that answers stop gets no more entries.
void test_stops_a_listing() {
    int entries = 0;
    bool const is_listed = os::for_each_entry(kTest.io, kTest.block, kTest.nondet, "/proc/self",
                                              [&entries](os::DirectoryEntry const&) noexcept {
                                                  ++entries;
                                                  return os::Visit::stop;
                                              })
                               .is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_listed);
    CRUCIBLE_FATAL_INVARIANT(entries == 1);
}

// True when the listing gives the error expected.
[[nodiscard]] bool fails_with(core::Result<core::Unit, os::ListingError> const& listed,
                              os::ListingError expected) noexcept {
    return listed.err().is_some_and([expected](os::ListingError got) { return got == expected; });
}

// The open of a missing directory gives the open step with enoent, and the
// open of a file gives the open step with enotdir.
void test_gives_the_error_of_a_listing() {
    auto visit_none = [](os::DirectoryEntry const&) noexcept { return os::Visit::proceed; };
    CRUCIBLE_FATAL_INVARIANT(fails_with(os::for_each_entry(kTest.io, kTest.block, kTest.nondet,
                                                           "/proc/the-directory-test-names-no-directory", visit_none),
                                        os::ListingError{.step = os::ListingStep::open, .error = os::Errno::enoent}));
    CRUCIBLE_FATAL_INVARIANT(
        fails_with(os::for_each_entry(kTest.io, kTest.block, kTest.nondet, "/proc/self/status", visit_none),
                   os::ListingError{.step = os::ListingStep::open, .error = os::Errno::enotdir}));
}

// The count of the open descriptors of the process: the entries of
// /proc/self/fd.  The listing holds one descriptor of its own, so the count
// includes it each time.
[[nodiscard]] std::size_t count_open_descriptors() noexcept {
    std::size_t count = 0;
    auto count_entry = [&count](os::DirectoryEntry const&) noexcept {
        ++count;
        return os::Visit::proceed;
    };
    bool const is_listed =
        os::for_each_entry(kTest.io, kTest.block, kTest.nondet, "/proc/self/fd", count_entry).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_listed);
    return count;
}

// A listing holds one open descriptor during its visits and closes it after
// them, so many listings leave the count of the open descriptors as it was.
// The host admits many more open descriptors than the loop opens, so the test
// counts them in place of a limit.
void test_closes_each_listing_descriptor() {
    std::size_t const before = count_open_descriptors();
    std::size_t during = 0;
    auto count_during = [&during](os::DirectoryEntry const&) noexcept {
        during = count_open_descriptors();
        return os::Visit::stop;
    };
    bool const is_counted = os::for_each_entry(kTest.io, kTest.block, kTest.nondet, "/proc/sys", count_during).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_counted && during == before + 1);
    auto stop = [](os::DirectoryEntry const&) noexcept { return os::Visit::stop; };
    for (int listing = 0; listing < 1000; ++listing) {
        bool const is_listed = os::for_each_entry(kTest.io, kTest.block, kTest.nondet, "/proc/sys", stop).is_ok();
        CRUCIBLE_FATAL_INVARIANT(is_listed);
    }
    CRUCIBLE_FATAL_INVARIANT(count_open_descriptors() == before);
}

// The first byte of a text that holds one, read as unsigned.
[[nodiscard]] unsigned char first_byte(core::TextView text) noexcept {
    for (char const character : text)
        return core::bit_cast<unsigned char>(character);
    return 0;
}

// True when left comes before right in the order of their bytes, each byte
// read as unsigned.  Complexity: linear in the shorter text.
[[nodiscard]] bool is_before(core::TextView left, core::TextView right) noexcept {
    while (left.size() != 0 && right.size() != 0) {
        if (first_byte(left) != first_byte(right)) return first_byte(left) < first_byte(right);
        left = left.suffix_after(1);
        right = right.suffix_after(1);
    }
    return left.size() < right.size();
}

// The sorted listing of /proc/self gives each entry that the streaming door
// gives, in the byte order of the names, and a visitor that answers stop
// gets no more entries.
void test_sorts_a_listing() {
    std::size_t streamed = 0;
    bool const is_streamed = os::for_each_entry(kTest.io, kTest.block, kTest.nondet, "/proc/self",
                                                [&streamed](os::DirectoryEntry const&) noexcept {
                                                    ++streamed;
                                                    return os::Visit::proceed;
                                                })
                                 .is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_streamed);
    core::Result<os::EntryList, os::ListingError> const listed =
        os::list_entries(kTest.alloc, kTest.io, kTest.block, "/proc/self", os::EntryBound::constant<4096>());
    bool const is_sorted = listed.match(
        [streamed](os::EntryList const& list) noexcept {
            core::FixedText<os::kMaxEntryNameBytes> previous{};
            bool is_first = true;
            bool is_ascending = true;
            std::size_t visited = 0;
            list.for_each([&](os::DirectoryEntry const& entry) noexcept {
                core::TextView const name = entry.name().view();
                is_ascending = is_ascending && (is_first || is_before(previous.view(), name));
                is_first = false;
                previous.clear();
                bool const is_copied = previous.append(name).is_ok();
                CRUCIBLE_FATAL_INVARIANT(is_copied);
                ++visited;
                return os::Visit::proceed;
            });
            int stops = 0;
            list.for_each([&stops](os::DirectoryEntry const&) noexcept {
                ++stops;
                return os::Visit::stop;
            });
            return is_ascending && visited == streamed && list.count() == streamed && stops == 1;
        },
        [](os::ListingError) noexcept { return false; });
    CRUCIBLE_FATAL_INVARIANT(is_sorted);
}

// A directory with more entries than the bound gives the capacity step with
// eoverflow, and the open of a missing directory gives the open step.
void test_bounds_a_sorted_listing() {
    bool const is_full =
        os::list_entries(kTest.alloc, kTest.io, kTest.block, "/proc/self", os::EntryBound::constant<1>())
            .err()
            .is_some_and([](os::ListingError error) {
                return error == os::ListingError{.step = os::ListingStep::capacity, .error = os::Errno::eoverflow};
            });
    CRUCIBLE_FATAL_INVARIANT(is_full);
    bool const is_missing =
        os::list_entries(kTest.alloc, kTest.io, kTest.block, "/proc/the-directory-test-names-no-directory",
                         os::EntryBound::constant<1>())
            .err()
            .is_some_and([](os::ListingError error) {
                return error == os::ListingError{.step = os::ListingStep::open, .error = os::Errno::enoent};
            });
    CRUCIBLE_FATAL_INVARIANT(is_missing);
}

// The name of an entry joins into a path that the file door reads: the
// status file of the process reads through /proc/self/ and its name.
void test_joins_an_entry_name_into_a_path() {
    bool has_read_status = false;
    bool const is_listed =
        os::for_each_entry(kTest.io, kTest.block, kTest.nondet, "/proc/self",
                           [&has_read_status](os::DirectoryEntry const& entry) noexcept {
                               if (entry.name().view() != core::TextView{"status"}) return os::Visit::proceed;
                               os::AbsolutePathText<1 + 10 + os::kMaxEntryNameBytes> const path =
                                   os::join_absolute_path<1 + 10 + os::kMaxEntryNameBytes>(
                                       core::TextLiteral{"proc/self/"}, entry.name());
                               core::FixedText<16> text{};
                               has_read_status = path.c_text().view() == core::TextView{"/proc/self/status"}
                                              && os::read_file(kTest.io, kTest.block, path.c_text(), text).is_ok();
                               return os::Visit::stop;
                           })
            .is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_listed && has_read_status);
}

}  // namespace

int main() {
    test_walks_each_record();
    test_stops_a_walk();
    test_refuses_each_broken_record();
    test_takes_the_longest_name();
    test_lists_a_directory();
    test_stops_a_listing();
    test_gives_the_error_of_a_listing();
    test_closes_each_listing_descriptor();
    test_sorts_a_listing();
    test_bounds_a_sorted_listing();
    test_joins_an_entry_name_into_a_path();
    return 0;
}
