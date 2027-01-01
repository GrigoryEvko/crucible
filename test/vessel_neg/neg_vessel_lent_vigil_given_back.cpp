// Negative-compile test.  This file must fail to compile.
//
// with_held_vigil lends the Vigil of a handle to a body for one call.  This body gives a Ref of the
// Vigil back, and a withdraw after the call would end the Vigil under that Ref.

#include "../../vessel/torch/vigil_slots.h"

namespace {
using Kept = ::fixy::Option<::fixy::Ref<crucible::Vigil>>;

[[maybe_unused, nodiscard]] Kept find_vigil(crucible::vessel::VigilHandleTable<2>& table,
                                            crucible::vessel::VigilHandle handle) noexcept {
    return table.with_held_vigil(
        handle, [](crucible::Vigil& lent) noexcept { return Kept::some(::fixy::erase_brand(::fixy::to(lent))); },
        [](crucible::vessel::HandleRefusal) noexcept { return Kept{::fixy::none}; });
}
}  // namespace

int main() { return 0; }
