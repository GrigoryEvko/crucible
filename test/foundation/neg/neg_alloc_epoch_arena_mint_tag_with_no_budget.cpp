// mint_epoch_arena takes a member tag with a budget only.  The tag reserves
// its budget at the mint and bounds each epoch by it, so a member tag that
// states no epoch_budget() names no epoch arena, and the mint refuses it.  The
// tag names one member arena of its owner, a BumpArena, so the fixture breaks
// no rule of a member tag.

#include <foundation/alloc/EpochArena.h>

#include <cstddef>

struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Scratch final {};
    ::foundation::core::BumpArena<Scratch> held = ::foundation::core::mint_bump_arena<Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
};

int main() {
    auto const arena = ::foundation::alloc::mint_epoch_arena<Owner::Scratch>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
    return static_cast<int>(arena.retained_bytes());
}
