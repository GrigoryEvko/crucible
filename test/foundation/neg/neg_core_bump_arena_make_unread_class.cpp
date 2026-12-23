// make of an arena takes a class that holds only an unnamed bit-field.  The
// class is not empty, and reflection shows no base and no member of it, so no
// walk of the objects of an arena can tell what it holds: a secret (ArenaHolds
// of foundation/core/BumpArena.h) or a borrow (ArenaKeeps of that header).  The
// walk gives no answer for such a class: it stops the build and names the class.

#include <foundation/core/BumpArena.h>
#include <foundation/effects/Effect.h>

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

namespace unshown_object {

struct Unshown {
    unsigned : 8;
};

}  // namespace unshown_object

namespace {

void make_an_unshown_object(::foundation::core::BumpArena<Family>& arena) {
    auto const made =
        arena.make<unshown_object::Unshown>(::foundation::effects::testing::test().alloc, unshown_object::Unshown{});
    static_cast<void>(made);
}

}  // namespace

int main() {
    static_cast<void>(&make_an_unshown_object);
    return 0;
}
