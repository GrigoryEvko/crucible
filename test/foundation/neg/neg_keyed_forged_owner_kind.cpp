// The concept KeyedOwner reads the variable template keyed_owner_kind_v.
// This file states that a class of its own is a HeapArray owner, in an
// explicit specialization of the variable.  The rule specialization-home of
// the plugin refuses the specialization, because the variable is at home in
// foundation/core/Keyed.h.  The language alone does not refuse it.

#include <foundation/core/Keyed.h>

struct Stranger {};

template <>
inline constexpr foundation::core::detail::KeyedOwnerKind foundation::core::detail::keyed_owner_kind_v<Stranger> =
    foundation::core::detail::KeyedOwnerKind::heap_array;

int main() { return 0; }
