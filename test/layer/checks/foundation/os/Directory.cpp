// The compile-time checks of foundation/os/Directory.h.

#include <foundation/os/Directory.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os {

// An entry comes only from the door of a listing, and it copies within the
// call of its visitor.
static_assert(!std::is_default_constructible_v<DirectoryEntry>);
static_assert(std::is_nothrow_copy_constructible_v<DirectoryEntry>);

// A sorted list owns its storage: it moves, and no copy allocates.
static_assert(std::is_nothrow_move_constructible_v<EntryList>);
static_assert(!std::is_copy_constructible_v<EntryList>);
static_assert(!std::is_copy_assignable_v<EntryList>);

// A bound of a sorted list holds at least one entry and at most
// kMaxListedEntries.
static_assert(EntryBound::check(0).is_none());
static_assert(EntryBound::check(kMaxListedEntries + 1).is_none());
static_assert(EntryBound::check(kMaxListedEntries).is_some());

// Two errors of a listing compare by their step and their Errno.
static_assert(ListingError{.step = ListingStep::read, .error = Errno::eio}
              != ListingError{.step = ListingStep::record, .error = Errno::eio});
static_assert(ListingError{.step = ListingStep::open, .error = Errno::enoent}
              == ListingError{.step = ListingStep::open, .error = Errno::enoent});

// An inode number is no integer.
static_assert(!std::is_convertible_v<std::uint64_t, InodeNumber>);

}  // namespace foundation::os
