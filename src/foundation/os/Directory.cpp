// The doors of a directory listing (foundation/os/Directory.h).
//
// getdents64 writes the entries as records of struct linux_dirent64 of the
// kernel, one after the other:
//
//   offset  0  d_ino      8 bytes, the inode number
//   offset  8  d_off      8 bytes, the position of the next record
//   offset 16  d_reclen   2 bytes, the length of this record
//   offset 18  d_type     1 byte, the type of the entry
//   offset 19  d_name     the name, with a zero after it
//
// The layout is the ABI of the call on each architecture (getdents64(2)), and
// struct dirent64 of the C library has the same fields at the same offsets.
// The checks below compare the offsets and the type bytes with <dirent.h>.
// The walk reads each field at its offset, and each record that fails a check
// ends the walk (RecordBreak).

#include <foundation/os/Directory.h>

#include <foundation/NoObject.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Sort.h>
#include <foundation/core/Text.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/ProcessPath.h>
#include <foundation/os/Syscall.h>

#include <dirent.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h).  The directory door runs below each context, so
// no mint takes its keys from one.  The class is defined only in this file,
// so only this file makes its keys.  No object of the class exists.
class DirectoryDoorKey final : ::foundation::NoObject<DirectoryDoorKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }

    // The key of the open of a caller path (foundation/os/ProcessPath.h): the
    // path listing is one of its reviewed doors.
    [[nodiscard]] static constexpr ProcessPathKey path_key_() noexcept { return ProcessPathKey{}; }
};

