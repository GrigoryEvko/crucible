// The concept KeyedOwner read the variable template keyed_owner_kind_v.  This
// file states that a class of its own is a HeapArray owner, in an explicit
// specialization of the variable, in an opt-out region of the class PROBE.
// On the variable template the forge compiled, and KeyedOwner held for the
// class.  The kind of an owner is the function keyed_owner_kind_of_, which
// is not a template, and no variable template gives it, so the
// specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/core/Keyed.h>

struct Stranger {};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-kind-keyed]: the fixture forges the kind of a keyed owner, and the compiler refuses it")
template <>
inline constexpr foundation::core::detail::KeyedOwnerKind foundation::core::detail::keyed_owner_kind_v<Stranger> =
    foundation::core::detail::KeyedOwnerKind::heap_array;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
