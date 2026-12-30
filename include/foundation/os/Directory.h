#pragma once

// The doors of a directory listing: the entries of one directory, each with
// its name, its type and its inode number.
//
//   for_each_entry(io, block, nondet, path, visit)
//                  gives each entry of the directory path to visit, in the
//                  order of the kernel
//   list_entries(alloc, io, block, path, bound)
//                  gives the entries of the directory path as an EntryList,
//                  in the byte order of their names
//   walk_directory_records(records, visit)
//                  gives each entry of the records of getdents64 in bytes to
//                  visit, with no system call
//
// Order
//   getdents64 gives the entries in an order of the file system.  ext4 gives
//   the order of a hash with a seed of each volume, tmpfs gives an order of
//   the time of creation, and procfs gives the order of the numbers.  So the
//   order of for_each_entry changes from host to host and from run to run,
//   and the door takes the tag Nondet of foundation/core/IoTag.h.
//   list_entries sorts the entries by the bytes of their names.  The names of
//   a directory that no one changes during the listing are unique, so that
//   order has no freedom, and the door takes no Nondet.  A listing reads the
//   directory in more than one call, so an entry that another thread adds or
//   removes during the listing is listed or not, as getdents64(2) tells.  A
//   rename during the listing can give one name twice, and the stable sort
//   keeps the two in the order of the kernel.
//
// Entries
//   An entry holds its name (foundation/os/EntryName.h), its type and its
//   inode number.  The type is the FileType of foundation/os/OpenFlags.h, or
//   no value where the file system gives none (DT_UNKNOWN).  A caller that
//   needs the type then reads the status of the entry.  A listing gives no
//   "." and no "..".  An entry borrows the bytes of its listing, so it is
//   valid only in the call of its visitor.  A visitor stores no borrow
//   outside the listing (StoresNoBorrowOutside of
//   foundation/core/CaptureStore.h), and it holds no linear value by value
//   (HoldsNoLinearValue of foundation/Linear.h).  The visitor answers
//   Visit::proceed for the next entry, or Visit::stop to end the listing.
//
// Errors
//   Each door gives a ListingError: the step that failed and its Errno.
//     open      the kernel refused the open of the directory, such as with
//               enoent or enotdir
//     read      the kernel refused a read of the records (getdents64)
//     record    a record breaks the layout of getdents64, with eio.
//               walk_directory_records names the check (RecordBreak)
//     capacity  the directory holds more entries than the bound of
//               list_entries, with eoverflow
//     memory    the host refused the storage of the list of list_entries, with
//               enomem
//   The entries that a visitor got before an error stay given.  A close
//   gives no error that the caller can act on, so the doors report none.
//
// Bounds
//   A door reads the records into a buffer of 4096 bytes on its stack.  A
//   record of the longest name takes at most 280 bytes, so each read gives at
//   least one record.  for_each_entry allocates no memory.  list_entries
//   keeps at most its bound of entries, each with a name of at most
//   kMaxEntryNameBytes bytes, in storage of the allocation door.
//
// Tags
//   The doors take the tags IO and Block of foundation/core/IoTag.h, as the
//   file door of foundation/os/File.h does.  Only a context gives the tags,
//   so a body whose context row has no IO lists no directory.
//
// A door of the base that holds the descriptor of a directory lists it in
// one of two forms.  detail::list_directory_at_ and detail::list_entries_at_
// list a new open of "." relative to the descriptor, so the offset of the
// descriptor does not move.  The doors over a handle of fixy/os/Fs.h use
// them.  detail::list_open_directory_ lists the descriptor itself, in the
// order of the kernel, from its offset, and it keeps the descriptor open.
// The tree removal of fixy/os/Fs.h uses it on a descriptor that it opened
// for the listing, and it removes each entry that it lists, so its result
// does not depend on the order.
//
// The calls of the kernel are in src/foundation/os/Directory.cpp, in
// functions that are not templates, so the ledger of the rule syscalls names
// each call one time.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Region.h>
#include <foundation/core/SegmentList.h>
#include <foundation/core/Text.h>
#include <foundation/os/EntryName.h>
#include <foundation/os/Errno.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::os {

