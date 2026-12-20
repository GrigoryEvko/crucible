// The frame door of an Option of a block would lend the RefMut of the block,
// and a reset or a move through it writes the emptied state, so the full
// Option would read as empty.  An emptied Option has no frame door: take the
// block, change it, and fill the Option again.

#include <foundation/AlignedBytes.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

int main() {
    fc::Option<::foundation::AlignedBytes<64>> held =
        fc::Option<::foundation::AlignedBytes<64>>::some(::foundation::mint_aligned_bytes_zeroed(
            ::foundation::effects::testing::test().alloc, ::foundation::alloc::BlockBytes<64>::constant<64>()));
    held.with_mut([](auto block) noexcept { block->reset(); }, [] noexcept {});
    return held.is_some() ? 1 : 0;
}
