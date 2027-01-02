// The take of a first block with huge pages takes the allocation capability
// and the tag Block.  A second allocation capability does not show that the
// thread can wait, so it is no tag Block.

#include <foundation/core/BumpArena.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

int main() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto arena = ::foundation::core::mint_bump_arena<Family>(::foundation::core::ByteCount{std::size_t{4096}});
    return arena.try_take_block(alloc, alloc, ::foundation::core::ByteCount{std::size_t{4096}}).is_ok() ? 0 : 1;
}