// The number of the inode of a file on its file system.
using InodeNumber = core::Id<struct InodeTag, std::uint64_t>;

// The answer of a visitor of a listing.
enum class Visit : std::uint8_t {
    proceed,
    stop,
};

// The step of a listing that failed (the errors).
enum class ListingStep : std::uint8_t {
    open,
    read,
    record,
    capacity,
    memory,
};

// The error of a listing: the step that failed and its Errno.
struct ListingError final {
    ListingStep step = ListingStep::open;
    Errno error = Errno::eio;

    [[nodiscard]] friend constexpr bool operator==(ListingError, ListingError) noexcept = default;
};

// The check of a record of getdents64 that failed (walk_directory_records).
enum class RecordBreak : std::uint8_t {
    // The bytes after the last record leave no room for the fields of a
    // record.
    short_record,
    // The length of a record leaves no room for its fields, or passes the
    // end of the bytes.
    bad_length,
    // The name holds no zero inside its record.
    no_zero,
    // The name holds more than kMaxEntryNameBytes bytes.
    long_name,
    // The name holds a "/".
    slash_in_name,
    // The type byte names no type of getdents64.
    unknown_type,
};

// How a walk of records ended: each record went to the visitor, or the
// visitor answered stop.
enum class RecordWalkEnd : std::uint8_t {
    read_all,
    stopped,
};

// The most entries of a sorted list (list_entries), and the bound of one
// listing.
inline constexpr std::size_t kMaxListedEntries = std::size_t{1} << 20U;
using EntryBound = core::Ranged<1, kMaxListedEntries>;

class DirectoryRecordDoor;

// An entry of a listing (the entries).  Only the door of a listing makes
// one, after the checks of its record.
class DirectoryEntry final {
public:
    // The name, which borrows the bytes of the listing.
    [[nodiscard]] constexpr EntryName name() const noexcept { return name_; }

    // The type, or no value where the file system gives none (DT_UNKNOWN).
    [[nodiscard]] constexpr core::Option<FileType> type() const noexcept { return type_; }

    // The inode number.
    [[nodiscard]] constexpr InodeNumber inode() const noexcept { return inode_; }

private:
    friend class DirectoryRecordDoor;

    constexpr DirectoryEntry(EntryName name, core::Option<FileType> type, InodeNumber inode) noexcept
        : name_{name}, type_{type}, inode_{inode} {}

    // EntryName has no default value, so only the constructor gives the name.
    EntryName name_;
    core::Option<FileType> type_{};
    InodeNumber inode_{std::uint64_t{0}};
};

// A visitor of a listing: it takes each entry, answers Visit, stores no borrow
// outside its call, and keeps none for its next call.
template <class Visitor>
concept EntryVisitor =
    ::foundation::linear::LentNothrowCallTo<Visit, Visitor&, DirectoryEntry const&>
    && !std::is_const_v<std::remove_reference_t<Visitor>> && core::RepeatGates<Visitor, DirectoryEntry const&>;

