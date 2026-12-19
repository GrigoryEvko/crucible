// The compile-time checks of foundation/os/FileReads.h.

#include <foundation/os/FileReads.h>

#include <type_traits>

namespace foundation::os {

// The reads own the descriptor of an open file, and only the door makes them.
// They do not copy and do not move, so the descriptor stays in the frame of
// the door, and no copy of bytes builds them.
static_assert(!std::is_default_constructible_v<FileReads>);
static_assert(!std::is_constructible_v<FileReads, OpenNumber>);
static_assert(!std::is_copy_constructible_v<FileReads>);
static_assert(!std::is_move_constructible_v<FileReads>);
static_assert(!std::is_copy_assignable_v<FileReads>);
static_assert(!std::is_move_assignable_v<FileReads>);
static_assert(!std::is_trivially_copyable_v<FileReads>);

// A body takes the reads by reference, with no throw.
static_assert(FileReadsBody<decltype([](FileReads&) noexcept {})>);
static_assert(!FileReadsBody<decltype([](FileReads&) {})>);

}  // namespace foundation::os
