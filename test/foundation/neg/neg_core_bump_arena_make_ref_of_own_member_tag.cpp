// Two objects of one owner class have one member tag.  An object in the arena of
// the first owner holds a Ref into the arena of the second one, which ends first,
// so the Ref would dangle (objects of an arena of foundation/core/BumpArena.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Values final {};
    ::foundation::core::BumpArena<Values> values = ::foundation::core::mint_bump_arena<Values>(Bytes{4096});
};

namespace {
struct Holder {
    ::foundation::core::Ref<int const, Owner::Values> kept;
};
}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    Owner later{};
    {
        Owner first{};
        ::foundation::core::Ref<int, Owner::Values> const value = first.values.make<int>(alloc, 7);
        static_cast<void>(later.values.make<Holder>(alloc, value));
    }
    return 0;
}