namespace detail {

// The visitor of a listing, with its type removed: the address of the
// visitor of the caller, and the function that calls it.
struct EntryVisit {
    void* visitor = nullptr;
    Visit (*call)(void* visitor, DirectoryEntry const& entry) noexcept = nullptr;
};

// The EntryVisit of the visitor visit of a caller.  The EntryVisit holds the
// address of visit, so it is valid while visit lives.  It calls visit in the type
// that the gate of the listing asked (repeat_body_t of foundation/core/DoorGates.h).
template <class Visitor>
    requires(::foundation::linear::LentNothrowCallTo<Visit, Visitor&, DirectoryEntry const&>
             && !std::is_const_v<Visitor>)
[[nodiscard]] EntryVisit erase_visitor_(Visitor& visit) noexcept {
    return EntryVisit{
        .visitor = static_cast<void*>(&visit),
        .call = [](void* visitor, DirectoryEntry const& entry) noexcept -> Visit {
            core::repeat_body_t<Visitor, DirectoryEntry const&>& take_entry = *static_cast<Visitor*>(visitor);
            return ::foundation::linear::call_lent(take_entry, entry);
        },
    };
}

// The walk of the records in records (Directory.cpp).
[[nodiscard]] core::Result<RecordWalkEnd, RecordBreak> walk_records_(core::View<char const> records,
                                                                     EntryVisit visit) noexcept;

// The listing of the directory path in the order of the kernel
// (Directory.cpp).
[[nodiscard]] core::Result<core::Unit, ListingError> list_directory_(AbsoluteCText path, EntryVisit visit) noexcept;

// The listing of the open directory descriptor (Directory.cpp).  It gives
// each entry from the offset of the descriptor to the end of the directory,
// in the order of the kernel, and it keeps the descriptor open.
[[nodiscard]] core::Result<core::Unit, ListingError> list_open_directory_(OpenNumber descriptor,
                                                                          EntryVisit visit) noexcept;

// The listing of the directory of the open descriptor directory, in the
// order of the kernel (Directory.cpp).  It opens "." relative to directory
// one more time, lists the new descriptor and closes it, so the offset of
// directory does not move, and each listing gives each entry.  The doors over
// a handle of fixy/os/Fs.h list through it.
[[nodiscard]] core::Result<core::Unit, ListingError> list_directory_at_(core::IO io, core::Block block,
                                                                        core::Nondet nondet, OpenNumber directory,
                                                                        EntryVisit visit) noexcept;

}  // namespace detail

class EntryList;

// The door of a listing to its names and its entries (foundation/os/
// EntryName.h): the walk of the records, which checks each record, and the
// sorted list, which gives back the names that the walk checked.  No object
// of the class exists.
class DirectoryRecordDoor final : ::foundation::NoObject<DirectoryRecordDoor> {
    friend auto detail::walk_records_(core::View<char const> records, detail::EntryVisit visit) noexcept
        -> core::Result<RecordWalkEnd, RecordBreak>;
    friend class EntryList;

    [[nodiscard]] static constexpr EntryName name_(core::CText text) noexcept { return EntryName{text}; }

    [[nodiscard]] static constexpr DirectoryEntry entry_(EntryName name, core::Option<FileType> type,
                                                         InodeNumber inode) noexcept {
        return DirectoryEntry{name, type, inode};
    }
};

// Gives each entry of the records of getdents64 in records to visit, in
// their order, with no system call: the parse of the listing doors.  The
// walk checks each record, and the first record that fails a check ends the
// walk with its RecordBreak.  The entries borrow records.  Complexity: linear
// in the bytes.
template <EntryVisitor Visitor>
[[nodiscard]] core::Result<RecordWalkEnd, RecordBreak> walk_directory_records(core::View<char const> records,
                                                                              Visitor&& visit) noexcept {
    ::foundation::linear::lend_kept(visit);
    return detail::walk_records_(records, detail::erase_visitor_(visit));
}

// Gives each entry of the directory path to visit, in the order of the
// kernel (the order).  The cost is one getdents64 call for each buffer of
// records, and one call of visit for each entry.
template <EntryVisitor Visitor>
[[nodiscard]] core::Result<core::Unit, ListingError> for_each_entry(core::IO, core::Block, core::Nondet,
                                                                    AbsoluteCText path, Visitor&& visit) noexcept {
    ::foundation::linear::lend_kept(visit);
    return detail::list_directory_(path, detail::erase_visitor_(visit));
}

// A visitor that holds a linear value by value binds to this overload, so the
// refusal gives its reason.  The overload tests no call, as the twin of
// call_lent does.
template <class Visitor>
    requires(!::foundation::linear::HoldsNoLinearValue<Visitor>)
void for_each_entry(core::IO, core::Block, core::Nondet, AbsoluteCText path,
                    Visitor&& visit) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A visitor that can store an entry outside the listing binds to this
