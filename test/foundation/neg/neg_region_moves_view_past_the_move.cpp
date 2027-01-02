// A View of the old region borrows its block.  A move of the region puts other bytes at the same
// addresses, so a read through the old View after the move reads the next region.  The kind
// stale-borrow of the rule view-escape refuses the read.

#include <foundation/RegionMoves.h>
#include <foundation/effects/Effect.h>

#include <utility>

int main() {
    using Count = ::foundation::alloc::BlockBytes<64>;
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::AnyAlignedBytes<64> block{::foundation::mint_aligned_bytes_zeroed(alloc, Count::constant<256>())};
    auto const old_bytes = block.view();
    auto const next =
        ::foundation::move_region(alloc, std::move(block), Count::constant<256>(), {})
            .match([](::foundation::AnyAlignedBytes<64> moved) noexcept { return moved; },
                   [](::foundation::UnmovedRegion<64> same) noexcept { return std::move(same).into_block(); });
    return next.view().size() == old_bytes.size() ? 0 : 1;
}