namespace {

constexpr std::size_t kInodeOffset = 0;
constexpr std::size_t kLengthOffset = 16;
constexpr std::size_t kTypeOffset = 18;
constexpr std::size_t kNameOffset = 19;

static_assert(kInodeOffset == offsetof(dirent64, d_ino), "d_ino of struct dirent64 is not at kInodeOffset");
static_assert(kLengthOffset == offsetof(dirent64, d_reclen), "d_reclen of struct dirent64 is not at kLengthOffset");
static_assert(kTypeOffset == offsetof(dirent64, d_type), "d_type of struct dirent64 is not at kTypeOffset");
static_assert(kNameOffset == offsetof(dirent64, d_name), "d_name of struct dirent64 is not at kNameOffset");
static_assert(kMaxEntryNameBytes + 1 == sizeof(dirent64{}.d_name),
              "d_name of struct dirent64 does not hold the longest name and its zero");

// The bytes of the records that one getdents64 call can write.  A record of
// the longest name, kMaxEntryNameBytes bytes, takes at most 280 bytes, so
// each call gives at least one record.
constexpr std::size_t kRecordBytes = 4096;
static_assert(kNameOffset + kMaxEntryNameBytes + 1 <= kRecordBytes,
              "a record of the longest name does not fit the buffer of one read");

// A type byte of getdents64 and the type of the entry that it names.
struct TypeRow {
    std::uint8_t byte = 0;
    FileType type = FileType::regular;
};

// The type of each type byte of getdents64 other than DT_UNKNOWN.  A byte
// that no row names breaks its record.
constexpr TypeRow kTypeRows[] = {
    {DT_FIFO, FileType::fifo},        {DT_CHR, FileType::character_device}, {DT_DIR, FileType::directory},
    {DT_BLK, FileType::block_device}, {DT_REG, FileType::regular},          {DT_LNK, FileType::symbolic_link},
    {DT_SOCK, FileType::socket},
};

// The type of the type byte byte: no value for DT_UNKNOWN, and unknown_type
// for a byte that names no type.  Complexity: at most seven compares.
[[nodiscard]] core::Result<core::Option<FileType>, RecordBreak> type_of_byte(std::uint8_t byte) noexcept {
    using Typed = core::Result<core::Option<FileType>, RecordBreak>;
    if (byte == DT_UNKNOWN) return Typed{core::Option<FileType>{}};
    for (TypeRow const& row : kTypeRows) {
        if (row.byte == byte) return Typed{core::Option<FileType>::some(row.type)};
    }
    return Typed{core::err(RecordBreak::unknown_type)};
}

// The flags of the open.  The close on exec keeps the descriptor out of a
// program that a thread of the process starts before the close.
constexpr int kDirectoryFlags = kOpenReadOnly | kOpenDirectory | kOpenCloseOnExec;

// Reads the records of the open directory descriptor from its offset to the
// end of the directory, and gives each entry to visit.
[[nodiscard]] core::Result<core::Unit, ListingError> walk(int descriptor, EntryVisit visit) noexcept {
    alignas(8) char records[kRecordBytes]{};
    bool is_done = false;
    bool has_failed = false;
    ListingError failure{};
    while (!is_done && !has_failed) {
        result_of(raw_syscall(DirectoryDoorKey::make_<Syscall::getdents64>(), descriptor,
                              static_cast<void const*>(records), kRecordBytes))
            .match(
                [&](std::uint64_t written) {
                    if (written == 0) {
                        is_done = true;
                        return;
                    }
                    // getdents64 writes at most the count that it got, so the
                    // view of the records ends in the buffer.
                    CRUCIBLE_FATAL_INVARIANT(written <= kRecordBytes);
                    core::View<char const> const filled =
                        core::mint_foreign_view(records, core::ElementCount{static_cast<std::size_t>(written)});
                    walk_records_(filled, visit)
                        .match([&is_done](RecordWalkEnd end) noexcept { is_done = end == RecordWalkEnd::stopped; },
                               [&](RecordBreak) noexcept {
                                   failure = ListingError{.step = ListingStep::record, .error = Errno::eio};
                                   has_failed = true;
                               });
                },
                [&](Errno error) {
                    if (error != Errno::eintr) {
                        failure = ListingError{.step = ListingStep::read, .error = error};
                        has_failed = true;
                    }
                });
    }
    if (has_failed) {
        return core::err(failure);
    }
    return core::Unit{};
}

// Gives each entry of the open directory descriptor to visit, and closes the
// descriptor.  The close of a directory that a read opened has no error that
// the caller can act on, so the door does not report one.
[[nodiscard]] core::Result<core::Unit, ListingError> walk_and_close(int descriptor, EntryVisit visit) noexcept {
    core::Result<core::Unit, ListingError> walked = walk(descriptor, visit);
    static_cast<void>(raw_syscall(DirectoryDoorKey::make_<Syscall::close>(), descriptor));
    return walked;
}

// The error of the open of a listing.
[[nodiscard]] ListingError open_error_of(Errno error) noexcept {
    return ListingError{.step = ListingStep::open, .error = error};
}

// Opens the directory at the absolute path path for a listing, through the
// door of the paths of the process, and gives the new descriptor.
[[nodiscard]] core::Result<int, ListingError> open_listing_path(AbsoluteCText path) noexcept {
    return open_absolute_(DirectoryDoorKey::path_key_(), path, kDirectoryFlags)
        .map([](OpenNumber opened) noexcept { return opened.raw(); })
        .map_err(open_error_of);
}

// Opens "." relative to the open directory directory for a listing, and gives
// the new descriptor.  The new descriptor reads the entries from the first
// one, and the offset of directory does not move.
[[nodiscard]] core::Result<int, ListingError> open_listing_at(OpenNumber directory) noexcept {
    int const at = directory.raw();
    return result_of_restarted(
               [at] { return raw_syscall(DirectoryDoorKey::make_<Syscall::openat>(), at, ".", kDirectoryFlags); })
        .map([](std::uint64_t descriptor) noexcept { return core::wrapping_narrow<int>(descriptor); })
        .map_err(open_error_of);
}

// Gives each entry of the directory of the new descriptor of opened to visit,
// and closes the descriptor.
[[nodiscard]] core::Result<core::Unit, ListingError> list_from(core::Result<int, ListingError> opened,
                                                               EntryVisit visit) noexcept {
    return static_cast<core::Result<int, ListingError>&&>(opened).and_then(
        [visit](int descriptor) noexcept { return walk_and_close(descriptor, visit); });
}

// True when the name left comes before the name right in the order of their
// bytes, each byte read as unsigned.  A name that is a prefix of the other
// comes first.  Complexity: linear in the shorter name.
[[nodiscard]] bool is_name_before(core::TextView left, core::TextView right) noexcept {
    char const* const left_first = core::detail::text_first_(left);
    char const* const right_first = core::detail::text_first_(right);
    std::size_t const shorter = left.size() < right.size() ? left.size() : right.size();
    for (std::size_t index = 0; index < shorter; ++index) {
        auto const left_byte = core::bit_cast<unsigned char>(left_first[index]);
        auto const right_byte = core::bit_cast<unsigned char>(right_first[index]);
        if (left_byte != right_byte) return left_byte < right_byte;
    }
    return left.size() < right.size();
}

}  // namespace

