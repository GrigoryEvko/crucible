// Negative-compile test.  This file must fail to compile.
//
// TraceRing::drain_pure reads the row of the context of the caller, and the
// gate IsPure asks that the row is empty.  A context whose row holds Init
// runs at startup, before the background thread drains, so it fails the
// gate.
//
// Expected diagnostic: IsPure of the row of the context is not satisfied.

#include <crucible/TraceRing.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>

#include "ring_ends.h"

#include <utility>

namespace eff = ::foundation::effects;

int main() {
    const ::fixy::ColdInitCtx init{eff::testing::init()};
    auto out = ::fixy::mint_keyed(::fixy::fixed_array_owner<crucible::TraceRing::Entry, 1>);
    crucible::test::with_ring_consumer([&](crucible::TraceRing::Consumer& ring) noexcept {
        out.with_mut([&](auto run) noexcept -> void {
            (void)crucible::TraceRing::drain_pure(init.in_row<eff::Row<eff::Effect::Init>>(), ring, std::move(run));
        });
    });
    return 0;
}
