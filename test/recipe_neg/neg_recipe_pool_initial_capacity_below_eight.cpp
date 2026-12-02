// Negative-compile test.  This file must fail to compile.
//
// The initial capacity of a RecipePool is a type, and its count is at least 8,
// the floor of the load factor of the table.  A count of 4 is a power of two,
// and it does not compile.
//
// Expected diagnostic: the static assertion of the lower bound of
// RecipePool::InitialCapacity.

#include <crucible/RecipePool.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

int main() {
    auto arena = ::fixy::mint_bump_arena<crucible::RecipeArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{1 << 20});
    auto init = ::foundation::effects::testing::init();
    crucible::RecipePool pool{::fixy::to(arena), init, crucible::RecipePool::InitialCapacity<4>{}};
    return pool.capacity() == 0;
}
