// A message that holds a keyed holder of an array of an unrostered wrapper is
// refused.  A holder Keyed hides its owner, and the array hides its elements,
// so the walk reaches the wrapper and refuses it, as it refuses the wrapper
// in an array with no holder.  The diagnostic names the wrapper.  The control
// is the batch of two holders in test_payload_row.cpp, which carries the row
// of its elements.
//
// Violation: a TU asks for the row of a class whose holder holds an array of
// an unrostered wrapper around an engaged computation.

#include <fixy/concurrent/PayloadRow.h>
#include <foundation/core/Keyed.h>

namespace {

namespace eff = ::foundation::effects;

template <class T>
struct UnclassifiedWrapper {
    using value_type = T;
    T held{};
};

// The brand of the holder of the message.
struct HeldBrand final {};

struct HoldsHolderOfUnclassified {
    int tag = 0;
    ::foundation::core::Keyed<
        ::foundation::core::FixedArray<UnclassifiedWrapper<eff::Computation<eff::Row<eff::Effect::Bg>, int>>, 2>,
        HeldBrand>
        held;
};

// Declared and never used, as in the sibling fixtures.
using forged = ::fixy::concurrent::payload_row_t<HoldsHolderOfUnclassified>;

}  // namespace

int main() { return 0; }