// overload, so the refusal gives its reason.
template <class Visitor>
    requires ::foundation::linear::LentCallTo<Visit, Visitor&, DirectoryEntry const&>
              && core::StoringRepeatBody<Visitor, DirectoryEntry const&>
void for_each_entry(core::IO, core::Block, core::Nondet, AbsoluteCText path,
                    Visitor&& visit) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

namespace detail {

// The build of a sorted list (Directory.cpp): the one door to the private
// constructor of EntryList.  No object of the class exists.
class EntryListDoor;

}  // namespace detail

// The entries of one directory in the byte order of their names
// (list_entries).  The list owns the names, so an entry that it gives
// borrows the list and is valid only in the call of the visitor.
class EntryList final {
public:
    EntryList(EntryList&&) noexcept = default;
    EntryList& operator=(EntryList&&) noexcept = default;
    EntryList(EntryList const&) = delete("a copy of a list allocates, and no allocation capability shows at a copy");
    EntryList& operator=(EntryList const&) = delete("a copy of a list allocates, and no allocation capability shows "
                                                    "at a copy");
    ~EntryList() = default;

    // The count of the entries.
    [[nodiscard]] std::size_t count() const noexcept { return order_.size(); }

    // Gives each entry to visit in the byte order of the names, until visit
    // answers stop.  Complexity: one call of visit for each entry.
    template <EntryVisitor Visitor>
    void for_each(Visitor&& visit) const& noexcept {
        ::foundation::linear::lend_kept(visit);
        core::repeat_body_t<Visitor, DirectoryEntry const&>& take_entry = visit;
        for (std::uint32_t const position : order_.view()) {
            auto const held = entries_.get(position).expect("the order names an entry of the list");
            DirectoryEntry const entry =
                DirectoryRecordDoor::entry_(DirectoryRecordDoor::name_(held->name.c_text()), held->type, held->inode);
            if (::foundation::linear::call_lent(take_entry, entry) == Visit::stop) return;
        }
    }
    template <class Visitor>
    void for_each(Visitor&& visit) const&& = delete("the entries borrow the list, and the full expression ends a "
                                                    "temporary list");

private:
    // One entry of the list: its name with the zero after it, its type and
    // its inode number.
    struct Stored final {
        PathText<kMaxEntryNameBytes> name{};
        core::Option<FileType> type{};
        InodeNumber inode{std::uint64_t{0}};
    };

    friend class detail::EntryListDoor;

    EntryList(core::SegmentList<Stored>&& entries, core::HeapArray<std::uint32_t>&& order) noexcept
        : entries_{static_cast<core::SegmentList<Stored>&&>(entries)},
          order_{static_cast<core::HeapArray<std::uint32_t>&&>(order)} {}

    // The entries in the order of the kernel, and their positions in the
    // byte order of the names.
    core::SegmentList<Stored> entries_;
    core::HeapArray<std::uint32_t> order_;
};

// The entries of the directory path in the byte order of their names (the
// order), with at most bound entries.  A directory with more entries gives
// the capacity step, and a host with no memory for the list gives the memory
// step.  An error gives no list.  Complexity: one getdents64
// call for each buffer of records, one append for each entry, and a sort of
// n log n compares of names.
[[nodiscard]] auto list_entries(core::Alloc alloc, core::IO io, core::Block block, AbsoluteCText path,
                                EntryBound bound) noexcept -> core::Result<EntryList, ListingError>;

namespace detail {

// The entries of the directory of the open descriptor directory in the byte
// order of their names, with at most bound entries, as list_entries gives
// them (Directory.cpp).  It lists a new open of "." relative to directory,
// as list_directory_at_ does, so the offset of directory does not move.
[[nodiscard]] auto list_entries_at_(core::Alloc alloc, core::IO io, core::Block block, OpenNumber directory,
                                    EntryBound bound) noexcept -> core::Result<EntryList, ListingError>;

}  // namespace detail

}  // namespace foundation::os
