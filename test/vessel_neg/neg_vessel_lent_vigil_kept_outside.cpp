// Negative-compile test.  This file must fail to compile.
//
// with_held_vigil lends the Vigil of a handle to a body for one call.  This body keeps a Ref of the
// Vigil in an object outside of the call, and no withdraw would know of it.

#include "../../vessel/torch/vigil_slots.h"

namespace {
struct Session final {
    ::fixy::Option<::fixy::Ref<crucible::Vigil>> vigil = ::fixy::none;
};

[[maybe_unused, nodiscard]] bool open(Session& session, crucible::vessel::VigilHandleTable<2>& table,
                                      crucible::vessel::VigilHandle handle) noexcept {
    return table.with_held_vigil(
        handle,
        [&session](crucible::Vigil& lent) noexcept {
            session.vigil = ::fixy::some(::fixy::erase_brand(::fixy::to(lent)));
            return true;
        },
        [](crucible::vessel::HandleRefusal) noexcept { return false; });
}
}  // namespace

int main() { return 0; }
