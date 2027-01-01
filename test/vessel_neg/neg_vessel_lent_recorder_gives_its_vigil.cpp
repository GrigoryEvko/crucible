// Negative-compile test.  This file must fail to compile.
//
// with_recorder of the process lends the recorder of a Vigil to the record of one op.  This body gives
// the Vigil behind the recorder back, which no slot of the table keeps.

#include "../../vessel/torch/vigil_slots.h"

namespace {
using Kept = ::fixy::Option<::fixy::Ref<crucible::Vigil>>;

[[maybe_unused, nodiscard]] Kept find_vigil(crucible::vessel::ThreadOfOp thread) noexcept {
    return crucible::vessel::with_recorder(
        thread, [](crucible::VigilRecorder& lent) noexcept { return Kept::some(lent.vigil()); },
        [] noexcept { return Kept{::fixy::none}; });
}
}  // namespace

int main() { return 0; }