core::Result<RecordWalkEnd, RecordBreak> walk_records_(core::View<char const> records, EntryVisit visit) noexcept {
    char const* const bytes = first_of_(core::detail::BaseLayerRead{}, records);
    std::size_t const count = records.size();
    std::size_t offset = 0;
    while (offset < count) {
        if (count - offset <= kNameOffset) return core::err(RecordBreak::short_record);
        std::uint16_t length = 0;
        __builtin_memcpy(&length, bytes + offset + kLengthOffset, sizeof length);
        if (length <= kNameOffset || length > count - offset) return core::err(RecordBreak::bad_length);
        char const* const name = bytes + offset + kNameOffset;
        std::size_t const room = length - kNameOffset;
        std::size_t size = 0;
        bool has_slash = false;
        while (size < room && name[size] != '\0') {
            has_slash = has_slash || name[size] == '/';
            ++size;
        }
        if (size == room) return core::err(RecordBreak::no_zero);
        if (size > kMaxEntryNameBytes) return core::err(RecordBreak::long_name);
        if (has_slash) return core::err(RecordBreak::slash_in_name);
        CRUCIBLE_TRY(type, type_of_byte(core::bit_cast<std::uint8_t>(bytes[offset + kTypeOffset])));
        bool const is_self = size == 1 && name[0] == '.';
        bool const is_parent = size == 2 && name[0] == '.' && name[1] == '.';
        if (!is_self && !is_parent) {
            std::uint64_t inode = 0;
            __builtin_memcpy(&inode, bytes + offset + kInodeOffset, sizeof inode);
            // The name and its zero are bytes that the kernel wrote, so the
            // CText comes through the foreign door and the check of its zero.
            // The scan above found the zero, so the check holds.
            core::CText const text =
                core::mint_c_text(core::mint_foreign_text(name, core::ElementCount{size + 1}).characters())
                    .expect("the scan of the record found the zero after the name");
            DirectoryEntry const entry =
                DirectoryRecordDoor::entry_(DirectoryRecordDoor::name_(text), type, InodeNumber{inode});
            if (visit.call(visit.visitor, entry) == Visit::stop) return RecordWalkEnd::stopped;
        }
        offset += length;
    }
    return RecordWalkEnd::read_all;
}

core::Result<core::Unit, ListingError> list_directory_(AbsoluteCText path, EntryVisit visit) noexcept {
    return list_from(open_listing_path(path), visit);
}

core::Result<core::Unit, ListingError> list_open_directory_(OpenNumber descriptor, EntryVisit visit) noexcept {
    return walk(descriptor.raw(), visit);
}

core::Result<core::Unit, ListingError> list_directory_at_(core::IO, core::Block, core::Nondet, OpenNumber directory,
                                                          EntryVisit visit) noexcept {
    return list_from(open_listing_at(directory), visit);
}

class EntryListDoor final : ::foundation::NoObject<EntryListDoor> {
public:
    // The entries of the directory of the new descriptor of opened, in the
    // byte order of their names, with at most bound entries (list_entries and
    // list_entries_at_).
    [[nodiscard]] static core::Result<EntryList, ListingError>
    list_(core::Alloc alloc, core::Result<int, ListingError> opened, EntryBound bound) noexcept;
};

