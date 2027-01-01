// Negative-compile test.  This file must fail to compile.
//
// with_foreign_held_vigil lends the Vigil of a handle to a body of foreign code for one call.  This
// body gives back a plain class with a Ref of the Vigil in a member, and a withdraw after the call
// would end the Vigil under that Ref.

#include "../../vessel/torch/vigil_slots.h"

namespace {
struct Kept final {
    ::fixy::Option<::fixy::Ref<crucible::Vigil>> vigil = ::fixy::none;
};

[[maybe_unused, nodiscard]] Kept find_vigil(crucible::vessel::VigilHandleTable<2>& table,
                                            crucible::vessel::VigilHandle handle) noexcept {
    return table.with_foreign_held_vigil(
        handle,
        [](crucible::Vigil& lent) noexcept {
            return Kept{.vigil = ::fixy::some(::fixy::erase_brand(::fixy::to(lent)))};
        },
        [](crucible::vessel::HandleRefusal) noexcept { return Kept{}; });
}
}  // namespace

int main() { return 0; }
