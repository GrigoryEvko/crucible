// An object in one arena of a family holds a Ref into a second arena of the
// family.  The two arenas have one tag, and the second one ends first, so the Ref
// would dangle (objects of an arena of foundation/core/BumpArena.h).

#include <foundation/core/BumpArena.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

namespace {
struct Holder {
    ::foundation::core::Ref<int const, Family> kept;
};
}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::core::BumpArena<Family> later = ::foundation::core::mint_bump_arena<Family>(Bytes{4096});
    {
        ::foundation::core::BumpArena<Family> first = ::foundation::core::mint_bump_arena<Family>(Bytes{4096});
        ::foundation::core::Ref<int, Family> const value = first.make<int>(alloc, 7);
        static_cast<void>(later.make<Holder>(alloc, value));
    }
    return 0;
}
