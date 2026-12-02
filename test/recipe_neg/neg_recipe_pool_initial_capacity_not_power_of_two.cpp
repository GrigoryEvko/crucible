// Negative-compile test.  This file must fail to compile.
//
// The initial capacity of a RecipePool is a type, and its count is a power of
// two, so the probe of the table masks the key in place of a division.  A
// count of 24 is at least 8, and it does not compile.
//
// Expected diagnostic: the static assertion of the power of two of
// RecipePool::InitialCapacity.

#include <crucible/RecipePool.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

int main() {
    auto arena = ::fixy::mint_bump_arena<crucible::RecipeArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{1 << 20});
    auto init = ::foundation::effects::testing::init();
    crucible::RecipePool pool{::fixy::to(arena), init, crucible::RecipePool::InitialCapacity<24>{}};
    return pool.capacity() == 0;
}
