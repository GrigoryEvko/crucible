// The element door of a holder took the index type that the class template
// keyed_owner_index_ gave for its owner.  This file states the index type
// Index<64> for a HeapArray, in an explicit specialization of the template,
// in an opt-out region of the class PROBE.  On the class template the forge
// compiled, and the holder of the HeapArray had that index type.  The index
// type is the function keyed_owner_index_of_, which is not a template, and no
// class template gives it, so the specialization does not compile.

#include <foundation/Quarantine.h>
#include <foundation/core/Keyed.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-index-keyed]: the fixture forges the index of a keyed owner, and the compiler refuses it")
template <>
struct foundation::core::detail::keyed_owner_index_<foundation::core::HeapArray<int>> {
    using type = foundation::core::Index<64>;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
