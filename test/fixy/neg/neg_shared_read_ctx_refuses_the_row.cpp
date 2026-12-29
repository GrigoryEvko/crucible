// The effect axis inside the composition.  The region lends a share under
// a context that carries IO, and a foreground context still cannot read a
// region whose tag says IO, because CtxAdmitsPermission is a conjunct of
// the one concept of the read.

#include <fixy/SharedRegion.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include "../region_arena.h"

#include <cstddef>
#include <utility>

namespace {
struct Spilled {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
};
using IoCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Bg,
    ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::IO,
                               ::foundation::effects::Effect::Nondet>>;
using FgCtx = ::foundation::effects::Ctx<::foundation::effects::ctx_cap::Fg, ::foundation::effects::Row<>>;
}  // namespace

int main() {
    test_owned_region::Arena arena = test_owned_region::region_arena();
    IoCtx io{::foundation::effects::testing::bg()};
    FgCtx fg = ::foundation::effects::testing::foreground();

    auto region = ::fixy::mint_owned_region<int>(::foundation::effects::testing::test().alloc, arena,
                                                 ::foundation::core::ElementCount{2},
                                                 ::foundation::permissions::mint_permission_root<Spilled>(io));
    ::fixy::SharedRegion shared{std::move(region)};
    auto guard = shared.lend(io).expect("an idle region lends a share");

    auto read = shared.read(fg);
    (void)read;
    return 0;
}
