// Negative-compile test. This file must fail to compile.
//
// Background work can intern recipes later through intern(Alloc, ...),
// but the construction of the pool is initialization work.  A CallerRow
// that holds only Bg must not satisfy the constructor gate.
//
// Expected diagnostic: the Subrow<Row<Init>, Row<Bg>> constraint of the
// constructor is not satisfied.

#include <crucible/RecipePool.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

#include <type_traits>

namespace eff = ::foundation::effects;

int main() {
    auto arena = ::fixy::mint_bump_arena<crucible::RecipeArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{1 << 20});
    auto init = eff::testing::init();
    crucible::RecipePool pool{::fixy::to(arena), init, crucible::RecipePool::InitialCapacity<32>{},
                              std::type_identity<eff::Row<eff::Effect::Bg>>{}};
    return pool.capacity() == 0;
}
