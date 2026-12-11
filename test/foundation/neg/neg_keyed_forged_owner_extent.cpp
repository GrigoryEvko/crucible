// A holder read the count of the elements of its owner from the variable
// template keyed_owner_extent_v.  This file states a count of seven for a
// HeapArray, in an explicit specialization of the variable, in an opt-out
// region of the class PROBE.  On the variable template the forge compiled,
// and HoldsFixedRun held for the HeapArray, so its holder had the frame door
// of a run of seven elements over storage of each count.  The count is the
// function keyed_owner_extent_of_, which is not a template, and no variable
// template gives it, so the specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/core/Keyed.h>

#include <cstddef>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-count-keyed]: the fixture forges the count of a keyed owner, and the compiler refuses it")
template <>
inline constexpr std::size_t foundation::core::detail::keyed_owner_extent_v<foundation::core::HeapArray<int>> = 7;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
