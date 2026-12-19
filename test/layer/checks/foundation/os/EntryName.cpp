// The compile-time checks of foundation/os/EntryName.h.

#include <foundation/os/EntryName.h>

#include <foundation/os/PathText.h>

#include <type_traits>

namespace foundation::os {

// A name comes only from the door of a listing: no constructor of it is
// public, and the seal refuses each byte route.  A name copies.
static_assert(!std::is_default_constructible_v<EntryName>);
static_assert(!std::is_constructible_v<EntryName, core::CText>);
static_assert(!std::is_trivially_copyable_v<EntryName>);
static_assert(std::is_nothrow_copy_constructible_v<EntryName>);

// A name is a part of a path.
static_assert(PathPart<EntryName>);

}  // namespace foundation::os