core::Result<EntryList, ListingError> EntryListDoor::list_(core::Alloc alloc, core::Result<int, ListingError> opened,
                                                           EntryBound bound) noexcept {
    using Stored = EntryList::Stored;
    constexpr ListingError kNoMemory{.step = ListingStep::memory, .error = Errno::enomem};
    auto const refuse_memory = [](::foundation::alloc::AllocError) noexcept { return kNoMemory; };
    core::SegmentList<Stored> entries{};
    bool is_full = false;
    bool is_out_of_memory = false;
    auto keep = [alloc, bound, &entries, &is_full, &is_out_of_memory](DirectoryEntry const& entry) noexcept -> Visit {
        if (entries.size() == bound.raw()) {
            is_full = true;
            return Visit::stop;
        }
        Stored stored{.type = entry.type(), .inode = entry.inode()};
        // A name of a listing holds at most kMaxEntryNameBytes bytes and no
        // zero, so the append fits.
        bool const is_kept = stored.name.append(entry.name().c_text()).is_ok();
        CRUCIBLE_FATAL_INVARIANT(is_kept);
        is_out_of_memory = entries.try_append(alloc, static_cast<Stored&&>(stored)).is_err();
        return is_out_of_memory ? Visit::stop : Visit::proceed;
    };
    CRUCIBLE_TRY(listed, list_from(static_cast<core::Result<int, ListingError>&&>(opened), erase_visitor_(keep)));
    static_cast<void>(listed);
    if (is_full) return core::err(ListingError{.step = ListingStep::capacity, .error = Errno::eoverflow});
    if (is_out_of_memory) return core::err(kNoMemory);
    std::size_t const count = entries.size();
    CRUCIBLE_TRY(order,
                 core::try_mint_heap_array(alloc, core::ElementCount{count}, std::uint32_t{0}).map_err(refuse_memory));
    // The bound holds at most kMaxListedEntries entries, so each position fits
    // in 32 bits.
    static_assert(kMaxListedEntries <= std::uint32_t{0xFFFFFFFF});
    for (std::uint32_t position = 0; position < count; ++position) {
        order.set(position, position);
    }
    CRUCIBLE_TRY(scratch,
                 core::try_mint_heap_array(alloc, core::ElementCount{count}, std::uint32_t{0}).map_err(refuse_memory));
    auto const is_before = [&entries](std::uint32_t left, std::uint32_t right) noexcept {
        auto const left_entry = entries.get(left).expect("a position of the list");
        auto const right_entry = entries.get(right).expect("a position of the list");
        return is_name_before(left_entry->name.c_text().view(), right_entry->name.c_text().view());
    };
    order = core::with_mut(
        static_cast<core::HeapArray<std::uint32_t>&&>(order), [&scratch, &is_before](auto elements) noexcept {
            scratch = core::with_mut(static_cast<core::HeapArray<std::uint32_t>&&>(scratch),
                                     [&elements, &is_before](auto room) noexcept {
                                         core::sort_stably(static_cast<decltype(elements)&&>(elements),
                                                           static_cast<decltype(room)&&>(room), is_before)
                                             .expect("the byte order of names is a strict weak order");
                                     });
        });
    return EntryList{static_cast<core::SegmentList<Stored>&&>(entries),
                     static_cast<core::HeapArray<std::uint32_t>&&>(order)};
}

auto list_entries_at_(core::Alloc alloc, core::IO, core::Block, OpenNumber directory, EntryBound bound) noexcept
    -> core::Result<EntryList, ListingError> {
    return EntryListDoor::list_(alloc, open_listing_at(directory), bound);
}

}  // namespace foundation::os::detail

namespace foundation::os {

auto list_entries(core::Alloc alloc, core::IO, core::Block, AbsoluteCText path, EntryBound bound) noexcept
    -> core::Result<EntryList, ListingError> {
    return detail::EntryListDoor::list_(alloc, detail::open_listing_path(path), bound);
}

}  // namespace foundation::os
