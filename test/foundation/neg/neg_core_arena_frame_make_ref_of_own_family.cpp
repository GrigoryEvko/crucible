// A frame on one arena of a family builds an object that holds a Ref into a
// second arena of the family.  The second arena ends first, so the Ref would
// dangle.  Only a slot of a frame links two objects of an arena
// (foundation/core/ArenaFrame.h).

#include <foundation/core/ArenaFrame.h>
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
        ::foundation::core::with_arena_frame(later, [alloc, value](auto& frame) noexcept -> void {
            static_cast<void>(frame.template make<Holder>(alloc, value));
        });
    }
    return 0;
}
